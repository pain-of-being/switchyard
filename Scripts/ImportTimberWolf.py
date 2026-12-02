"""Import Saved/TimberWolf/<Build>/Source into that version's native Timber Wolf package.

Run after ArtSource/Chassis/TimberWolf/convert.py --build <2017|latest>, with UnrealEditor-Cmd
MechPrototype.uproject -run=pythonscript -script=Scripts/ImportTimberWolf.py -TimberWolfBuild=<2017|Latest> -nullrhi.
The 2017 and Latest versions import into separate folders and can be installed side by side.
"""
from pathlib import Path
import json
import sys
import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ImportDragonSlayer as shared

BUILDS = {'2017': '2017', 'latest': 'Latest'}


def selected_build():
    for arg in ue.SystemLibrary.get_command_line().split():
        if arg.lower().startswith('-timberwolfbuild='):
            build = arg.split('=', 1)[1].strip('"').lower()
            if build in BUILDS: return build
            raise RuntimeError(f'Unknown Timber Wolf build {build}; use 2017 or Latest')
    raise RuntimeError('Pass -TimberWolfBuild=2017 or -TimberWolfBuild=Latest')


BUILD = selected_build()
shared.SOURCE = shared.ROOT / 'Saved/TimberWolf' / BUILDS[BUILD] / 'Source'
shared.DEST = '/Game/LocalPlaytests/TimberWolf' + BUILDS[BUILD]


def main():
    source, dest = shared.SOURCE, shared.DEST
    report = json.loads((source / 'TimberWolf.json').read_text())
    if report.get('build') != BUILD:
        raise RuntimeError(f'{source} holds the {report.get("build")} export, not {BUILD}; rerun convert.py --build {BUILD}')
    shared.assets.make_directory(dest)
    hits = json.loads((source / 'Hitboxes.json').read_text())
    counts = (hits.get('body_proxy_count'), hits.get('attached_count'))
    if counts != (13, 18) or {p['region'] for p in hits['pieces']} != set(range(8)):
        raise RuntimeError('Incomplete original Timber Wolf collision; rerun convert.py for the body and attached armor')
    shared.import_hit_model('DA_TimberWolfHitModel')
    if '-TimberWolfHitsOnly' in ue.SystemLibrary.get_command_line().split():
        ue.log(f'TIMBER WOLF {BUILD.upper()} HIT IMPORT COMPLETE: 13 body and 18 attached donor proxies')
        return
    weapons_only = '-TimberWolfWeaponsOnly' in ue.SystemLibrary.get_command_line().split()
    if weapons_only:
        manifest = json.loads((source / 'Materials.json').read_text())
        finishes = {slot: shared.assets.load_asset(dest + '/Materials/M_TBR_' + slot)
                    for slot in manifest['exterior_slot_order']}
        if not all(finishes.values()):
            raise RuntimeError('Run the full import before updating weapons')
        body = shared.assets.load_asset(dest + '/SK_TimberWolfMWO')
    else:
        finishes = shared.make_finishes('stock', 'M_TBR_', 'Timber Wolf original paint')
        body = shared.import_mesh('SK_TimberWolfMWO', True, finishes)
    component = ue.SkeletalMeshComponent()
    component.set_skinned_asset_and_update(body)
    for name in report['bones']:
        if component.get_bone_index(name) < 0:
            raise RuntimeError(f'Missing native body joint {name}')
    # All weapons are rigid meshes, placed by their native muzzle and tube helpers.
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.common_meshes_properties.bake_meshes = True
    pipeline.common_meshes_properties.recompute_normals = False
    pipeline.mesh_pipeline.import_skeletal_meshes = False
    pipeline.mesh_pipeline.import_static_meshes = True
    pipeline.mesh_pipeline.collision = True
    pipeline.mesh_pipeline.build_nanite = False
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = True
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    for name, fitting in report['weapons'].items():
        args = ue.ImportAssetParameters()
        args.is_automated = True
        args.replace_existing = True
        args.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
        if not manager.import_asset(dest, manager.create_source_data(str(source / (name + '.glb'))), args):
            raise RuntimeError(f'Could not import {name}')
        mesh = shared.assets.load_asset(dest + '/' + name)
        if not isinstance(mesh, ue.StaticMesh) or mesh.get_num_triangles(0) != fitting['triangles']:
            raise RuntimeError(f'Triangle count changed for {name}')
        for i, slot in enumerate(mesh.static_materials):
            mesh.set_material(i, finishes[str(slot.material_slot_name)])
        mesh.set_editor_property('allow_cpu_access', True)
        mesh.get_editor_property('body_setup').set_editor_property('collision_trace_flag', ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        for key, xyz in fitting['sockets'].items():
            socket = mesh.find_socket(key)
            if not socket:
                socket = ue.StaticMeshSocket(outer=mesh)
                socket.set_editor_property('socket_name', key)
                mesh.add_socket(socket)
            socket.set_editor_property('relative_location', ue.Vector(*xyz))
        shared.save(mesh)
    # An older donor must not retain newer-client models from a previous import.
    for missing in report.get('compatibility', {}).get('unsupported_models', []):
        path = dest + '/' + missing['model']
        if shared.assets.does_asset_exist(path) and not shared.assets.delete_asset(path):
            raise RuntimeError('Could not remove unsupported donor model: ' + path)
    if not shared.assets.save_directory(dest, only_if_is_dirty=False, recursive=True):
        raise RuntimeError('Could not save the native Timber Wolf')
    ue.log(f'TIMBER WOLF {BUILD.upper()} NATIVE IMPORT COMPLETE: {len(report["pieces"])} body pieces, {len(report["weapons"])} weapon models')


if __name__ == '__main__': main()
