"""Bake a stock chassis port: its exterior, pilot interior, stock finishes and native combat hull.

From the project root, run ArtSource/Chassis/StockPort/stockport.py <Chassis> with the original client Game directory
(and verify.py <Chassis>). After building MechPrototypeEditor, run UnrealEditor-Cmd.exe MechPrototype.uproject
-run=pythonscript -script=Scripts/ImportStockChassis.py -StockChassis=<Chassis> with absolute project and script paths.
It writes /Game/LocalPlaytests/<Chassis>/ with SK_<Chassis>, SM_<Chassis>Cockpit and DA_<Chassis>Hits.
"""
from pathlib import Path
import json
import hashlib
import re
import sys
import struct
import unreal as ue
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, custom, edit, node, prop, tools

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
COMMAND_LINE = ue.SystemLibrary.get_command_line()
_, _, PARAMS = ue.SystemLibrary.parse_command_line(COMMAND_LINE)
REPORTS = ROOT / (PARAMS['StockReports'] if 'StockReports' in PARAMS else 'Saved/StockPort')
CHASSIS = SOURCE = DEST = REPORT = PREFIX = SHARED = None
assets = ue.EditorAssetLibrary


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError(f'Could not save {obj.get_path_name()}')


def package_name(name):
    return re.sub(r'[^A-Za-z0-9_]', lambda m: '_u%04x_' % ord(m.group()), name)


def configure_texture(obj, kind, imported=False):
    modes = {'normal': ue.TextureCompressionSettings.TC_NORMALMAP,
             'mask': ue.TextureCompressionSettings.TC_MASKS, 'color': ue.TextureCompressionSettings.TC_DEFAULT}
    expected = {'compression_settings': modes[kind], 'srgb': kind == 'color'}
    if imported or any(obj.get_editor_property(k) != v for k, v in expected.items()):
        for key, value in expected.items():
            obj.set_editor_property(key, value)
        save(obj)
    if any(obj.get_editor_property(k) != v for k, v in expected.items()):
        raise RuntimeError(f'{obj.get_path_name()} did not retain its {kind} texture settings')


def import_texture(relative, kind, cache):
    if not relative:
        return None
    if (relative, kind) in cache:
        return cache[(relative, kind)]
    path = SOURCE / relative
    folder = DEST + '/Textures'
    # Donor material filenames can contain spaces (e.g. the Cyclops pedal); UE package
    # names cannot. Encode non-identifier characters, keeping distinct source maps distinct.
    name = 'T_' + package_name(path.stem)
    if SHARED is None and any(previous == relative for previous, _ in cache):
        name += '_' + kind
    if SHARED is not None:
        # Preserve separate color space/compression for byte-identical files in different roles.
        with path.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()[:32]
        name = f'T_{kind}_{digest}'
        folder = '/Game/LocalPlaytests/StockRoster/SharedTextures'
        SHARED.add(name)
        if assets.does_asset_exist(folder + '/' + name):
            obj = assets.load_asset(folder + '/' + name)
            if not isinstance(obj, ue.Texture2D):
                raise RuntimeError(f'Invalid shared roster texture {name}')
            configure_texture(obj, kind)
            cache[(relative, kind)] = obj
            return obj
    task = ue.AssetImportTask()
    task.filename = str(path)
    task.destination_path = folder
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = False  # save once, after assigning compression and color space
    tools.import_asset_tasks([task])
    imported = list(task.imported_object_paths)
    obj = assets.load_asset(imported[0]) if len(imported) == 1 else None
    if not isinstance(obj, ue.Texture2D):
        raise RuntimeError(f'Missing imported texture {relative}')
    configure_texture(obj, kind, imported=True)
    cache[(relative, kind)] = obj
    return obj


def factory_paint(colours, paint):
    channels = ('SkinColorPrimary', 'SkinColorSecondary', 'SkinColorTertiary')
    masks = ([1., 0., 0.], [0., 1., 0.], [0., 0., 1.])
    if colours != dict(zip(channels, masks)) or 'rgb' not in paint:
        return colours
    # The three saturated keys label mask channels. The client supplies their actual paint in sRGB.
    def linear_channel(byte):
        value = byte / 255.
        return value / 12.92 if value <= .04045 else ((value + .055) / 1.055) ** 2.4

    palette = paint['rgb']
    if len(palette) != 3:
        raise ValueError(f'Expected three factory paint colours: {palette}')
    result = {}
    for channel, rgb in zip(channels, palette):
        digits = rgb.lower().removeprefix('0x').removeprefix('#')
        if not re.fullmatch('[0-9a-f]{6}', digits):
            raise ValueError(f'Invalid factory paint colour {rgb!r}')
        result[channel] = tuple(linear_channel(int(digits[i:i+2], 16)) for i in (0, 2, 4))
    return result


