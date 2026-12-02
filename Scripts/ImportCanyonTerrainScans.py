"""Apply the verified terrain scans to the local October 2017 Canyon: the 19.2 m riverbank and the western scanned cliff.

Both were verified in private DX12/SM6 studies (collision, placement, traversal, packaged frames). This ports exactly those assets and
placements into the normal playable level. It designs nothing new.

  UnrealEditor-Cmd.exe MechPrototype.uproject /Engine/Maps/Entry -run=pythonscript -script=Scripts/ImportCanyonTerrainScans.py
      -NullRHI -NoShaderCompile -unattended -nosound -nop4
  -TerrainScanStage=assets|place|audit|all   (default all). audit measures only and saves nothing.

ImportRetailCanyon.py calls main() after write_level() for the 2017 import when the sources below are installed, so a full reimport
keeps them. Everything is idempotent: assets are re-imported only when their recorded source hash differs, the level actors carry their
own tag (write_level only destroys RetailImport actors), a second run changes and saves nothing, and nothing is ever duplicated.

Sources live in Saved/ClassicCanyon2017/TerrainScans (installed once from the study folders with sha256 verification). The meshes,
materials and textures are written under /Game/LocalPlaytests/TerrainScans, which git ignores. The material parent chain reuses the
Canyon's own MI_Layer04 and ground textures. The rock scan is Rock Face 02 by Dario Barresi, processed by Rico Cilliers for Poly Haven (CC0).
"""
import csv
import hashlib
import json
import math
from pathlib import Path
import re
import shutil
import sys
import time

import unreal as ue

ROOT = Path(__file__).resolve().parents[1]
COMMAND_LINE = ue.SystemLibrary.get_command_line()
SOURCES = ROOT / "Saved" / "ClassicCanyon2017" / "TerrainScans"
LOGS = ROOT / "Saved" / "TerrainScans" / "Logs"
LEVEL = "/Game/LocalPlaytests/CanyonNetwork2017"
DEST = "/Game/LocalPlaytests/TerrainScans"
LAYER04 = "/Game/LocalPlaytests/ClassicCanyon2017/Materials/MI_Layer04"
TAG = "CanyonTerrainScan"
SOURCE_KEY = "CanyonTerrainScanSha256"
SURVEY_SHA = "d015fa54f2c7b414ab320047d1591f007a1647679929cb115da252a958320895"

assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
meshes = ue.get_default_object(ue.StaticMeshEditorSubsystem)

# ---- the verified inputs ---------------------------------------------------------------------------------------------------------------

STUDY_BANK = ROOT / "Saved" / "DX12Trials" / "Riverbank"
STUDY_CLIFF = ROOT / "Saved" / "DX12Candidates" / "WesternBridge-Rock-h01Jys5B"
BANK = dict(
    glb="Riverbank/SM_RiverbankPilot.glb", study=STUDY_BANK / "SM_RiverbankPilot.glb",
    sha256="0bc242943f9f0d38e166b6197c4d6b447185d352dd2b6e0b925c2791ccb95ec2", triangles=33120, uv_channels=3,
    bounds=((-114900.0, -20550.0, -353.5), (-112700.0, -18650.0, -5.0)), tolerance=5.0,
    asset=DEST + "/Riverbank/SM_RiverbankPilot", label="Canyon riverbank scan (19.2 m)",
    tags=[TAG, "TerrainScanRiverbank", "CanyonGround"])
