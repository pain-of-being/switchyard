"""Cold-load the combat Forest Colony world and compare its sightlines with the October 2017 client.

Run in UnrealEditor-Cmd with -run=pythonscript -script=<this file> -unattended -nullrhi.
The reference was measured in Cry metres before UE import. Points below are UE centimetres.
"""

import json
import math
from pathlib import Path

import unreal as ue


WORLD = "/Game/LocalPlaytests/ForestColony2017"
LEVEL_SHA256 = "b9ebad3e168c786b62fea437d77af87866aaedf72a1082497b22f3b5020a4971"
TOLERANCE_CM = 3.0

# Stock Timber Wolf eye, including its forward offset, with feet on the Training Grounds landing.
START_EYE = (-61492.833, 91811.292, 1437.947)
CROSSING_EYE = (-17288.0, 60234.0, 4300.436)
FALLS_EYE = (-23171.0, -67499.0, 1359.372)
FOREST_EYE = (31458.0, 60178.0, 5708.862)

# Endpoints on the far side of three 300 m horizontal engagements are at opposing pilot height.
# The other three endpoints lie on rendered donor faces. Only the concrete culvert has a
# physical face between its camera and its focal point.
SIGHTLINES = (
    ("StartOpen", START_EYE, (-48341.699, 64847.471, 5205.448), "", None),
    ("StartRidge", START_EYE, (-44717.046, 66940.165, 1979.809), "ground", (-50650.186, 75736.407, 1788.167)),
    ("StartBoulder", START_EYE, (-58356.979, 61975.635, 1263.7), "fc_cliff_boulder_b", (-59167.937, 69691.379, 1308.762)),
    ("Crossing", CROSSING_EYE, (-6330.0, 51906.0, 2533.0), "forestcolony_culvert_large", (-8081.266, 53236.949, 2815.465)),
    ("Falls", FALLS_EYE, (-44501.0, -65914.0, 3936.0), "", None),
    ("Treeline", FOREST_EYE, (26943.0, 70658.0, 5510.0), "", None),
)

# Original mission socket positions, yaw and the measured support elevation. Some donor
# insertion points intentionally float tens of metres above their physical landing.
DROPS = (
    ("TrainingStart", (-61497.68, 92088.96, 425.853), -89.000009, 208.777),
    ("Drop_Assault_A_Alpha_1", (-14083.13, 108252.29, 3916.455), -89.000009, 3323.128),
    ("Drop_Assault_B_Bravo_1", (179275.83, -94761.28, 11784.764), 151.999978, 10092.55),
    ("Drop_Conquest_A_Charlie_1", (1716.26, 115043.31, 9877.101), -89.000009, 4434.385),
    ("Drop_Skirmish_B_Charlie_1", (-1173.0, -167343.31, 18304.462), 140.999981, 14216.403),
    ("TrainingTarget1", (-69996.51, 104127.78, 420.284), 38.000017, 411.152),
    ("TrainingTarget8", (119.97, 21016.36, 2090.001), -88.999999, 2069.233),
)


def xyz(v):
    return [v.x, v.y, v.z]


def measure(world, name, start, end, expected_surface, expected_point):
    visibility = getattr(ue.TraceTypeQuery, "ECC_VISIBILITY", None) or ue.TraceTypeQuery.TRACE_TYPE_QUERY1
    hit = ue.SystemLibrary.line_trace_single(
        world, ue.Vector(*start), ue.Vector(*end), visibility, True, [], ue.DrawDebugTrace.NONE, False
    )
    fields = hit.to_dict() if hit else {}
    if not fields.get("blocking_hit"):
        return dict(id=name, passed=expected_point is None, first_hit=None, expected=expected_surface)
    actor = fields["hit_actor"]
    label = actor.get_actor_label()
    point = xyz(fields["impact_point"])
    error = math.dist(point, expected_point) if expected_point is not None else None
    correct_surface = (
        actor.actor_has_tag("Native2017Ground")
        if expected_surface == "ground"
        else actor.actor_has_tag("Native2017Physics") and label.lower().startswith("sm_" + expected_surface + "_")
    )
    return dict(
        id=name,
        passed=error is not None and error <= TOLERANCE_CM and correct_surface,
        first_hit=label,
        expected=expected_surface,
        point_cm=point,
        error_cm=error,
        travel_m=math.dist(start, point) / 100,
    )


def check():
    if not ue.get_editor_subsystem(ue.LevelEditorSubsystem).load_level(WORLD):
        raise RuntimeError("Could not reopen " + WORLD)
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    # Cold editor loads register Chaos bodies when asynchronous static mesh compilation finishes.
    ue.SystemLibrary.execute_console_command(world, "Editor.AsyncStaticMeshCompilationFinishAll")
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem).get_all_level_actors()
    arena = next(a for a in actors if a.get_class().get_name() == "RangeArena" and a.actor_has_tag("Native2017Ground"))
    bedrock = next(c for c in arena.get_components_by_class(ue.StaticMeshComponent) if c.get_name() == "Bedrock")
    rows = [measure(world, *ray) for ray in SIGHTLINES]
    for name, eye, floor in (("Crossing", CROSSING_EYE, 3071.266), ("Falls", FALLS_EYE, 130.202), ("Treeline", FOREST_EYE, 4479.692)):
        x, y, z = eye
        rows.append(measure(world, name + "Footing", (x, y, z + 200), (x, y, z - 1500), "ground", (x, y, floor)))
    for name, authored, yaw, floor in DROPS:
        x, y, z = authored
        row = measure(world, name + "Landing", (x, y, z + 500), (x, y, z - 10000), "ground", (x, y, floor))
        source = "Source_" + name if bedrock.does_socket_exist("Source_" + name) else name
        if bedrock.does_socket_exist(name) and bedrock.does_socket_exist(source):
            row["marker_error_cm"] = math.dist(xyz(bedrock.get_socket_location(source)), authored)
            row["heading_error_deg"] = abs((bedrock.get_socket_rotation(name).yaw - yaw + 180) % 360 - 180)
            row["passed"] &= row["marker_error_cm"] < 0.2 and row["heading_error_deg"] < 0.005
        else:
            row.update(passed=False, missing_socket=name)
        rows.append(row)
    failed = [r["id"] for r in rows if not r["passed"]]
    root = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
    report = root / "Saved" / "ForestColonyReview" / "ColdSightlines.json"
    report.parent.mkdir(parents=True, exist_ok=True)
    record = dict(world=WORLD, donor_sha256=LEVEL_SHA256, tolerance_cm=TOLERANCE_CM, failed=failed, checks=rows)
    report.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
    if failed:
        raise RuntimeError(f"Forest Colony sightlines failed {', '.join(failed)}; see {report}")
    ue.log(f"Forest Colony sightlines PASSED {len(rows)} checks | {report}")


check()