def make_finishes():
    manifest = json.loads((SOURCE / 'Materials.json').read_text())
    exterior = manifest['exterior_slot_order']
    stock = manifest['skins']['stock']['slots']
    definitions = {n: stock[n] for n in exterior}
    # A cockpit prop drawn with the body material borrows the exterior slot of the same name.
    for n in manifest['cockpit_slot_order']:
        definitions.setdefault(n, manifest['cockpit']['slots'].get(n) or stock[n])
    textures, finishes = {}, {}
    for slot, definition in definitions.items():
        mat = asset(DEST + '/Materials', f'M_{PREFIX}_' + package_name(slot), ue.Material, ue.MaterialFactoryNew())
        edit.delete_all_material_expressions(mat)
        maps = definition['maps']

        def sample(role, kind, row, alpha=False):
            spec = maps.get(role, {})
            tex = import_texture(spec.get('alpha' if alpha else 'file'), kind, textures)
            if tex is None:
                return None
            samplers = {'normal': 'NORMAL', 'mask': 'MASKS', 'color': 'COLOR'}
            return node(mat, ue.MaterialExpressionTextureSample, -1150, row, texture=tex,
                        sampler_type=getattr(ue.MaterialSamplerType, 'SAMPLERTYPE_' + samplers[kind]))

        def scalar(value, y):
            return node(mat, ue.MaterialExpressionConstant, -120, y, r=value)

        def vector(rgb, x, y):
            return node(mat, ue.MaterialExpressionConstant3Vector, x, y, constant=ue.LinearColor(*rgb, 1.))
        if slot.casefold() == 'glass':
            # CryEngine's Glass shader treats its almost-one opacity as glass coverage. Only grime and a faint pane
            # tint are visible through the forward pilot view.
            mat.set_editor_property('blend_mode', ue.BlendMode.BLEND_TRANSLUCENT)
            mat.set_editor_property('two_sided', True)
            mat.set_editor_property('shading_model', ue.MaterialShadingModel.MSM_UNLIT)
            dirt = sample('Diffuse', 'mask', 0, alpha=True)
            opacity = scalar(.017, 0) if dirt is None else custom(
                mat, 'Glass tint and grime', 'return 0.017 + Grain.r * 0.2;',
                ue.CustomMaterialOutputType.CMOT_FLOAT1, {'Grain': dirt}, -450, 0)
            prop(opacity, 'OPACITY')
            prop(vector((.037, .058, .052), -400, 140), 'EMISSIVE_COLOR')
        else:
            diffuse = sample('Diffuse', 'color', -600)
            colours = definition.get('skin_colors_linear')
            if slot in exterior:
                colours = factory_paint(colours, manifest['skins']['stock'].get('paint_stats', {}))
            if diffuse is None:
                # Stock monitor faces reference CryEngine runtime render targets.
                base = vector((.012, .025, .028), -420, -490)
                prop(vector((.014, .033, .035), -410, -240), 'EMISSIVE_COLOR')
            elif definition['shader'].lower() == 'mech' and maps.get('SubSurface', {}).get('file') and colours:
                # The stock paint: the material's own three skin colours through its RGB skin mask.
                mask = sample('SubSurface', 'mask', -350)
                pc = {key: vector(colours['SkinColor' + channel], -940, -120 + 70 * i)
                      for i, (key, channel) in enumerate(zip('PST', ('Primary', 'Secondary', 'Tertiary')))}
                base = custom(mat, 'Stock factory paint', '''
float coverage = saturate(dot(Mask.rgb, float3(1,1,1)));
float3 paint = (P*Mask.r + S*Mask.g + T*Mask.b)/max(dot(Mask.rgb,float3(1,1,1)),0.001);
float detail = clamp(pow(max(dot(Substrate.rgb,float3(.2126,.7152,.0722)),.0001)/.035,.65),.18,2.2);
return lerp(Substrate.rgb, paint * detail, coverage);
''', ue.CustomMaterialOutputType.CMOT_FLOAT3, {'Substrate': diffuse, 'Mask': mask, **pc}, -490, -530)
            else:
                base = diffuse
                if slot == 'cockpit_sharedpanels':
                    prop(custom(mat, 'Panel backlighting', 'return max(Image.rgb - .09, 0.) * 1.5;',
                                ue.CustomMaterialOutputType.CMOT_FLOAT3, {'Image': diffuse}, -470, -220), 'EMISSIVE_COLOR')
            prop(base, 'BASE_COLOR')
            normal = sample('Bumpmap', 'normal', 170)
            if normal is not None:
                prop(normal, 'NORMAL')
            gloss = sample('Specular', 'mask', 430, alpha=True)
            if gloss is not None:
                rough = custom(mat, 'Cry gloss to roughness', 'return clamp(1.-Gloss.r,.12,.94);',
                               ue.CustomMaterialOutputType.CMOT_FLOAT1, {'Gloss': gloss}, -465, 415)
            else:
                rough = scalar(.48, 420)
            prop(rough, 'ROUGHNESS')
            specular = sample('Specular', 'color', 690)
            if specular is not None:
                prop(specular, 'SPECULAR', 'R')
            prop(scalar(.34 if slot in exterior else .18, 600), 'METALLIC')
            if slot in exterior:
                edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH)
        edit.recompile_material(mat)
        save(mat)
        finishes[slot] = mat
    return finishes