# Study placement (RunBridge.ps1): authored pivot, rotation 0, scale 1, no embed, at the study anchor.
CLIFF = dict(
    folder="Cliff", asset=DEST + "/Cliff/SM_Cliff_Nanite", mesh_triangles=29564, location=(31650.0, -76760.0, 1930.0),
    rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0), label="Canyon western cliff scan", tags=[TAG, "TerrainScanCliff", "CanyonScenery"],
    files={  # path under SOURCES/Cliff -> (study source, sha256 from the study's Files.json)
        "Content/BridgeFeature/SM_Cliff_Nanite.uasset": "bdacd3a99f53e71ad0eade9bcec58ca923d0ba9d556eb73898a5144fc2a58b97",
        "Content/RockScanStudy/MI_RockFace02Canyon.uasset": "b5a40cd634820e2a3df7f9159852afbcd24e0331ebd2fa05342203cf2c1eb657",
        "Content/RockScanStudy/M_RockFace02Canyon.uasset": "c29cd714d35f05aec4e0c06bf320aba68bf7f498b03da082150242e5a1fb3dfe",
        "Content/RockScanStudy/T_RockFace02_ARM.uasset": "d737bb0566f076d867b045de9a07e2d1874341cf8616b7a8c886691e6b67a411",
        "Content/RockScanStudy/T_RockFace02_Color.uasset": "a290f949fd914e911249f1fcc41ef262d295804969252ca92c169e41df99e9b7",
        "Content/RockScanStudy/T_RockFace02_Normal.uasset": "fae690dc0b2da3dad8cece95882bcf3a16ecd6161b6ca14e669a712eb694d500"},
    # Old package -> new package. The textures come first so each rename can rewrite the packages that reference it.
    moves=(("/Game/RockScanStudy/T_RockFace02_Color", "T_RockFace02_Color"), ("/Game/RockScanStudy/T_RockFace02_Normal", "T_RockFace02_Normal"),
           ("/Game/RockScanStudy/T_RockFace02_ARM", "T_RockFace02_ARM"), ("/Game/RockScanStudy/M_RockFace02Canyon", "M_RockFace02Canyon"),
           ("/Game/RockScanStudy/MI_RockFace02Canyon", "MI_RockFace02Canyon"), ("/Game/BridgeFeature/SM_Cliff_Nanite", "SM_Cliff_Nanite")))
CREDIT = "Rock Face 02 by Dario Barresi, processed by Rico Cilliers for Poly Haven (CC0). https://polyhaven.com/a/rock_face_02"
VIS = getattr(ue.TraceTypeQuery, "ECC_VISIBILITY", None) or ue.TraceTypeQuery.TRACE_TYPE_QUERY1
STATIC = getattr(ue.ObjectTypeQuery, "ECC_WORLD_STATIC", None) or ue.ObjectTypeQuery.OBJECT_TYPE_QUERY1


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def log(message):
    ue.log("TerrainScans | " + message)


def stage():
    found = re.search(r"-TerrainScanStage=(\w+)", COMMAND_LINE)
    return found.group(1).lower() if found else "all"


# ---- installed sources -----------------------------------------------------------------------------------------------------------------

def install_sources():
    """Copy the verified study inputs into Saved/ClassicCanyon2017/TerrainScans once, checking every sha256."""
    wanted = [(SOURCES / BANK["glb"], BANK["study"], BANK["sha256"])]
    wanted += [(SOURCES / "Cliff" / rel, STUDY_CLIFF / "StudyInputs" / rel, sha) for rel, sha in CLIFF["files"].items()]
    for target, study, expected in wanted:
        if target.is_file() and sha256(target) == expected:
            continue
        if not study.is_file():
            raise FileNotFoundError(f"Neither the installed {target} nor the study input {study} is available")
        if sha256(study) != expected:
            raise ValueError(f"{study} is not the verified study file (sha256 differs)")
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(study, target)
        log(f"installed {target.relative_to(SOURCES)}")
    receipt = {"schema": 1, "survey_level_sha256": SURVEY_SHA, "credit": CREDIT,
               "riverbank": {"file": BANK["glb"], "sha256": BANK["sha256"], "study": str(STUDY_BANK), "triangles": BANK["triangles"]},
               "cliff": {"files": CLIFF["files"], "study": str(STUDY_CLIFF), "source_triangles": CLIFF["mesh_triangles"],
                         "placement_cm": {"location": CLIFF["location"], "rotation_deg": CLIFF["rotation"], "scale": CLIFF["scale"],
                                          "from": "RunBridge.ps1: -ScanAuthored -ScanRotation=0 -ScanSX/SY/SZ=1 -ScanEmbed=0 at the default anchor"}}}
    (SOURCES / "TerrainScans.json").write_text(json.dumps(receipt, indent=2))
    (SOURCES / "Cliff" / "Credit.txt").write_text(CREDIT + "\n")


