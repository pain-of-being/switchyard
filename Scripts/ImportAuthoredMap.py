"""Validate an authored map recipe with Python, or bake and verify it in Unreal."""

import argparse
from dataclasses import dataclass
import json
import math
import os
from pathlib import Path
import re
import struct


MAPS = "/Game/LocalPlaytests"
TAG = "SwitchyardAuthoredMap"
NAME = re.compile(r"[A-Za-z][A-Za-z0-9]{0,63}")


@dataclass(frozen=True)
class Mesh:
    name: str
    path: Path
    collision: str
    location: tuple
    yaw: float


def check(condition, message):
    if not condition:
        raise ValueError(message)


def fields(value, required, optional, label):
    check(isinstance(value, dict), f"{label} must be an object")
    missing = set(required) - value.keys()
    extra = value.keys() - set(required) - set(optional)
    check(not missing, f"{label} is missing {', '.join(sorted(missing))}")
    check(not extra, f"{label} has unknown fields: {', '.join(sorted(extra))}")


def name(value, label):
    check(isinstance(value, str) and NAME.fullmatch(value), f"{label} must be 1–64 alphanumeric characters, starting with a letter")
    return value


def number(value, label):
    check(type(value) in (int, float) and abs(value) <= 10_000_000 and math.isfinite(value), f"Invalid {label}: {value}")
    return float(value)


def location(value, label):
    check(isinstance(value, list) and len(value) == 3, f"{label} must be [X, Y, Z] in Unreal centimetres")
    return tuple(number(v, label) for v in value)


def glb(root, value):
    check(isinstance(value, str) and value, "GLB file path must be a string")
    relative = Path(value)
    check(not relative.is_absolute(), f"Use a relative GLB path: {value}")
    path = (root / relative).resolve()
    check(path.is_relative_to(root) and path.suffix.lower() == ".glb" and path.is_file(), f"Missing GLB inside the recipe directory: {value}")
    with path.open("rb") as stream:
        header = stream.read(20)
        check(len(header) == 20, f"Incomplete GLB: {value}")
        magic, version, size, span, kind = struct.unpack("<4sIII4s", header)
        check(magic == b"glTF" and version == 2 and kind == b"JSON" and size == path.stat().st_size
              and 0 < span <= size - 20, f"Invalid GLB 2.0 header: {value}")
        doc = json.loads(stream.read(span))
    check(isinstance(doc, dict) and doc.get("meshes") and not doc.get("skins"), f"Expected static GLB geometry: {value}")
    check(all("uri" not in item for key in ("buffers", "images") for item in doc.get(key, ())),
          f"Embed GLB buffers and textures: {value}")
    return path


def read_recipe(path):
    path = path.resolve()
    doc = json.loads(path.read_text(encoding="utf-8-sig"))
    fields(doc, ("version", "name", "terrain", "pilot", "targets"), ("props",), "Recipe")
    check(type(doc["version"]) is int and doc["version"] == 1, "Expected recipe version 1")
    world = name(doc["name"], "Map name")
    meshes = [Mesh("Bedrock", glb(path.parent, doc["terrain"]), "solid", (0., 0., 0.), 0.)]
    props = doc.get("props", [])
    check(isinstance(props, list), "props must be an array")
    used = {"bedrock"}
    for prop in props:
        fields(prop, ("name", "file"), ("collision", "at_cm", "yaw_deg"), "Prop")
        label = name(prop["name"], "Prop name")
        check(label.casefold() not in used, f"Repeated or reserved prop name: {label}")
        used.add(label.casefold())
        style = prop.get("collision", "solid")
        check(style in ("solid", "visual", "collision"), f"Invalid collision mode for {label}")
        meshes.append(Mesh(label, glb(path.parent, prop["file"]), style,
                           location(prop.get("at_cm", [0, 0, 0]), label), number(prop.get("yaw_deg", 0), label)))
    targets = doc["targets"]
    check(isinstance(targets, list) and 1 <= len(targets) <= 32, "Provide 1–32 targets")
    sites = {}
    for index, site in enumerate([doc["pilot"], *targets]):
        label = "TrainingStart" if index == 0 else f"TrainingTarget{index}"
        fields(site, ("at_cm",), ("yaw_deg",), label)
        sites[label] = location(site["at_cm"], label), number(site.get("yaw_deg", 0), label)
    return world, meshes, sites