def cockpit_cache(file):
    # Ignore only the exporter-assigned top-level object name. Transforms, material-slot
    # indices, normals, UVs, vertices, and every other glTF field must match exactly.
    data = file.read_bytes()
    size, kind = struct.unpack_from('<II', data, 12)
    if kind != 0x4e4f534a:
        raise ValueError(f'Invalid GLB JSON header in {file}')
    doc = json.loads(data[20:20 + size])
    for entry in doc['scenes'] + doc['nodes'] + doc['meshes']:
        if entry.get('name') == file.stem:
            entry['name'] = '<variant cockpit>'
    digest = hashlib.sha256(json.dumps(doc, sort_keys=True).encode())
    digest.update(data[20 + size:])
    cache = ROOT / 'Saved/StockCockpitCache-v1'
    cache.mkdir(parents=True, exist_ok=True)
    return cache / (digest.hexdigest() + '.json')


def native_filename(package):
    return ROOT / 'Content' / (package.removeprefix('/Game/') + '.uasset')


def interchange_mesh(name, file, skeletal):
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.reimport_strategy = ue.ReimportStrategyFlags.APPLY_PIPELINE_PROPERTIES
    pipeline.common_meshes_properties.bake_meshes = not skeletal
    pipeline.common_meshes_properties.recompute_normals = False
    pipeline.mesh_pipeline.collision = False
    # The pilot glass and detailed instrument panels must retain their authored triangles on D3D11.
    pipeline.mesh_pipeline.build_nanite = False
    pipeline.mesh_pipeline.import_static_meshes = not skeletal
    pipeline.mesh_pipeline.import_skeletal_meshes = skeletal
    pipeline.mesh_pipeline.create_physics_asset = False
    pipeline.animation_pipeline.import_animations = False
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = True
    prior = assets.load_asset(DEST + '/' + name) if assets.does_asset_exist(DEST + '/' + name) else None
    if skeletal and prior:
        pipeline.common_skeletal_meshes_and_animations_properties.skeleton = prior.skeleton
        pipeline.mesh_pipeline.update_skeleton_reference_pose = True
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.is_automated = True
    args.replace_existing = True
    args.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    if not manager.import_asset(DEST, manager.create_source_data(str(file)), args):
        raise RuntimeError(f'Interchange failed on {file}')
    cls = ue.SkeletalMesh if skeletal else ue.StaticMesh
    mesh = assets.load_asset(DEST + '/' + name) if assets.does_asset_exist(DEST + '/' + name) else None
    if not isinstance(mesh, cls):
        candidates = [assets.load_asset(p) for p in assets.list_assets(DEST, recursive=False)]
        candidates = [m for m in candidates if isinstance(m, cls)]
        if len(candidates) != 1 or not assets.rename_loaded_asset(candidates[0], DEST + '/' + name):
            raise RuntimeError(f'Expected exactly one {cls.__name__} for {name}: {candidates}')
        mesh = candidates[0]
    return mesh