def sources_installed():
    try:
        return (SOURCES / BANK["glb"]).is_file() and sha256(SOURCES / BANK["glb"]) == BANK["sha256"] and all(
            (SOURCES / "Cliff" / rel).is_file() and sha256(SOURCES / "Cliff" / rel) == sha for rel, sha in CLIFF["files"].items())
    except OSError:
        return False


# ---- assets ----------------------------------------------------------------------------------------------------------------------------

def ensure_riverbank():
    """SM_RiverbankPilot from the verified GLB (Interchange, no Nanite, no generated simple collision), the Canyon's MI_Layer04 in slot 0 and
    triangle collision as simple. Reimported only when the recorded source hash differs."""
    existing = assets.load_asset(BANK["asset"]) if assets.does_asset_exist(BANK["asset"]) else None
    if existing and assets.get_metadata_tag(existing, SOURCE_KEY) == BANK["sha256"]:
        return existing, False
    layer04 = assets.load_asset(LAYER04)
    if not layer04:
        raise RuntimeError("Missing " + LAYER04)
    folder = BANK["asset"].rsplit("/", 1)[0]
    assets.make_directory(folder)
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.common_meshes_properties.bake_meshes = False
    pipeline.mesh_pipeline.combine_static_meshes_behavior = ue.InterchangeCombineStaticMeshesBehavior.DO_NOT_COMBINE
    pipeline.mesh_pipeline.import_skeletal_meshes = False
    pipeline.mesh_pipeline.collision = False
    pipeline.mesh_pipeline.build_nanite = False
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = True
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    params = ue.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    params.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    if not manager.import_asset(folder, manager.create_source_data(str(SOURCES / BANK["glb"])), params):
        raise RuntimeError("Interchange import of SM_RiverbankPilot.glb failed")
    mesh = assets.load_asset(BANK["asset"])
    if not isinstance(mesh, ue.StaticMesh):
        found = [p for p in assets.list_assets(folder, recursive=False) if isinstance(assets.load_asset(p), ue.StaticMesh)]
        raise RuntimeError(f"The import did not produce {BANK['asset']}; the folder holds {found}")
    mesh.set_material(0, layer04)
    body = mesh.get_editor_property("body_setup")
    body.set_editor_property("collision_trace_flag", ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    body.set_editor_property("double_sided_geometry", True)
    assets.set_metadata_tag(mesh, SOURCE_KEY, BANK["sha256"])
    if not assets.save_loaded_asset(mesh, False):
        raise RuntimeError("Cannot save SM_RiverbankPilot")
    log(f"imported SM_RiverbankPilot ({mesh.get_num_triangles(0)} triangles)")
    return mesh, True


def check_riverbank(mesh):
    box = mesh.get_bounding_box()
    low, high = BANK["bounds"]
    body = mesh.get_editor_property("body_setup")
    problems = []
    if mesh.get_num_triangles(0) != BANK["triangles"]:
        problems.append(f"{mesh.get_num_triangles(0)} triangles, expected {BANK['triangles']}")
    if meshes.get_num_uv_channels(mesh, 0) < BANK["uv_channels"]:
        problems.append("fewer than 3 UV channels")
    for got, want, name in ((box.min, low, "min"), (box.max, high, "max")):
        if max(abs(got.x - want[0]), abs(got.y - want[1]), abs(got.z - want[2])) > BANK["tolerance"]:
            problems.append(f"bounds {name} {got} differs from {want}")
    if mesh.get_material(0) is None or mesh.get_material(0).get_path_name().split(".")[0] != LAYER04:
        problems.append("slot 0 is not the Canyon MI_Layer04")
    if body.get_editor_property("collision_trace_flag") != ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE or not body.get_editor_property("double_sided_geometry"):
        problems.append("collision is not complex-as-simple double-sided")
    if meshes.get_nanite_settings(mesh).enabled:
        problems.append("Nanite must stay off on the bank so every triangle is the collision")
    return problems


def ensure_cliff():
    """The approved 29,564-triangle scan (Nanite variant with a 100% full-detail fallback) and its material chain, moved to
    /Game/LocalPlaytests/TerrainScans/Cliff with editor renames so every internal reference is rewritten (a file copy would keep the
    study's /Game/RockScanStudy paths). The staging copy is removed again."""
    existing = assets.load_asset(CLIFF["asset"]) if assets.does_asset_exist(CLIFF["asset"]) else None
    mesh_sha = CLIFF["files"]["Content/BridgeFeature/SM_Cliff_Nanite.uasset"]
    destination = CLIFF["asset"].rsplit("/", 1)[0]
    if existing:
        recorded = assets.get_metadata_tag(existing, SOURCE_KEY)
        if recorded == mesh_sha:
            return existing, False
        if recorded:
            raise RuntimeError(f"{CLIFF['asset']} records a different source ({recorded}); not replacing it")
        # An earlier run moved the chain but stopped before writing its receipt: finish that, never repeat the move.
        return finish_cliff(existing, destination, mesh_sha), True
    staging = [ROOT / "Content" / "RockScanStudy", ROOT / "Content" / "BridgeFeature"]
    ours = {Path(rel).name for rel in CLIFF["files"]}
    for stale in staging:
        if stale.exists():
            if {p.name for p in stale.rglob("*") if p.is_file()} - ours:
                raise RuntimeError(f"{stale} holds files this script did not stage; refusing to touch it")
            shutil.rmtree(stale)
    try:
        for rel in CLIFF["files"]:
            target = ROOT / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(SOURCES / "Cliff" / rel, target)
        registry = ue.AssetRegistryHelpers.get_asset_registry()
        registry.scan_paths_synchronous(["/Game/RockScanStudy", "/Game/BridgeFeature"], True)
        assets.make_directory(destination)
        for old, name in CLIFF["moves"]:
            if not assets.rename_asset(old, destination + "/" + name):
                raise RuntimeError(f"Cannot move {old}")
        for name in ("/Game/RockScanStudy", "/Game/BridgeFeature"):
            if assets.does_directory_exist(name):
                assets.delete_directory(name)
    finally:
        for stale in staging:
            if stale.exists():
                shutil.rmtree(stale, ignore_errors=True)
    return finish_cliff(assets.load_asset(CLIFF["asset"]), destination, mesh_sha), True


def finish_cliff(mesh, destination, mesh_sha):
    assets.set_metadata_tag(mesh, SOURCE_KEY, mesh_sha)
    for name in ("T_RockFace02_Color", "T_RockFace02_Normal", "T_RockFace02_ARM", "M_RockFace02Canyon", "MI_RockFace02Canyon"):
        assets.save_loaded_asset(assets.load_asset(destination + "/" + name), False)
    if not assets.save_loaded_asset(mesh, False):
        raise RuntimeError("Cannot save SM_Cliff_Nanite")
    log("the cliff scan chain is in " + destination)
    return mesh


def check_cliff(mesh):
    problems = []
    settings = meshes.get_nanite_settings(mesh)
    body = mesh.get_editor_property("body_setup")
    material = mesh.get_material(0)
    parent = material.get_editor_property("parent") if material else None
    if mesh.get_num_triangles(0) != CLIFF["mesh_triangles"]:
        problems.append(f"{mesh.get_num_triangles(0)} LOD0 triangles, expected {CLIFF['mesh_triangles']}")
    if not settings.enabled or settings.get_editor_property("fallback_percent_triangles") < 0.999:
        problems.append("Nanite with a 100% fallback is required so D3D11/Vulkan render every triangle")
    if body.get_editor_property("collision_trace_flag") != ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE or not body.get_editor_property("double_sided_geometry"):
        problems.append("collision is not complex-as-simple double-sided")
    if material is None or not material.get_path_name().startswith(DEST + "/Cliff/MI_RockFace02Canyon"):
        problems.append("slot 0 is not the relocated MI_RockFace02Canyon")
    if parent is None or not parent.get_path_name().startswith(DEST + "/Cliff/M_RockFace02Canyon") or not parent.get_editor_property("used_with_nanite"):
        problems.append("the master material is missing or lacks the Nanite shader usage")
    # Reference check on the saved packages: no asset path under the study folders, and the master samples the three scan textures at their new path.
    folder = ROOT / "Content" / DEST.removeprefix("/Game/") / "Cliff"
    stale = []
    for package in folder.glob("*.uasset"):
        stale += [f"{package.name}: {m.group().decode()}" for m in re.finditer(rb"/Game/(?:RockScanStudy|BridgeFeature)/\w+", package.read_bytes())]
    master = (folder / "M_RockFace02Canyon.uasset").read_bytes() if (folder / "M_RockFace02Canyon.uasset").is_file() else b""
    missing = [n for n in ("Color", "Normal", "ARM") if f"{DEST}/Cliff/T_RockFace02_{n}".encode() not in master]
    if stale or missing:
        problems.append(f"study references {stale} or scan textures not referenced by the master {missing}")
    return problems


# ---- level placement -------------------------------------------------------------------------------------------------------------------

def open_level():
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    if not world or not world.get_path_name().startswith(LEVEL + "."):
        if not levels.load_level(LEVEL):
            raise RuntimeError("Cannot open " + LEVEL)
        world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    return world


def scan_actors(kind):
    return [a for a in actors.get_all_level_actors() if f"TerrainScan{kind}" in [str(t) for t in a.tags]]


def place(kind, spec, mesh, location, rotation, scale):
    """Create or update the one actor of this scan, in place. Returns (actor, changed)."""
    found = scan_actors(kind)
    changed = False
    for extra in found[1:]:
        actors.destroy_actor(extra)
        changed = True
    actor = found[0] if found else None
    if actor is None:
        actor = actors.spawn_actor_from_class(ue.StaticMeshActor, ue.Vector(), ue.Rotator())
        changed = True
    part = actor.static_mesh_component
    want_tags = sorted(spec["tags"])
    if actor.get_actor_label() != spec["label"]:
        actor.set_actor_label(spec["label"]); changed = True
    if sorted(str(t) for t in actor.tags) != want_tags:
        actor.set_editor_property("tags", spec["tags"]); changed = True
    if part.static_mesh != mesh:
        part.set_static_mesh(mesh); changed = True
    if part.mobility != ue.ComponentMobility.STATIC:
        part.set_mobility(ue.ComponentMobility.STATIC); changed = True
    if str(part.get_collision_profile_name()) != "BlockAll":
        part.set_collision_profile_name("BlockAll"); changed = True
    if part.get_editor_property("generate_overlap_events"):
        part.set_editor_property("generate_overlap_events", False); changed = True
    loc, rot, scl = actor.get_actor_location(), actor.get_actor_rotation(), actor.get_actor_scale3d()
    near = lambda a, b: all(abs(x - y) < 1e-3 for x, y in zip(a, b))
    if not (near(loc.to_tuple(), location) and near((rot.pitch, rot.yaw, rot.roll), rotation) and near(scl.to_tuple(), scale)):
        actor.set_actor_location_and_rotation(ue.Vector(*location), ue.Rotator(pitch=rotation[0], yaw=rotation[1], roll=rotation[2]), False, True)
        actor.set_actor_scale3d(ue.Vector(*scale)); changed = True
    return actor, changed


# ---- audit -----------------------------------------------------------------------------------------------------------------------------

def finish_building(centre, radius, skip_prefix="Canyon Network 2017"):
    """In a commandlet editor world a static mesh answers traces only after its async build finishes, and reading its material count waits for that."""
    forced = []
    for a in actors.get_all_level_actors():
        if a.get_actor_label().startswith(skip_prefix):
            continue
        origin, extent = a.get_actor_bounds(False)
        if max(abs(centre[0] - origin.x) - extent.x, abs(centre[1] - origin.y) - extent.y, abs(centre[2] - origin.z) - extent.z) < radius:
            for part in a.get_components_by_class(ue.StaticMeshComponent):
                part.get_num_materials()
            forced.append(a.get_actor_label())
    return forced


def trace(world, a, b, complex_=True, ignore=(), objects=False):
    if objects:
        hit = ue.SystemLibrary.line_trace_single_for_objects(world, a, b, [STATIC], complex_, list(ignore), ue.DrawDebugTrace.NONE, True)
    else:
        hit = ue.SystemLibrary.line_trace_single(world, a, b, VIS, complex_, list(ignore), ue.DrawDebugTrace.NONE, True)
    if hit is None:
        return None
    fields = hit.to_tuple()    # blocking, overlap, time, distance, location, impact_point, normal, impact_normal, material, actor, component, ...
    return dict(distance=fields[3], point=fields[5], actor=fields[9])


def audit_bank(world, bank_actor):
    """The study's 6,205-ray vertical grid. 5,573 rays reach the bank, 632 perimeter rays reach the native terrain over the recessed skirt,
    the native terrain lies under every bank ray, and simple, complex and object traces agree to 0 cm."""
    finish_building((-113800.0, -19600.0, 0.0), 3500.0)
    top, bottom = 500.0, -600.0
    counts = dict(rays=0, bank=0, native_rim=0, other=0, miss=0, underneath_native=0, trace_mismatch=0, max_distance_delta_cm=0.0)
    relief = []
    for ix in range(85):
        for iy in range(73):
            x, y = -114850.0 + 25.0 * ix, -20500.0 + 25.0 * iy
            a, b = ue.Vector(x, y, top), ue.Vector(x, y, bottom)
            counts["rays"] += 1
            full = trace(world, a, b)
            if full is None:
                counts["miss"] += 1
                continue
            if full["actor"] == bank_actor:
                counts["bank"] += 1
                for other in (trace(world, a, b, complex_=False), trace(world, a, b, objects=True)):
                    if other is None or other["actor"] != full["actor"] or abs(other["distance"] - full["distance"]) > 0.01:
                        counts["trace_mismatch"] += 1
                    elif other:
                        counts["max_distance_delta_cm"] = max(counts["max_distance_delta_cm"], abs(other["distance"] - full["distance"]))
                under = trace(world, a, b, ignore=[bank_actor])
                if under and under["actor"].get_actor_label() == "CN_Ground_1_3":
                    counts["underneath_native"] += 1
                    relief.append(full["point"].z - under["point"].z)
            elif full["actor"].get_actor_label() == "CN_Ground_1_3":
                counts["native_rim"] += 1
            else:
                counts["other"] += 1
    counts["relief_over_native_cm"] = [round(min(relief), 2), round(max(relief), 2)] if relief else None
    return counts


def study_rays():
    path = STUDY_CLIFF / "Physics-TimberWolf-Nanite-Classic" / "Frames" / "Rays.csv"
    if not path.is_file():
        return None
    with open(path, newline="") as stream:
        return {(int(r["x"]), int(r["z"])): (r["complexRock"] == "1", float(r["complexDistanceCm"])) for r in csv.DictReader(stream)}


def audit_cliff(world, cliff_actor):
    """The study's 9 x 7 wall grid along the wall normal: 48 rays reach the scan, simple and complex agree, and every ray distance equals the
    study's recorded value (so the placement is the studied one)."""
    anchor = CLIFF["location"]
    finish_building(anchor, 4000.0)
    n = (.33, -.92, .23)
    length = math.sqrt(sum(c * c for c in n)); n = tuple(c / length for c in n)
    cross = lambda a, b: (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    unit = lambda v: tuple(c / math.sqrt(sum(d * d for d in v)) for c in v)
    across = unit(cross((0.0, 0.0, 1.0), n)); up = unit(cross(n, across))
    reference = study_rays()
    result = dict(rays=0, scan_hits=0, simple_complex_mismatches=0, distance_matches_study=0, distance_mismatches_study=[], misses=0, relief_cm=None)
    relief = []
    for xx in range(-4, 5):
        for zz in range(-3, 4):
            point = tuple(anchor[i] + across[i] * xx * 85.0 + up[i] * zz * 80.0 for i in range(3))
            a = ue.Vector(*(point[i] + n[i] * 1800.0 for i in range(3))); b = ue.Vector(*(point[i] - n[i] * 1800.0 for i in range(3)))
            result["rays"] += 1
            full, simple = trace(world, a, b), trace(world, a, b, complex_=False)
            if full is None:
                result["misses"] += 1
                continue
            on_scan = full["actor"] == cliff_actor
            if on_scan:
                result["scan_hits"] += 1
                if simple is None or simple["actor"] != full["actor"] or abs(simple["distance"] - full["distance"]) > 0.01:
                    result["simple_complex_mismatches"] += 1
                bare = trace(world, a, b, ignore=[cliff_actor])
                if bare:
                    relief.append(bare["distance"] - full["distance"])
            if reference is not None:
                study_hit, study_distance = reference[(xx, zz)]
                if study_hit == on_scan and abs(study_distance - full["distance"]) < 0.05:
                    result["distance_matches_study"] += 1
                else:
                    result["distance_mismatches_study"].append((xx, zz, on_scan, round(full["distance"], 3), study_hit, study_distance))
    result["relief_cm"] = [round(min(relief), 1), round(max(relief), 1)] if relief else None
    result["study_reference"] = "Rays.csv" if reference is not None else "unavailable"
    return result


def verify_bridge_clearance(cliff_actor):
    """The survey-drop checks sweep a capsule 58 m across the canyon at the bridge and ray down at its deck: the cliff must stay clear of both."""
    origin, extent = cliff_actor.get_actor_bounds(False)
    span = dict(x=(27241.0 - 2900.0, 27241.0 + 2900.0), y=(-80820.0 - 1200.0, -80820.0 + 1200.0))
    clear_x = origin.x + extent.x < span["x"][0] or origin.x - extent.x > span["x"][1]
    clear_y = origin.y + extent.y < span["y"][0] or origin.y - extent.y > span["y"][1]
    return dict(cliff_bounds_cm=dict(min=[round(origin.x - extent.x), round(origin.y - extent.y), round(origin.z - extent.z)],
                                      max=[round(origin.x + extent.x), round(origin.y + extent.y), round(origin.z + extent.z)]),
                capsule_sweep_corridor_cm=span, clear_of_bridge_sweep=bool(clear_x or clear_y))


def check_audit(report):
    bank, cliff, problems = report["riverbank"], report["cliff"], []
    if bank["bank"] != 5573 or bank["native_rim"] != 632 or bank["miss"] or bank["other"]:
        problems.append(f"bank grid {bank}")
    if bank["underneath_native"] != bank["bank"] or bank["trace_mismatch"]:
        problems.append("the native terrain is not intact under the bank or simple/complex/object traces disagree")
    if cliff["scan_hits"] != 48 or cliff["simple_complex_mismatches"] or cliff["misses"]:
        problems.append(f"cliff grid {cliff}")
    if cliff["study_reference"] == "Rays.csv" and cliff["distance_matches_study"] != 63:
        problems.append(f"the cliff ray distances differ from the study's: {cliff['distance_mismatches_study'][:4]}")
    if not report["bridge"]["clear_of_bridge_sweep"]:
        problems.append("the cliff intrudes on the bridge survey sweep")
    return problems


# ---- entry point -----------------------------------------------------------------------------------------------------------------------

def main():
    mode = stage()
    LOGS.mkdir(parents=True, exist_ok=True)
    started = time.time()
    summary = dict(stage=mode)
    if mode != "audit":
        if not sources_installed():
            install_sources()
    bank_mesh = assets.load_asset(BANK["asset"]) if assets.does_asset_exist(BANK["asset"]) else None
    cliff_mesh = assets.load_asset(CLIFF["asset"]) if assets.does_asset_exist(CLIFF["asset"]) else None
    if mode in ("assets", "place", "all"):
        bank_mesh, bank_new = ensure_riverbank()
        cliff_mesh, cliff_new = ensure_cliff()
        summary["assets_written"] = dict(riverbank=bank_new, cliff=cliff_new)
        problems = check_riverbank(bank_mesh) + check_cliff(cliff_mesh)
        if problems:
            raise RuntimeError("Terrain scan assets failed their checks: " + "; ".join(problems))
        summary["asset_checks"] = "passed"
    if mode == "assets":
        (LOGS / "TerrainScans-assets.json").write_text(json.dumps(summary, indent=2))
        log("assets ready")
        return summary
    if not bank_mesh or not cliff_mesh:
        raise RuntimeError("The scan assets are not installed under " + DEST)
    world = open_level()
    changed = False
    bank_actor = cliff_actor = None
    if mode in ("place", "all"):
        bank_actor, bank_changed = place("Riverbank", BANK, bank_mesh, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
        cliff_actor, cliff_changed = place("Cliff", CLIFF, cliff_mesh, CLIFF["location"], CLIFF["rotation"], CLIFF["scale"])
        changed = bank_changed or cliff_changed
    else:
        bank_actor, cliff_actor = (scan_actors("Riverbank") or [None])[0], (scan_actors("Cliff") or [None])[0]
        if not bank_actor or not cliff_actor:
            raise RuntimeError("The level has no terrain scan actors to audit")
    summary["level_changed"] = changed
    for a in (bank_actor, cliff_actor):
        a.static_mesh_component.get_num_materials()
    report = dict(riverbank=audit_bank(world, bank_actor), cliff=audit_cliff(world, cliff_actor), bridge=verify_bridge_clearance(cliff_actor))
    report["actors"] = {kind: dict(label=a.get_actor_label(), tags=[str(t) for t in a.tags], mesh=a.static_mesh_component.static_mesh.get_path_name(),
                                   location=[round(v, 3) for v in a.get_actor_location().to_tuple()], collision=str(a.static_mesh_component.get_collision_profile_name()))
                        for kind, a in (("riverbank", bank_actor), ("cliff", cliff_actor))}
    report["counts"] = dict(riverbank_actors=len(scan_actors("Riverbank")), cliff_actors=len(scan_actors("Cliff")), tagged=len([a for a in actors.get_all_level_actors() if TAG in [str(t) for t in a.tags]]))
    problems = check_audit(report)
    if report["counts"]["riverbank_actors"] != 1 or report["counts"]["cliff_actors"] != 1:
        problems.append("duplicate or missing scan actors")
    report["problems"] = problems
    (LOGS / "TerrainScans-audit.json").write_text(json.dumps(report, indent=2))
    if problems:
        raise RuntimeError("Terrain scan audit failed, the level was not saved: " + "; ".join(problems))
    if changed and mode in ("place", "all"):
        if not levels.save_current_level():
            raise RuntimeError("Cannot save " + LEVEL)
        log("saved the level with the terrain scans")
    summary.update(audit="passed", seconds=round(time.time() - started, 1))
    (LOGS / "TerrainScans-summary.json").write_text(json.dumps(summary, indent=2))
    log("done " + json.dumps(summary))
    return summary


if __name__ == "__main__":
    main()
