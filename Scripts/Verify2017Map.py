"""Reopen a private native world and measure its saved geometry, transforms, sockets and collision."""

import json
import math
import os
from pathlib import Path
import re
import runpy

import unreal as ue


root = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
name = os.environ["SWITCHYARD_MAP_IMPORT"]
if not re.fullmatch(r"[A-Za-z][A-Za-z0-9]*2017", name):
    raise ValueError("Invalid map name")
survey = json.loads((root / "Saved/NativeMaps2017" / name / "Survey.json").read_text())
package = "/Game/LocalPlaytests/" + name
if not ue.get_editor_subsystem(ue.LevelEditorSubsystem).load_level(package):
    raise RuntimeError("Cannot reopen " + package)
world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
# Cold editor loads register Chaos bodies when asynchronous static mesh compilation finishes.
ue.SystemLibrary.execute_console_command(world, "Editor.AsyncStaticMeshCompilationFinishAll")
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem).get_all_level_actors()
tag = "Native2017_" + name


def group(kind):
    return [a for a in actors if a.actor_has_tag(tag) and a.actor_has_tag("Native2017" + kind)]


def require(test, message):
    if not test:
        raise RuntimeError(message)


def xyz(v):
    return [v.x, v.y, v.z]


ground = group("Ground")
physics = group("Physics")
visual = group("Visual")
arena = next(a for a in ground if a.get_class().get_name() == "RangeArena")
bedrock = next(c for c in arena.get_components_by_class(ue.StaticMeshComponent) if c.get_name() == "Bedrock")
chart = arena.get_editor_property("relief_chart")
require(chart and chart.get_path_name().endswith("/T_Chart.T_Chart"), "Missing original chart")
require(len(ground) == len(survey["ground"]["meshes"]), "Ground tile count differs")
triangles = 0
tiles = set()
for actor in ground:
    comp = bedrock if actor == arena else actor.static_mesh_component
    mesh = comp.static_mesh
    if name == "ForestColony2017":
        settings = mesh.get_editor_property("nanite_settings")
        require(
            settings.enabled
            and settings.fallback_target == ue.NaniteFallbackTarget.PERCENT_TRIANGLES
            and settings.fallback_percent_triangles == 1.0,
            "Forest terrain must preserve its full collision and SM5 fallback: " + mesh.get_name(),
        )
        for slot in mesh.static_materials:
            material = slot.material_interface
            require(
                isinstance(material, ue.MaterialInstanceConstant)
                and material.get_editor_property("parent").get_name() == "M_ForestGround",
                "Missing Forest ground finish on " + mesh.get_name(),
            )
    require(
        mesh.get_editor_property("body_setup").get_editor_property("collision_trace_flag")
        == ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE,
        "Wrong collision on " + mesh.get_name(),
    )
    tiles.add(mesh.get_name())
    triangles += mesh.get_num_triangles(0)
require(tiles == set(survey["ground"]["meshes"]), "Ground meshes differ")
require(triangles == survey["ground"]["triangles"], f"Saved {triangles} terrain triangles")


def measure_instances(real, kind):
    expected = {p[kind]: p for p in survey["scene"]["prototypes"] if p[kind]}
    total = 0
    for actor in real:
        component = actor.get_component_by_class(ue.InstancedStaticMeshComponent)
        entry = expected.pop(component.static_mesh.get_name())
        rows = entry["instances"]
        count = component.get_instance_count()
        require(count == len(rows), "Lost " + entry["model"] + " instances")
        for i in range(count):
            t = component.get_instance_transform(i, True)
            r = rows[i]
            q = t.rotation
            dot = sum(a * b for a, b in zip([q.x, q.y, q.z, q.w], r[3:7]))
            require(
                math.dist(xyz(t.translation), r[:3]) < 0.15
                and abs(1 - abs(dot)) < 0.0001
                and math.dist(xyz(t.scale3d), r[7:]) < 0.002,
                f"Placement differs: {entry['model']} #{i}",
            )
        total += count
    require(not expected, "Missing instanced meshes: " + ", ".join(expected))
    return total


def trace(x, y, top, bottom, ignore):
    hit = ue.SystemLibrary.line_trace_single_for_objects(
        world,
        ue.Vector(x, y, top),
        ue.Vector(x, y, bottom),
        [ue.ObjectTypeQuery.OBJECT_TYPE_QUERY1],
        True,
        ignore,
        ue.DrawDebugTrace.NONE,
        False,
    )
    if hit:
        parts = hit.to_dict()
        if parts["blocking_hit"]:
            return parts["impact_point"], parts["hit_actor"]
    return None