def import_mesh(name, skeletal, finishes):
    file = SOURCE / (name + '.glb')
    if not file.is_file():
        raise FileNotFoundError(file)
    cache = cockpit_cache(file) if not skeletal and SHARED is not None else None
    package = DEST + '/' + name
    mesh = None
    template_dir = ''
    if cache and cache.exists() and not assets.does_asset_exist(package):
        try:
            source = json.loads(cache.read_text())
            template = source['package']
            path = native_filename(template)
            if path.is_file() and path.stat().st_mtime_ns == source['native_mtime']:
                mesh = assets.duplicate_asset(template, package)
                if isinstance(mesh, ue.StaticMesh):
                    template_dir = template.rsplit('/', 1)[0] + '/'
                    imported = mesh.get_editor_property('asset_import_data')
                    imported.scripted_add_filename(str(file), 0, '')
                    ue.log(f'{PREFIX} reused identical native cockpit geometry from {template}')
                else:
                    mesh = None
        except (ValueError, KeyError, OSError, RuntimeError, AttributeError) as exc:
            ue.log_warning(f'Could not reuse the native cockpit for {name}: {exc}. Importing its GLB.')
            mesh = None
    if mesh is None:
        template_dir = ''
        mesh = interchange_mesh(name, file, skeletal)
    if skeletal:
        ue.get_editor_subsystem(ue.SkeletalMeshEditorSubsystem).set_allow_cpu_access(mesh, True)
        save(mesh.skeleton)
    prop_name = 'materials' if skeletal else 'static_materials'
    slots = list(mesh.get_editor_property(prop_name))
    for slot in slots:
        label = str(slot.material_slot_name)
        finish = finishes.get(label)
        if finish is None:
            aliases = [obj for raw, obj in finishes.items()
                       if re.sub(r'[^A-Za-z0-9_]', '_', raw).casefold() == label.casefold()]
            if len(aliases) != 1:
                raise ValueError(f'{name} material slot {label!r} has {len(aliases)} donor matches')
            finish = aliases[0]
        slot.set_editor_property('material_interface', finish)
    mesh.set_editor_property(prop_name, slots)
    if not slots or any(slot.material_interface is None for slot in mesh.get_editor_property(prop_name)):
        raise RuntimeError(f'{name} has missing material slots')
    save(mesh)
    if template_dir:
        registry = ue.AssetRegistryHelpers.get_asset_registry()
        registry.scan_modified_asset_files([str(native_filename(package))])
        dependencies = registry.get_dependencies(package, ue.AssetRegistryDependencyOptions()) or []
        if any(str(dep).startswith(template_dir) for dep in dependencies):
            raise RuntimeError(f'Duplicated cockpit {package} still references its template bay')
    if not skeletal:
        expected = REPORT['triangles']['cockpit']
        actual = mesh.get_num_triangles(0)
        if actual != expected:
            raise RuntimeError(f'{name} LOD 0 has {actual} triangles, expected the client\'s {expected}')
        if cache:
            # Native timestamps invalidate an old entry if its template gets rebaked.
            tmp = cache.with_suffix('.tmp')
            tmp.write_text(json.dumps({'package': package, 'native_mtime': native_filename(package).stat().st_mtime_ns}))
            tmp.replace(cache)
        ue.log(f'{PREFIX} verified {actual} native cockpit triangles for D3D11')
    ue.log(f'{PREFIX} imported {mesh.get_path_name()} with {len(slots)} material slots')
    return mesh