def bake_mesh(ue, dest, mesh):
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.common_meshes_properties.bake_meshes = True
    pipeline.common_meshes_properties.bake_pivot_meshes = False
    pipeline.mesh_pipeline.combine_static_meshes_behavior = ue.InterchangeCombineStaticMeshesBehavior.ALL
    pipeline.mesh_pipeline.import_skeletal_meshes = False
    pipeline.mesh_pipeline.collision = False
    pipeline.mesh_pipeline.build_nanite = False
    if mesh.collision == "collision":
        pipeline.mesh_pipeline.distance_field_resolution_scale = 0.0
        pipeline.mesh_pipeline.max_lumen_mesh_cards = 0
    pipeline.animation_pipeline.import_animations = False
    pipeline.material_pipeline.import_materials = mesh.collision != "collision"
    pipeline.material_pipeline.texture_pipeline.import_textures = mesh.collision != "collision"
    pipeline.use_source_name_for_asset = True
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.destination_name = "SM_" + mesh.name
    args.is_automated = True
    args.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    check(manager.import_asset(dest, manager.create_source_data(str(mesh.path)), args), f"Unreal import failed: {mesh.path}")
    asset = ue.EditorAssetLibrary.load_asset(dest + "/" + args.destination_name)
    check(isinstance(asset, ue.StaticMesh) and asset.get_num_triangles(0) > 0, f"Missing static mesh: {mesh.name}")
    if mesh.collision != "visual":
        body = asset.get_editor_property("body_setup")
        body.set_editor_property("collision_trace_flag", ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        body.set_editor_property("double_sided_geometry", True)
    return asset


def bedrock(ue, arena):
    return next(c for c in arena.get_components_by_class(ue.StaticMeshComponent) if c.get_name() == "Bedrock")


def spawn(actors, cls, ue, label, at=(0., 0., 0.), yaw=0.):
    actor = actors.spawn_actor_from_class(cls, ue.Vector(*at), ue.Rotator(yaw=yaw))
    check(actor, f"Could not place {label}")
    actor.set_actor_label(label)
    actor.set_editor_property("tags", [TAG])
    return actor


def configure(component, asset, mesh):
    component.set_static_mesh(asset)
    component.set_collision_profile_name("NoCollision" if mesh.collision == "visual" else "BlockAll")
    if mesh.collision == "collision":
        component.set_hidden_in_game(True)
        component.set_cast_shadow(False)


def trace(ue, world, at, channel, complex_trace, lift):
    x, y, z = at
    hit = ue.SystemLibrary.line_trace_single(
        world, ue.Vector(x, y, z + lift), ue.Vector(x, y, z - 100.),
        channel, complex_trace, [], ue.DrawDebugTrace.NONE, False)
    return hit.to_dict() if hit else {}


def measure(ue, world, actors, meshes, sites):
    # Wait for imported meshes and cold-loaded Chaos bodies to finish registering.
    ue.SystemLibrary.execute_console_command(world, "Editor.AsyncStaticMeshCompilationFinishAll")
    owned = {a.get_actor_label(): a for a in actors.get_all_level_actors() if a.actor_has_tag(TAG)}
    floor = bedrock(ue, owned["Switchyard Testing Grounds"])
    triangles = 0
    for mesh in meshes:
        c = floor if mesh.name == "Bedrock" else owned[mesh.name].static_mesh_component
        triangles += c.static_mesh.get_num_triangles(0)
        check(str(c.get_collision_profile_name()) == ("NoCollision" if mesh.collision == "visual" else "BlockAll"),
              f"Wrong collision profile on {mesh.name}")
        check(c.get_editor_property("hidden_in_game") == (mesh.collision == "collision"),
              f"Wrong visibility on {mesh.name}")
        check((c.get_world_location() - ue.Vector(*mesh.location)).length() < .1, f"Wrong placement on {mesh.name}")
        check(abs((c.get_world_rotation().yaw - mesh.yaw + 180) % 360 - 180) < .01,
              f"Wrong heading on {mesh.name}")
        if mesh.collision != "visual":
            check(c.static_mesh.get_editor_property("body_setup").get_editor_property("collision_trace_flag")
                  == ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE, f"Missing triangle collision: {mesh.name}")
    for label, (at, yaw) in sites.items():
        check(floor.does_socket_exist(label), f"Missing {label}")
        check((floor.get_socket_location(label) - ue.Vector(*at)).length() < .1, f"Wrong placement on {label}")
        check(abs((floor.get_socket_rotation(label).yaw - yaw + 180) % 360 - 180) < .01, f"Wrong heading on {label}")
        # Require both ordinary simple traces (movement geometry) and complex weapon sight traces.
        channel = ue.TraceTypeQuery.ECC_VISIBILITY
        for complex_trace in (False, True):
            hit = trace(ue, world, at, channel, complex_trace, 500.)
            check(hit.get("blocking_hit") and abs(hit["impact_point"].z - at[2]) <= 100.
                  and hit["impact_normal"].z >= .65,
                  f"{label} needs solid, walkable ground within 100 cm of its foot marker")
    return triangles


def run_unreal(recipe, verify):
    import unreal as ue

    name, meshes, sites = recipe
    level = f"{MAPS}/{name}"
    base = f"{MAPS}/AuthoredMaps/{name}"
    assets = ue.EditorAssetLibrary
    loading = ue.EditorLoadingAndSavingUtils
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    if verify:
        check(levels.load_level(level), f"Cannot reopen {level}")
        world = editor.get_editor_world()
    else:
        check(not assets.does_asset_exist(level) and not assets.does_directory_exist(base),
              f"Map or asset folder already exists for {name}. Give the recipe a new name to import another revision.")
        arena_cls = ue.load_class(None, "/Script/MechPrototype.RangeArena")
        check(arena_cls, "Build the Switchyard Editor target before importing")
        world = loading.new_blank_map(False)
        check(world, "Cannot create a blank map")
        arena = spawn(actors, arena_cls, ue, "Switchyard Testing Grounds")
        imported = []
        for mesh in meshes:
            dest = f"{base}/{mesh.name}"
            asset = bake_mesh(ue, dest, mesh)
            imported.append(dest)
            if mesh.name == "Bedrock":
                component = bedrock(ue, arena)
                for label, (at, yaw) in sites.items():
                    socket = ue.StaticMeshSocket(outer=asset)
                    socket.set_editor_property("socket_name", label)
                    socket.set_editor_property("relative_location", ue.Vector(*at))
                    socket.set_editor_property("relative_rotation", ue.Rotator(yaw=yaw))
                    asset.add_socket(socket)
            else:
                actor = spawn(actors, ue.StaticMeshActor, ue, mesh.name, mesh.location, mesh.yaw)
                component = actor.static_mesh_component
                component.set_mobility(ue.ComponentMobility.STATIC)
            configure(component, asset, mesh)
        triangles = measure(ue, world, actors, meshes, sites)
        for dest in imported:
            check(assets.save_directory(dest, only_if_is_dirty=False, recursive=True), f"Could not save {dest}")
        check(loading.save_map(world, level), f"Cannot save {level}")
    if verify:
        triangles = measure(ue, world, actors, meshes, sites)
    ue.log(f"AUTHORED MAP {'VERIFY' if verify else 'IMPORT'} PASSED | {level} | {len(meshes)} meshes | "
           f"{triangles} triangles | {len(sites) - 1} targets")


if "SWITCHYARD_AUTHORED_MAP" in os.environ:
    run_unreal(read_recipe(Path(os.environ["SWITCHYARD_AUTHORED_MAP"])),
               verify=os.environ.get("SWITCHYARD_AUTHORED_MAP_ACTION") == "Verify")
elif __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Validate an authored Switchyard map recipe without Unreal.")
    parser.add_argument("recipe", type=Path)
    args = parser.parse_args()
    try:
        world, meshes, sites = read_recipe(args.recipe)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(f"{world}: {len(meshes)} GLB meshes, {len(sites) - 1} targets")