record = dict(
    package=package,
    level_sha256=survey["source"]["level_sha256"],
    ground_tiles=len(ground),
    ground_triangles=triangles,
    visible_instances=measure_instances(visual, "visual"),
    collision_instances=measure_instances(physics, "collision"),
    chart=chart.get_path_name(),
    sockets={},
)
ox, oy, oz = survey["origin_m"]
zmin, zmax = ((v - oz) * 100 for v in survey["height_range_m"])
max_error = 0.0
for label, site in survey["sites"].items():
    require(bedrock.does_socket_exist(label), "Missing " + label)
    actual = bedrock.get_socket_location(label)
    source_name = "Source_" + label
    retained = bedrock.does_socket_exist(source_name)
    source = bedrock.get_socket_location(source_name) if retained else actual
    delta = math.dist(xyz(source), site["cm"])
    heading = (bedrock.get_socket_rotation(label).yaw - site["yaw"] + 180) % 360 - 180
    require(delta < 0.1 and abs(heading) < 0.005, "Survey transform differs for " + label)
    measurements = dict(entity=site["entity"], socket_error_cm=round(delta, 4), yaw_error_deg=round(heading, 5))
    if label.startswith(("Drop_", "Training")):
        x, y, z = site["cm"]
        if retained:
            require(
                math.dist([actual.x, actual.y], [x, y]) < 0.1
                and not trace(x, y, z + 500, min(z - 10000, zmin - 100), [])
                and site["terrain_m"] is not None
                and abs(actual.z - (site["terrain_m"] - oz) * 100) < 0.1,
                "Unexpected deployment override at " + label,
            )
            measurements["deployment_lift_m"] = round((actual.z - z) * 0.01, 4)
        landing = actual
        if "landing_cm" in site:
            alternate = "Landing_" + label
            require(bedrock.does_socket_exist(alternate), "Missing clear landing for " + label)
            landing = bedrock.get_socket_location(alternate)
            require(math.dist(xyz(landing), site["landing_cm"]) < 0.1, "Clear landing differs at " + label)
            measurements["landing_shift_m"] = round(math.hypot(landing.x - x, landing.y - y) * 0.01, 3)
        support = trace(landing.x, landing.y, landing.z + 500, min(landing.z - 10000, zmin - 100), [])
        require(support, "No world-static landing surface at " + label)
        measurements.update(
            landing_actor=support[1].get_actor_label(),
            marker_above_landing_m=round((z - support[0].z) / 100, 4),
        )
        ground_hit = trace(x, y, zmax + 1000, zmin - 1000, physics)
        require(bool(ground_hit) == (site["terrain_m"] is not None), "Terrain hole differs at " + label)
        if ground_hit:
            error = abs((ground_hit[0].z / 100 + oz) - site["terrain_m"]) * 100
            require(error < 1.0, f"{label} terrain differs by {error:.3f} cm")
            max_error = max(max_error, error)
            measurements.update(
                native_ground_m=site["terrain_m"],
                measured_ground_m=ground_hit[0].z / 100 + oz,
                terrain_error_cm=round(error, 4),
            )
    record["sockets"][label] = measurements

record.update(
    maximum_terrain_error_cm=round(max_error, 4),
    team_landings=sum(k.startswith("Drop_") for k in survey["sites"]),
    testing_targets=sum(k.startswith("TrainingTarget") for k in survey["sites"]),
)
require(
    record["testing_targets"] == survey["source"]["testing_targets"],
    "Training target count differs from archive",
)
require(
    record["team_landings"] + sum(k.startswith("Auxiliary_") for k in survey["sites"])
    == sum(v for k, v in survey["source"]["spawn_layers"].items() if k != "traininggrounds"),
    "Team drop count differs from archive",
)

# Use the same world-static trace as deployment at centers of native brush collision bounds.
placed_hits = []
for a in physics:
    if len(placed_hits) >= 6:
        break
    c = a.get_component_by_class(ue.InstancedStaticMeshComponent)
    points = c.static_mesh.get_bounding_box()
    center = (points.min + points.max) * 0.5
    location = c.get_instance_transform(0, True).transform_location(center)
    hit = trace(location.x, location.y, zmax + 10000, zmin - 1000, [])
    if hit and hit[1].actor_has_tag("Native2017Physics"):
        placed_hits.append(dict(mesh=hit[1].get_actor_label(), position_cm=xyz(hit[0])))
