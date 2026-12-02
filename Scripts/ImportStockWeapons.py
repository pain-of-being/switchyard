"""Bake the archived stock weapon models to private native static meshes.

From the project root, run ArtSource/Weapons/Stock/stock_weapons.py with the original client Game directory. After building
MechPrototypeEditor, run UnrealEditor-Cmd.exe MechPrototype.uproject -run=pythonscript -script=Scripts/ImportStockWeapons.py
with absolute project and script paths. It writes /Game/LocalPlaytests/StockWeapons/: each donor model with its client
material in the stock paint and a native socket where its shots leave (Exit, and Tube_NN for every mouth of a launcher in the
client's order). -StockWeapons=SM_A,SM_B imports only those models and their finishes, leaving the rest as they are.
Traces meet the donor's compiled physical proxy, imported beside it under Collision/ and cooked as the model's
complex collision, so a gun fitted to any chassis is hit where the client's own fit was. A native line trace through each model
along a ray where the proxy and the visible surface differ proves the cooked collision is the proxy's.
"""
from pathlib import Path
import json
import re
import struct
import sys
import unreal as ue
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, custom, edit, node, prop, tools

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
SOURCE = ROOT / 'Saved/StockWeapons'
DEST = '/Game/LocalPlaytests/StockWeapons'
assets = ue.EditorAssetLibrary


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError(f'Could not save {obj.get_path_name()}')


def near(vector, xyz, tolerance):
    return all(abs(a - b) <= tolerance for a, b in zip((vector.x, vector.y, vector.z), xyz))


def import_texture(relative, kind, cache):
    if not relative:
        return None
    if relative in cache:
        return cache[relative]
    path = SOURCE / relative
    task = ue.AssetImportTask()
    task.filename = str(path)
    task.destination_path = DEST + '/Textures'
    task.destination_name = 'T_' + path.stem
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    obj = assets.load_asset(f'{DEST}/Textures/T_{path.stem}')
    if not isinstance(obj, ue.Texture2D):
        raise RuntimeError(f'Missing imported texture {relative}')
    modes = {'normal': ue.TextureCompressionSettings.TC_NORMALMAP, 'mask': ue.TextureCompressionSettings.TC_MASKS,
             'color': ue.TextureCompressionSettings.TC_DEFAULT}
    obj.set_editor_property('compression_settings', modes[kind])
    obj.set_editor_property('srgb', kind == 'color')
    save(obj)
    cache[relative] = obj
    return obj


