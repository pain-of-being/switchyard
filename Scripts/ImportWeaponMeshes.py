"""Bake the authored weapon models to native static meshes with UE 5.8's Python editor plugin.

Each mesh takes the chassis finishes, gets a native socket where its shots leave (`Exit`, and `Tube_NN` for each
mouth of a launcher) and answers traces against its own triangles. Bake the chassis first: it makes the finishes.
"""
import json
from pathlib import Path
import struct

import unreal as ue

MODEL = Path(__file__).resolve().parents[1] / "ArtSource" / "Weapons" / "Weapons.glb"
DEST = "/Game/Switchyard/Weapons"
MATS = "/Game/Switchyard/Chassis/Rig/Materials"
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)


def read_glb():
    with MODEL.open("rb") as f:
        magic, version, _, size, kind = struct.unpack("<4sIII4s", f.read(20))
        if (magic, version, kind) != (b"glTF", 2, b"JSON"):
            raise ValueError(f"Expected glTF 2 binary at {MODEL}")
        return json.loads(f.read(size))


def save(obj):
    if not assets.save_loaded_asset(obj, False):
        raise RuntimeError(f"Could not save {obj.get_path_name()}. See LogSavePackage for the file error.")


def near(vector, xyz, tolerance):
    return all(abs(a - b) <= tolerance for a, b in zip((vector.x, vector.y, vector.z), xyz))


def import_meshes():
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.common_meshes_properties.bake_meshes = False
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
    manager.import_asset(DEST, manager.create_source_data(str(MODEL)), params)


def finish(name, fitting):
    mesh = assets.load_asset(f"{DEST}/{name}")
    if not isinstance(mesh, ue.StaticMesh) or not mesh.get_num_triangles(0):
        raise RuntimeError(f"Missing weapon mesh {name}")
    for index, slot in enumerate(mesh.static_materials):
        material = assets.load_asset(f"{MATS}/MI_{slot.material_slot_name}")
        if not isinstance(material, ue.MaterialInterface):
            raise RuntimeError(f"{name} needs the chassis finish MI_{slot.material_slot_name}. Run ImportRangeArt.py first.")
        mesh.set_material(index, material)

    # Shots are stopped by the fitted silhouette itself, in the game and for anything that reads its triangles.
    mesh.get_editor_property("body_setup").set_editor_property("collision_trace_flag",
        ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    mesh.set_editor_property("allow_cpu_access", True)

    for key, location in fitting["sockets"].items():
        socket = mesh.find_socket(key)
        if not socket:
            socket = ue.StaticMeshSocket(outer=mesh)
            socket.set_editor_property("socket_name", key)
            mesh.add_socket(socket)
        socket.set_editor_property("relative_location", ue.Vector(*location))
        socket.set_editor_property("relative_rotation", ue.Rotator(0, 0, 0))
        socket.set_editor_property("relative_scale", ue.Vector(1, 1, 1))
    save(mesh)
    return mesh


def check(name, fitting):
    """Read the saved asset back and hold it to what was authored, in the same centimetres and axes."""
    mesh = assets.load_asset(f"{DEST}/{name}")
    box = mesh.get_bounding_box()
    if not near(box.min, fitting["low"], .05) or not near(box.max, fitting["high"], .05):
        raise RuntimeError(f"{name} spans {box.min} to {box.max}, authored {fitting['low']} to {fitting['high']}")
    description = mesh.get_static_mesh_description(0)
    points = [description.get_vertex_position(vertex) for vertex in map(ue.VertexID, range(description.get_vertex_count()))
              if description.is_vertex_valid(vertex)]
    if not any(near(point, fitting["probe"], .05) for point in points):
        raise RuntimeError(f"{name} came in turned or mirrored: no vertex at {fitting['probe']}")
    for key, location in fitting["sockets"].items():
        socket = mesh.find_socket(key)
        if not socket or not near(socket.relative_location, location, .001):
            raise RuntimeError(f"{name} has no socket {key} at {location}")
    exit_x = fitting["sockets"]["Exit"][0]
    if abs(max(point.x for point in points) - exit_x) > .05:
        raise RuntimeError(f"{name} has geometry ahead of its exit at x {exit_x}")
    # Every weapon is authored on damage region 0 of 8, which the second UV set stores as (0, 0.5).
    region = description.get_vertex_instance_uv(ue.VertexInstanceID(0), 1)
    if abs(region.x) > .01 or abs(region.y - .5) > .01:
        raise RuntimeError(f"{name} lost its damage-region UV set")
    if (mesh.get_editor_property("body_setup").get_editor_property("collision_trace_flag")
            != ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE or not mesh.get_editor_property("allow_cpu_access")):
        raise RuntimeError(f"{name} does not answer triangle traces")
    finishes = sorted(str(slot.material_slot_name) for slot in mesh.static_materials)
    for slot in mesh.static_materials:
        if not slot.material_interface or slot.material_interface.get_name() != f"MI_{slot.material_slot_name}":
            raise RuntimeError(f"Unassigned finish on {name} {slot.material_slot_name}")
    ue.log(f"{name}: {mesh.get_num_triangles(0):,} triangles, {box.min.x:.1f} to {box.max.x:.1f} cm along the bore, "
           f"Exit x {exit_x:+.1f}, {len(fitting['sockets'])} sockets, finishes {', '.join(finishes)}")


doc = read_glb()
fittings = {node["name"]: json.loads(node["extras"]["Fitting"]) for node in doc["nodes"] if "mesh" in node}
if len(fittings) != len(doc["meshes"]):
    raise RuntimeError("Every weapon in the export needs its Fitting record")
import_meshes()
for weapon, record in fittings.items():
    finish(weapon, record)
for weapon, record in fittings.items():
    check(weapon, record)
ue.log(f"Switchyard weapon mesh import passed: {len(fittings)} models in {DEST}.")