require(placed_hits or not physics, "No scenery proxy intercepted a real collision trace")
record["scenery_collision_samples"] = placed_hits
if name == "ForestColony2017":
    # The scripting methods also work on the class default object in a headless editor.
    mesh_tools = ue.get_default_object(ue.StaticMeshEditorSubsystem)
    proxies = {a.get_component_by_class(ue.InstancedStaticMeshComponent).static_mesh for a in physics}
    for mesh in proxies:
        settings = mesh_tools.get_lod_build_settings(mesh, 0)
        require(
            settings.distance_field_resolution_scale == 0 and settings.max_lumen_mesh_cards == 0,
            "Hidden Forest collision mesh retained lighting resources: " + mesh.get_name(),
        )
    record["collision_meshes_without_render_lighting"] = len(proxies)
if "decals" in survey:
    projected = {a.get_actor_label(): a for a in group("Decal")}
    expected = survey["decals"]["projectors"]
    require(len(projected) == len(expected), "Native decal count differs")
    for item in expected:
        actor = projected[f"Forest decal {item['source_offset']}"]
        decal = actor.get_component_by_class(ue.DecalComponent)
        require(
            math.dist(xyz(actor.get_actor_location()), item["centre_cm"]) < 0.15
            and math.dist(xyz(decal.get_editor_property("decal_size")), item["half_size_cm"]) < 0.1
            and decal.get_decal_material().get_name() == item["material"],
            "Forest decal differs: " + actor.get_actor_label(),
        )
    record["deferred_decals"] = len(projected)
if "water" in survey:
    surfaces = group("Water")
    require(len(surfaces) == int(bool(survey["water"]["mesh"])), "Water surface count differs")
    if surfaces:
        c = surfaces[0].static_mesh_component
        require(
            c.static_mesh.get_name() == survey["water"]["mesh"]
            and c.get_collision_enabled() == ue.CollisionEnabled.NO_COLLISION,
            "Liquid geometry or collision differs",
        )
    record.update(
        global_ocean_m=survey["ocean_m"] if survey["water"]["global_ocean"] else None,
        water_patches=len(survey["water"]["volumes"]),
    )
    if name == "ForestColony2017":
        patches = arena.get_editor_property("footstep_water_patches")
        triangles_for_steps = sum(len(patch.get_editor_property("corners")) // 3 for patch in patches)
        require(triangles_for_steps == 16607, "Saved wet-foot surfaces differ from the Forest donor")
        record.update(footstep_patches=len(patches), footstep_triangles=triangles_for_steps)
        spray = survey["water"]["forest"]["spray"]
        emitters = {a.get_actor_label(): a for a in group("WaterSpray")}
        require(len(emitters) == len(spray["emitters"]), "Waterfall spray count differs")
        for source in spray["emitters"]:
            actor = emitters[f"Forest waterfall {source['entity']} {source['source_child']}"]
            comp = actor.get_component_by_class(ue.MaterialBillboardComponent)
            elements = comp.get_editor_property("elements")
            require(
                math.dist(xyz(actor.get_actor_location()), source["cm"]) < 0.15
                and comp.get_collision_enabled() == ue.CollisionEnabled.NO_COLLISION
                and len(elements) == 1
                and elements[0].get_editor_property("material").get_name() == source["style"],
                f"Saved spray differs at {actor.get_actor_label()}: {xyz(actor.get_actor_location())}, "
                f"{comp.get_collision_enabled()}, {len(elements)} elements",
            )
        record["water_spray_layers"] = len(emitters)


out = Path(os.environ.get("SWITCHYARD_MAP_EVIDENCE") or root / "Saved/MapProof")
out.mkdir(parents=True, exist_ok=True)
(out / (name + "-verification.json")).write_text(json.dumps(record, indent=2) + "\n")
if name == "ForestColony2017":
    runpy.run_path(str(Path(__file__).with_name("VerifyForestColony.py")), run_name="__main__")
    registry = ue.AssetRegistryHelpers.get_asset_registry()
    options = ue.AssetRegistryDependencyOptions()
    local = "/Game/LocalPlaytests/Maps2017/" + name + "/"
    registry.scan_paths_synchronous([local.rstrip("/")])
    registry.scan_files_synchronous([str(root / "Content/LocalPlaytests" / (name + ".umap"))])
    packages, pending = {package}, [package]
    while pending:
        for dependency in registry.get_dependencies(pending.pop(), options) or []:
            dependency = str(dependency)
            if dependency.startswith(local) and dependency not in packages:
                packages.add(dependency)
                pending.append(dependency)
    require(all(local + "Geometry/" + m in packages for m in tiles), "Incomplete map dependency list")
    (out / (name + "-packages.txt")).write_text("\n".join(sorted(packages)) + "\n")
ue.log(
    f"NATIVE 2017 MAP VALIDATION PASSED | {name} | {triangles} triangles | {record['team_landings']} team landings | "
    f"{record['testing_targets']} targets | maximum native terrain error {max_error:.4f} cm"
)