def make_finish(slot, definition, textures):
    """The donor's mech material in its stock paint: its own three skin colours through its RGB skin mask."""
    mat = asset(DEST + '/Materials', 'M_SW_' + slot, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    maps = definition['maps']

    def sample(role, kind, row, alpha=False):
        tex = import_texture(maps.get(role, {}).get('alpha' if alpha else 'file'), kind, textures)
        if tex is None:
            return None
        samplers = {'normal': 'NORMAL', 'mask': 'MASKS', 'color': 'COLOR'}
        return node(mat, ue.MaterialExpressionTextureSample, -1150, row, texture=tex,
                    sampler_type=getattr(ue.MaterialSamplerType, 'SAMPLERTYPE_' + samplers[kind]))

    def constant(value, y):
        return node(mat, ue.MaterialExpressionConstant, -120, y, r=value)
    diffuse = sample('Diffuse', 'color', -600)
    colours = definition.get('skin_colors_linear')
    if diffuse is None or definition['shader'].lower() != 'mech' or not maps.get('SubSurface', {}).get('file') or not colours:
        raise RuntimeError(f'{slot} is not a painted mech material this importer reads')
    mask = sample('SubSurface', 'mask', -350)
    chips = {key: node(mat, ue.MaterialExpressionConstant3Vector, -940, -120 + 70 * i,
                       constant=ue.LinearColor(*colours['SkinColor' + channel], 1.))
             for i, (key, channel) in enumerate(zip('PST', ('Primary', 'Secondary', 'Tertiary')))}
    prop(custom(mat, 'Stock factory paint', '''
float coverage = saturate(dot(Mask.rgb, float3(1,1,1)));
float3 paint = (P*Mask.r + S*Mask.g + T*Mask.b)/max(dot(Mask.rgb,float3(1,1,1)),0.001);
float detail = clamp(pow(max(dot(Substrate.rgb,float3(.2126,.7152,.0722)),.0001)/.035,.65),.18,2.2);
return lerp(Substrate.rgb, paint * detail, coverage);
''', ue.CustomMaterialOutputType.CMOT_FLOAT3, {'Substrate': diffuse, 'Mask': mask, **chips}, -490, -530), 'BASE_COLOR')
    normal = sample('Bumpmap', 'normal', 170)
    if normal is not None:
        prop(normal, 'NORMAL')
    gloss = sample('Specular', 'mask', 430, alpha=True)
    prop(custom(mat, 'Cry gloss to roughness', 'return clamp(1.-Gloss.r,.12,.94);', ue.CustomMaterialOutputType.CMOT_FLOAT1,
                {'Gloss': gloss}, -465, 415) if gloss is not None else constant(.48, 420), 'ROUGHNESS')
    specular = sample('Specular', 'color', 690)
    if specular is not None:
        prop(specular, 'SPECULAR', 'R')
    prop(constant(.34, 600), 'METALLIC')
    edit.recompile_material(mat)
    save(mat)
    return mat


def read_fitting(path):
    with path.open('rb') as f:
        magic, version, _, size, kind = struct.unpack('<4sIII4s', f.read(20))
        if (magic, version, kind) != (b'glTF', 2, b'JSON'):
            raise ValueError(f'Expected glTF 2 binary at {path}')
        doc = json.loads(f.read(size))
    (node_record,) = [n for n in doc['nodes'] if 'mesh' in n]
    return json.loads(node_record['extras']['Fitting'])


def interchange(file, folder):
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.common_meshes_properties.bake_meshes = False
    pipeline.common_meshes_properties.recompute_normals = False
    pipeline.mesh_pipeline.import_skeletal_meshes = False
    pipeline.mesh_pipeline.combine_static_meshes_behavior = ue.InterchangeCombineStaticMeshesBehavior.DO_NOT_COMBINE
    pipeline.mesh_pipeline.collision = False
    pipeline.mesh_pipeline.build_nanite = False
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = False
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    params = ue.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    params.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    if not manager.import_asset(folder, manager.create_source_data(str(file)), params):
        raise RuntimeError(f'Interchange failed on {file}')
    mesh = assets.load_asset(f'{folder}/{file.stem}')
    if not isinstance(mesh, ue.StaticMesh):
        raise RuntimeError(f'Missing static mesh {file.stem}')
    return mesh


def import_mesh(name, finishes, record):
    file = SOURCE / f'{name}.glb'
    fitting = read_fitting(file)
    if fitting != record['fitting']:
        raise RuntimeError(f'{file} does not match StockWeapons.json')
    proxy = interchange(SOURCE / f'{record["collision"]["mesh"]}.glb', DEST + '/Collision')
    if proxy.get_num_triangles(0) != record['collision']['triangles']:
        raise RuntimeError(f'{proxy.get_name()} has {proxy.get_num_triangles(0)} triangles, the client proxy {record["collision"]["triangles"]}')
    proxy.set_editor_property('allow_cpu_access', True)
    save(proxy)
    mesh = interchange(file, DEST)
    for index, slot in enumerate(mesh.static_materials):
        mesh.set_material(index, finishes[str(slot.material_slot_name)])
    # Shots meet the client's physical proxy for this piece, wherever the gun is fitted, not its drawn triangles.
    mesh.get_editor_property('body_setup').set_editor_property('collision_trace_flag', ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    mesh.set_editor_property('complex_collision_mesh', proxy)
    mesh.set_editor_property('allow_cpu_access', True)
    for key, location in fitting['sockets'].items():
        socket = mesh.find_socket(key)
        if not socket:
            socket = ue.StaticMeshSocket(outer=mesh)
            socket.set_editor_property('socket_name', key)
            mesh.add_socket(socket)
        socket.set_editor_property('relative_location', ue.Vector(*location))
        socket.set_editor_property('relative_rotation', ue.Rotator(0, 0, 0))
        socket.set_editor_property('relative_scale', ue.Vector(1, 1, 1))
    save(mesh)
    return mesh


def check(name, record):
    """Read the saved asset back and hold it to the converted donor, in the same centimetres and axes."""
    fitting = record['fitting']
    mesh = assets.load_asset(f'{DEST}/{name}')
    box = mesh.get_bounding_box()
    if not near(box.min, fitting['low'], .05) or not near(box.max, fitting['high'], .05):
        raise RuntimeError(f'{name} spans {box.min} to {box.max}, converted {fitting["low"]} to {fitting["high"]}')
    if mesh.get_num_triangles(0) != record['triangles']:
        raise RuntimeError(f'{name} has {mesh.get_num_triangles(0)} triangles, the client {record["triangles"]}')
    description = mesh.get_static_mesh_description(0)
    points = [description.get_vertex_position(v) for v in map(ue.VertexID, range(description.get_vertex_count()))
              if description.is_vertex_valid(v)]
    if not any(near(point, fitting['probe'], .05) for point in points):
        raise RuntimeError(f'{name} came in turned or mirrored: no vertex at {fitting["probe"]}')
    for key, location in fitting['sockets'].items():
        socket = mesh.find_socket(key)
        if not socket or not near(socket.relative_location, location, .001):
            raise RuntimeError(f'{name} has no socket {key} at {location}')
    region = description.get_vertex_instance_uv(ue.VertexInstanceID(0), 1)
    if abs(region.x) > .01 or abs(region.y - .5) > .01:
        raise RuntimeError(f'{name} lost its damage-region UV set')
    for slot in mesh.static_materials:
        if not slot.material_interface or slot.material_interface.get_name() != f'M_SW_{slot.material_slot_name}':
            raise RuntimeError(f'Unassigned finish on {name} {slot.material_slot_name}')
    proxy = mesh.get_editor_property('complex_collision_mesh')
    if (not proxy or proxy.get_name() != record['collision']['mesh'] or mesh.get_editor_property('body_setup')
            .get_editor_property('collision_trace_flag') != ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE):
        raise RuntimeError(f'{name} does not trace against its client proxy')
    distance = native_trace(mesh, record['collision']['probe'])
    ue.log(f'{name}: {mesh.get_num_triangles(0):,} client triangles, {box.min.x:.1f} to {box.max.x:.1f} cm along the bore from its Exit, '
           f'{len(fitting["sockets"])} sockets, finish {", ".join(str(s.material_slot_name) for s in mesh.static_materials)}; '
           f'traces meet the {proxy.get_num_triangles(0)}-triangle proxy at {distance:.2f} cm (proxy {record["collision"]["probe"]["proxy_cm"]}, '
           f'visible surface {record["collision"]["probe"]["render_cm"] or "none on that ray"})')


def native_trace(mesh, probe):
    """Stand the model at the origin of the editor world and trace the probe ray against it, complex collision."""
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    if world is None:
        # An untitled blank map is never saved.
        world = ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    if world is None:
        raise RuntimeError('No editor world to trace in')
    # A commandlet has no actor factory for an asset, so the mesh goes on a plain static mesh actor.
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    actor = actors.spawn_actor_from_class(ue.StaticMeshActor, ue.Vector(0, 0, 0), ue.Rotator(0, 0, 0))
    if actor is None:
        raise RuntimeError(f'Could not stand {mesh.get_name()} in the editor world')
    actor.static_mesh_component.set_static_mesh(mesh)
    actor.static_mesh_component.set_collision_profile_name('BlockAll')
    try:
        hit = ue.SystemLibrary.line_trace_single(world, ue.Vector(*probe['start_cm']), ue.Vector(*probe['end_cm']),
                                                 ue.TraceTypeQuery.TRACE_TYPE_QUERY1, True, [], ue.DrawDebugTrace.NONE, True)
        if isinstance(hit, tuple):
            hit = hit[1] if hit[0] else None
        fields = hit.to_tuple() if hit is not None else None
        if not fields or not fields[0] or fields[9] != actor:
            raise RuntimeError(f'{mesh.get_name()}: the probe trace from {probe["start_cm"]} missed the model')
        distance = fields[3]
        # A proxy-only probe meets nothing drawn, so any hit at the proxy distance is the proxy's.
        if abs(distance - probe['proxy_cm']) > .5 or (probe['render_cm'] is not None and abs(distance - probe['render_cm']) < 1.):
            raise RuntimeError(f'{mesh.get_name()}: the trace stopped at {distance:.2f} cm, the proxy is at {probe["proxy_cm"]} '
                               f'and the visible surface at {probe["render_cm"]}')
        return distance
    finally:
        actors.destroy_actor(actor)


def main():
    report = json.loads((SOURCE / 'StockWeapons.json').read_text())
    manifest = json.loads((SOURCE / 'Materials.json').read_text())
    assets.make_directory(DEST)
    meshes = {name: record for weapon in report['weapons'] for name, record in weapon['meshes'].items()}
    chosen = re.search(r'-StockWeapons=([\w,]+)', ue.SystemLibrary.get_command_line())
    if chosen:
        names = chosen.group(1).split(',')
        unknown = [n for n in names if n not in meshes]
        if unknown:
            raise RuntimeError(f'{unknown} are not in StockWeapons.json')
        meshes = {n: meshes[n] for n in names}
    textures = {}
    finishes = {slot: make_finish(slot, manifest['slots'][slot], textures) for slot in sorted({s for r in meshes.values() for s in r['slots']})}
    for name, record in meshes.items():
        import_mesh(name, finishes, record)
    for name, record in meshes.items():
        check(name, record)
    # Every asset above was saved as it was made. A selective run must not re-save the rest of the folder, which can rewrite
    # unchanged packages and send them back through the cook.
    if not chosen and not assets.save_directory(DEST, only_if_is_dirty=False, recursive=True):
        raise RuntimeError('Could not save the stock weapon package')
    ue.log(f'STOCK WEAPON IMPORT COMPLETE: {len(meshes)} models in {DEST}')


if __name__ == '__main__':
    main()