def import_hit_model():
    data = json.loads((SOURCE / 'Hits.json').read_text())
    cls = ue.RangeNativeHitModel
    name = f'DA_{CHASSIS}Hits'
    path = DEST + '/' + name
    if assets.does_asset_exist(path):
        model = assets.load_asset(path)
    else:
        factory = ue.DataAssetFactory()
        factory.set_editor_property('data_asset_class', cls)
        model = ue.AssetToolsHelpers.get_asset_tools().create_asset(name, DEST, cls, factory)
    parts = []
    for piece in data['pieces']:
        part = ue.RangeNativeHitPart()
        part.set_editor_property('bone', piece['bone'])
        part.set_editor_property('region', piece['region'])
        part.set_editor_property('rear', piece['rear'])
        part.set_editor_property('points', [ue.Vector(*p) for p in piece['vertices']])
        part.set_editor_property('indices', piece['indices'])
        parts.append(part)
    model.set_editor_property('parts', parts)
    model.set_editor_property('target_centers', [ue.Vector(*p) for p in data['targets']])
    save(model)
    ue.log(f'{PREFIX} saved {data["body_triangles"]} body triangles plus {len(data["attachments"])} collision-bearing fittings, {data["triangles"]} triangles across all fits')


def import_chassis(chassis, batch=False, materials_only=False):
    global CHASSIS, SOURCE, DEST, REPORT, PREFIX, SHARED
    if not re.fullmatch(r'B[A-Z0-9]+' if batch else r'[A-Za-z][A-Za-z0-9]*', chassis):
        raise ValueError(f'Invalid stock chassis name {chassis!r}')
    SHARED = set() if batch else None
    CHASSIS, SOURCE = chassis, REPORTS / chassis
    DEST = '/Game/LocalPlaytests/' + ('StockRoster/' if batch else '') + chassis
    REPORT = json.loads((SOURCE / f'{chassis}.json').read_text())
    PREFIX = {'Stalker': 'STK', 'Centurion': 'CN9', 'Locust': 'LCT'}.get(chassis, chassis if batch else chassis[:3].upper())
    assets.make_directory(DEST)
    if materials_only:
        required = [f'SK_{chassis}', f'SM_{chassis}Cockpit', f'DA_{chassis}Hits']
        if not all(assets.does_asset_exist(DEST + '/' + name) for name in required):
            raise RuntimeError('Material-only refresh requires an already imported complete chassis')
        make_finishes()
        return
    if '-StockHitsOnly' not in COMMAND_LINE:
        finishes = make_finishes()
        import_mesh(f'SK_{CHASSIS}', True, finishes)
        import_mesh(f'SM_{CHASSIS}Cockpit', False, finishes)
    elif not assets.does_asset_exist(f'{DEST}/SK_{CHASSIS}'):
        raise RuntimeError('Import the stock skin before updating its fitted hit model')
    import_hit_model()
    if not assets.save_directory(DEST, only_if_is_dirty=True, recursive=True):
        raise RuntimeError(f'Could not save the complete {CHASSIS} package')
    ue.log(f'{PREFIX} STOCK CHASSIS NATIVE IMPORT COMPLETE')


def main():
    if 'StockBatchList' not in PARAMS:
        import_chassis(PARAMS['StockChassis'] if 'StockChassis' in PARAMS else 'Stalker')
        return
    if ROOT.resolve() == Path(__file__).resolve().parents[1]:
        raise ValueError('Run bulk roster imports against a private staging project.')
    if '-StockHitsOnly' in COMMAND_LINE:
        raise ValueError('Roster deployment requires the full mesh, cockpit and hit model.')
    jobs = json.loads(Path(PARAMS['StockBatchList']).read_text(encoding='utf-8-sig'))
    for job in jobs:
        chassis = job['asset']
        output = Path(job['receipt'])
        output.parent.mkdir(parents=True, exist_ok=True)
        temp = output.with_suffix('.tmp')
        temp.write_text(json.dumps({'status': 'importing', 'asset': chassis, 'variant': job['variant']}), encoding='utf-8')
        temp.replace(output)
        try:
            import_chassis(chassis, batch=True, materials_only=job.get('materials_only', False))
            status = {'status': 'imported', 'asset': chassis, 'variant': job['variant'], 'report': str(SOURCE),
                      'destination': DEST, 'client_build': REPORT['client_build'], 'glass_slot_case': True,
                      'shared_textures': sorted(SHARED), 'materials_only': job.get('materials_only', False)}
        except Exception as exc:
            import traceback
            ue.log_warning(f'Roster import failed for {chassis}: {traceback.format_exc()}')
            status = {'status': 'failed', 'asset': chassis, 'variant': job['variant'], 'error': str(exc)}
        temp.write_text(json.dumps(status, indent=2), encoding='utf-8')
        temp.replace(output)
        ue.SystemLibrary.collect_garbage()


if __name__ == '__main__':
    main()
