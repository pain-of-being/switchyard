"""Prepare the Forest Colony cliff scenery finish: physical rock relief and roughness for the four cliff material slots.

The repeated vertical rock faces (fc_cliff_walls dry, moss and wet, and fc_cliff_boulder) were exported by prepare.py with only a
diffuse map and a tint, so they read flat. This adds, beside them in the prepared world folder, three packed maps and a manifest
that Scripts/ForestColonyCliffs.py turns into materials on the same four existing MIs:

    Textures/T_FC_CliffRock_NR.png     R,G tangent normal x,y (DirectX, green down), B = 0.5 + roughness deviation. A CC0 cliff
                                       scan at its photographed size, projected along the world axes
    Textures/T_FC_CliffStrata_NR.png   R,G tangent normal x,y of the client's own bump map for the face (it lines up with the
                                       diffuse's cracks); used through the mesh UVs
    Textures/T_FC_CliffMoss_C.png      the client's moss layer: RGB colour, A gloss
    ForestCliffs.json                  per existing MI name ("slots"): which maps, scale, strengths, roughness, with checks,
                                       hashes, credits, the method and review cameras

    python forest_cliffs.py "<client>/Game" Saved/NativeMaps2017/ForestColony2017 [--cache DIR] [--offline]
    python forest_cliffs.py --pin            # refresh ForestCliffs/Sources.json from the Poly Haven API

Colour is never touched: the native macro colour, the painted moss and wet darkening in each diffuse and the tints stay as exported,
and no geometry or collision is read. A rerun leaves unchanged files alone. --cameras adds optional evidence (mesh fit, review
cameras) under <cache>/Cliffs/ and costs a terrain parse and ray tests, so ordinary preparation only extracts materials.
"""
import argparse
from contextlib import ExitStack
from io import BytesIO
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import numpy as np
from PIL import Image

from archive import approved_record, index
from forest_ground import api, curl_agreement, fetch, limit_slope, md5, sha256, unit, write_if_changed

ROOT = HERE.parents[1]
SOURCES = HERE / "ForestCliffs" / "Sources.json"
CACHE = ROOT / "Saved" / "ForestColonyArt"
SLUG, WORLD = "forestcolony", "ForestColony2017"
# Bump when the maths below changes, so a stale manifest is recognisable.
RECIPE = 1
SCAN = "marble_cliff_03"

# The four slots, found in Survey.json by their original material file, not by the hashed names the exporter gave them.
ROLES = {
    "objects/environments/forest/fc_cliff_walls/fc_cliff_walls_a": "dry",
    "objects/environments/forest/fc_cliff_walls/fc_cliff_walls_a_moss": "moss",
    "objects/environments/forest/fc_cliff_walls/fc_cliff_walls_a_wet": "wet",
    "objects/environments/forest/fc_cliff_boulder/fc_cliff_boulder": "boulder",
}
MASTERS = {"dry": "M_ForestCliff", "wet": "M_ForestCliff", "boulder": "M_ForestCliff", "moss": "M_ForestCliffMoss"}
# The root-mean-square tangent slope each relief shows on the face. A photograph's own slope is scaled down to it, never up.
TARGET_SCAN_RMS, TARGET_STRATA_RMS = 0.22, 0.30
# Relief and roughness variation fade to the face's mean between these distances in metres from the eye.
FADE_M = (80.0, 600.0)
# The roughness spread the face's own gloss (the diffuse alpha) may add around the donor-derived roughness.
GLOSS_ROUGHNESS_SD = 0.06
EYE_HEIGHT_CM = 1229.17  # Timber Wolf cockpit eye above its feet (ChassisModel.h CockpitEye)


# ---- pinned scan source ------------------------------------------------------------------------------------------------------------------

def pin():
    """Rewrite ForestCliffs/Sources.json from the Poly Haven API: the 2k PNG normal (DirectX) and roughness of the scan."""
    info, files = api("info/" + SCAN), api("files/" + SCAN)
    entry = dict(
        title=info["name"],
        artists=[f"{name} ({role.strip()})" for name, role in info["authors"].items()],
        source=f"https://polyhaven.com/a/{SCAN}",
        license="CC0-1.0",
        size_m=[round(info["dimensions"][0] / 1000.0, 3), round(info["dimensions"][1] / 1000.0, 3)],
        files={},
    )
    for label, name in (("normal", "nor_dx"), ("roughness", "Rough")):
        item = files[name]["2k"]["png"]
        entry["files"][label] = dict(name=item["url"].rsplit("/", 1)[-1], url=item["url"], size=item["size"], md5=item["md5"])
    SOURCES.parent.mkdir(parents=True, exist_ok=True)
    SOURCES.write_text(json.dumps({SCAN: entry}, indent=2, sort_keys=True) + "\n")
    print(f"Pinned {SCAN} to {SOURCES}")


def scan_files(cache, offline):
    entry = json.loads(SOURCES.read_text())[SCAN]
    folder = cache / "Scans" / SCAN
    paths = {}
    for label, item in entry["files"].items():
        path = folder / item["name"]
        if offline:
            if not (path.is_file() and path.stat().st_size == item["size"] and md5(path) == item["md5"]):
                raise FileNotFoundError(f"{SCAN} is not in the cache and --offline was given")
            paths[label] = path
        else:
            paths[label] = fetch(item, folder)
    return entry, paths


# ---- the client's records ------------------------------------------------------------------------------------------------------------------

def donor_material(lib, source, submaterial):
    """Shininess, specular level, texture files and blend parameters of the sub-material the survey exported."""
    root = ET.fromstring(lib.raw(source + ".mtl").decode("utf8", "replace"))
    subs = root.find("SubMaterials")
    mat = subs[submaterial] if subs is not None else root
    maps = {}
    for texture in mat.find("Textures"):
        maps.setdefault(texture.get("Map"), texture.get("File", ""))
    params = mat.find("PublicParams")
    spec = [float(v) for v in mat.get("Specular", "0.04,0.04,0.04").split(",")]
    return dict(
        name=mat.get("Name"),
        shininess=float(mat.get("Shininess", 10)),
        specular=sum(spec) / 3.0,
        maps=maps,
        blend_factor=float(params.get("BlendFactor", 1)) if params is not None else 1.0,
        blend_falloff=float(params.get("BlendFalloff", 1)) if params is not None else 1.0,
        blend_tiling=float(params.get("BlendLayer2Tiling", 1)) if params is not None else 1.0,
        along_z="BLENDLAYER_BLENDALONGZ" in mat.get("StringGenMask", ""),
        features=mat.get("StringGenMask", ""),
    )


def donor_image(lib, file):
    key = lib.texture(file)
    if not key:
        raise ValueError(f"Missing client texture {file}")
    with Image.open(BytesIO(lib.raw(key))) as image:
        return image.convert("RGBA")


def donor_hash(lib, file):
    """sha256 of the client's own file (the .dds the .tif reference resolves to), for the manifest's provenance."""
    return hashlib.sha256(lib.raw(lib.texture(file))).hexdigest()


def donor_roughness(shininess):
    """The client's Blinn-Phong shininess as a perceptual roughness (the Canyon ground's conversion), unbanded: a face has no
    triangle-patch seams to hide, so wet rock stays glossier than dry."""
    return round(min(0.97, max(0.45, (2.0 / (shininess + 2.0)) ** 0.25 + 0.3)), 4)


def donor_specular(level):
    """The client's specular colour as the engine's 0..1 specular input, with its dry rock (0.06) at the default 0.5."""
    return round(min(1.0, max(0.05, level / 0.12)), 4)


# ---- measuring the fit -------------------------------------------------------------------------------------------------------------------

def read_glb(path):
    with Path(path).open("rb") as stream:
        stream.read(12)
        length, _ = struct.unpack("<I4s", stream.read(8))
        document = json.loads(stream.read(length))
        length, _ = struct.unpack("<I4s", stream.read(8))
        return document, stream.read(length)


def accessor(document, binary, number):
    a = document["accessors"][number]
    view = document["bufferViews"][a["bufferView"]]
    width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
    code = {5126: "<f4", 5123: "<u2", 5125: "<u4"}[a["componentType"]]
    values = np.frombuffer(binary, code, a["count"] * width, view.get("byteOffset", 0) + a.get("byteOffset", 0))
    return values.reshape(-1, width) if width > 1 else values


def measure_meshes(folder, survey, keys):
    """Per exported cliff mesh: slot key, bounds, surface area and metres of surface per UV unit. Read-only."""
    found = {}
    for name in survey["scene"]["mesh_files"]:
        document, binary = read_glb(folder / "Geometry" / name)
        materials = [m.get("name") for m in document.get("materials", [])]
        for mesh in document["meshes"]:
            for primitive in mesh["primitives"]:
                slot = materials[primitive["material"]] if "material" in primitive else None
                if slot not in keys:
                    continue
                position = accessor(document, binary, primitive["attributes"]["POSITION"]).astype(np.float64)
                uv = accessor(document, binary, primitive["attributes"]["TEXCOORD_0"]).astype(np.float64)
                triangles = accessor(document, binary, primitive["indices"]).astype(np.int64).reshape(-1, 3)
                a, b, c = (position[triangles[:, i]] for i in range(3))
                area = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2.0
                ua, ub, uc = (uv[triangles[:, i]] for i in range(3))
                uv_area = np.abs((ub[:, 0] - ua[:, 0]) * (uc[:, 1] - ua[:, 1]) - (uc[:, 0] - ua[:, 0]) * (ub[:, 1] - ua[:, 1])) / 2.0
                drawn = uv_area > 1e-12
                found[mesh["name"]] = dict(
                    slot=slot,
                    bounds_m=[position.min(0).round(2).tolist(), position.max(0).round(2).tolist()],
                    area_m2=round(float(area.sum()), 1),
                    m_per_uv=round(float(np.sqrt(area[drawn].sum() / uv_area[drawn].sum())), 2),
                    triangles=int(len(triangles)),
                )
    return found


# ---- review cameras ------------------------------------------------------------------------------------------------------------------------

def ground_height(terrain, origin, x_cm, y_cm):
    """Terrain height in UE centimetres at a UE position: bilinear on the heightfield grid (adaptive seams and holes ignored)."""
    east, north = origin[0] + y_cm / 100.0, origin[1] + x_cm / 100.0
    e, n = east / terrain.unit, north / terrain.unit
    if not (0 <= e < terrain.dim and 0 <= n < terrain.dim):
        return None
    e0, n0 = int(e), int(n)
    fe, fn = e - e0, n - n0
    z = terrain.z
    value = (z[n0, e0] * (1 - fe) + z[n0, e0 + 1] * fe) * (1 - fn) + (z[n0 + 1, e0] * (1 - fe) + z[n0 + 1, e0 + 1] * fe) * fn
    return (float(value) - origin[2]) * 100.0


def quaternion_matrix(q):
    x, y, z, w = q
    return np.array(
        [
            [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
        ]
    )


def mesh_triangles(folder, survey, keys):
    """Local triangles (UE axes, centimetres) of each cliff mesh. The exporter writes glTF as (north, up, east), which the
    importer places on UE x, z and y, the same permutation that places the instances."""
    result = {}
    for name in survey["scene"]["mesh_files"]:
        document, binary = read_glb(folder / "Geometry" / name)
        materials = [m.get("name") for m in document.get("materials", [])]
        for mesh in document["meshes"]:
            for primitive in mesh["primitives"]:
                if "material" not in primitive or materials[primitive["material"]] not in keys:
                    continue
                position = accessor(document, binary, primitive["attributes"]["POSITION"]).astype(np.float64)
                triangles = accessor(document, binary, primitive["indices"]).astype(np.int64).reshape(-1, 3)
                result[mesh["name"]] = position[:, [0, 2, 1]][triangles] * 100.0
    return result


def instance_triangles(local, row):
    matrix = quaternion_matrix(row[3:7])
    return (local * np.array(row[7:10])) @ matrix.T + np.array(row[:3])


def first_hit(origin, target, triangles):
    """Distance in centimetres along origin to target at which the segment first meets any triangle (Moller-Trumbore), else None."""
    direction = target - origin
    length = float(np.linalg.norm(direction))
    direction = direction / length
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    e1, e2 = b - a, c - a
    p = np.cross(direction, e2)
    det = (e1 * p).sum(1)
    ok = np.abs(det) > 1e-9
    inv = np.where(ok, 1.0 / np.where(ok, det, 1.0), 0.0)
    t_vec = origin - a
    u = (t_vec * p).sum(1) * inv
    q = np.cross(t_vec, e1)
    v = (direction * q).sum(1) * inv
    t = (e2 * q).sum(1) * inv
    hit = ok & (u >= 0) & (v >= 0) & (u + v <= 1) & (t > 1.0) & (t < length)
    return float(t[hit].min()) if hit.any() else None


def plan_cameras(survey, terrain, local_triangles, meshes, slot_roles, per_role=2):
    """Review cameras per slot at the Timber Wolf's eye height, in the play space, on the outward side of an upright face of a
    placed cliff, looking at it from a distance that frames the whole piece. Clearance is checked against the terrain and against
    the instance's own triangles; other scenery (trees, neighbouring cliffs) is not modelled."""
    origin = survey["origin_m"]
    start = np.array(survey["sites"]["TrainingStart"]["cm"][:2])
    cameras = []
    for role in ("dry", "moss", "wet", "boulder"):
        candidates = []
        for prototype in survey["scene"]["prototypes"]:
            mesh = meshes.get(prototype["visual"])
            if not mesh or slot_roles[mesh["slot"]] != role:
                continue
            for number, row in enumerate(prototype["instances"]):
                candidates.append((float(np.hypot(*(np.array(row[:2]) - start))) / 100.0, prototype["visual"], number, row, mesh["slot"]))
        candidates.sort(key=lambda c: c[0])
        found = []
        for distance, mesh_name, number, row, slot in candidates:
            if distance < 120.0 or len(found) >= per_role:
                continue
            world = instance_triangles(local_triangles[mesh_name], row)
            normal = np.cross(world[:, 1] - world[:, 0], world[:, 2] - world[:, 0])
            area = np.linalg.norm(normal, axis=1) / 2.0
            normal = normal / np.maximum(2.0 * area[:, None], 1e-9)
            centroid = world.mean(1)
            low, high = world[..., 2].min(), world[..., 2].max()
            centre = world.reshape(-1, 3).mean(0)
            upright = (np.abs(normal[:, 2]) < 0.3) & (centroid[:, 2] > low + 0.35 * (high - low)) & (centroid[:, 2] < low + 0.65 * (high - low))
            if not upright.any():
                continue
            big = upright & (area >= np.percentile(area[upright], 75))
            plan = np.hypot(*(centroid[:, :2] - centre[:2]).T)
            pick = int(np.flatnonzero(big)[np.argmin(plan[big])])
            facing = normal[pick, :2]
            if facing @ (centroid[pick, :2] - centre[:2]) < 0:
                facing = -facing
            facing = facing / max(np.linalg.norm(facing), 1e-9)
            height = (high - low) / 100.0
            target = centroid[pick].copy()
            for stand in (max(60.0, 1.3 * height), max(90.0, 1.8 * height), max(130.0, 2.4 * height)):
                camera_xy = target[:2] + facing * stand * 100.0
                ground = ground_height(terrain, origin, camera_xy[0], camera_xy[1])
                if ground is None:
                    continue
                eye = np.array([camera_xy[0], camera_xy[1], ground + EYE_HEIGHT_CM])
                blocked = first_hit(eye, target - (target - eye) * 0.003, world)
                clear = blocked is None
                for step in range(1, 48):
                    t = step / 48.0
                    point = eye + (target - eye) * t
                    here = ground_height(terrain, origin, point[0], point[1])
                    if here is not None and here > point[2] - 50.0:
                        clear = False
                        break
                if not clear:
                    continue
                flat = float(np.hypot(*(target[:2] - eye[:2])))
                pitch = round(math.degrees(math.atan2(target[2] - eye[2], flat)), 1)
                yaw = round(math.degrees(math.atan2(target[1] - eye[1], target[0] - eye[0])), 1)
                found.append(
                    dict(
                        role=role,
                        slot=slot,
                        mesh=mesh_name,
                        instance=number,
                        distance_from_start_m=round(distance, 1),
                        stand_off_m=round(stand, 1),
                        piece_height_m=round(height, 1),
                        location_cm=[round(float(v), 1) for v in eye],
                        pitch=pitch,
                        yaw=yaw,
                        target_cm=[round(float(v), 1) for v in target],
                        lock_view="r.LockView {} {} {} {} {} 0".format(*(round(float(v), 1) for v in eye), pitch, yaw),
                    )
                )
                break
        cameras.extend(found or [dict(role=role, note="no unobstructed play-space instance found")])
    return cameras


# ---- the maps ----------------------------------------------------------------------------------------------------------------------------

def pack_normal(xy, blue):
    return np.dstack([xy[..., 0] * 127.5 + 127.5, xy[..., 1] * 127.5 + 127.5, blue * 255.0]).round().clip(0, 255).astype(np.uint8)


def rock_scan(cache, offline):
    """The scan's normal (limited, scaled to the target slope) and its roughness as a deviation from its own mean."""
    entry, paths = scan_files(cache, offline)
    with Image.open(paths["normal"]) as image:
        xy = unit(image.convert("RGB"))[..., :2] * 2.0 - 1.0
    agreement = curl_agreement(xy)
    if agreement < -0.10:
        raise ValueError(f"{SCAN} normal map reads green-up ({agreement:.2f}); expected DirectX")
    with Image.open(paths["roughness"]) as image:
        rough = unit(image)
    if rough.ndim == 3:
        rough = rough[..., :3].mean(-1)
    if rough.shape != xy.shape[:2]:
        rough = np.asarray(Image.fromarray(rough).resize(xy.shape[1::-1], Image.Resampling.BILINEAR))
    xy = limit_slope(xy)
    rms = float(np.sqrt((xy**2).sum(-1).mean()))
    deviation = np.clip(0.5 + (rough - float(rough.mean())), 0.0, 1.0)
    info = dict(
        scan=SCAN,
        metres=entry["size_m"],
        pixels=[int(xy.shape[1]), int(xy.shape[0])],
        curl_agreement=round(agreement, 3),
        rms_slope=round(rms, 4),
        strength=round(min(1.0, TARGET_SCAN_RMS / rms), 3),
        roughness_mean=round(float(rough.mean()), 4),
        roughness_sd=round(float(rough.std()), 4),
    )
    return pack_normal(xy, deviation), info, entry


def strata_map(lib, source):
    """The client's own bump map of the face as the engine reads it (green down), with the relief it shows."""
    image = donor_image(lib, source)
    xy = unit(image.convert("RGB"))[..., :2] * 2.0 - 1.0
    agreement = curl_agreement(xy)
    flipped = agreement < -0.10
    if flipped:
        xy = xy * np.array([1.0, -1.0], np.float32)
    xy = limit_slope(xy)
    rms = float(np.sqrt((xy**2).sum(-1).mean()))
    info = dict(
        pixels=[image.width, image.height],
        curl_agreement=round(agreement, 3),
        flipped_green=bool(flipped),
        rms_slope=round(rms, 4),
        strength=round(min(1.0, TARGET_STRATA_RMS / rms), 3),
    )
    return pack_normal(xy, np.full(xy.shape[:2], 0.5, np.float32)), info


def prepare(game, folder, cache=None, offline=False, evidence=False):
    """Write the cliff maps and ForestCliffs.json into a prepared Forest Colony world folder. Returns the manifest.

    Only the material extraction runs by default. evidence=True also measures the fit against the exported meshes and plans review
    cameras with ray tests, writing <cache>/Cliffs/Evidence.json (ignored Saved); it never changes the manifest or the folder."""
    game, folder, cache = Path(game), Path(folder), Path(cache) if cache else CACHE
    survey = json.loads((folder / "Survey.json").read_text())
    if survey.get("schema") != 1 or survey.get("world") != WORLD:
        raise ValueError(f"{folder} is not a prepared {WORLD}")
    keys = {}
    for key, material in survey["scene"]["materials"].items():
        role = ROLES.get(material["source_material"])
        if role:
            if role in keys.values():
                raise ValueError(f"More than one exported slot for the {role} cliff material")
            keys[key] = role
    if sorted(keys.values()) != sorted(ROLES.values()):
        raise ValueError(f"Expected the dry, moss, wet and boulder cliff slots in Survey.json, found {sorted(keys.values())}")
    record = approved_record(game, SLUG)
    textures = folder / "Textures"
    textures.mkdir(exist_ok=True)
    from scene import Library  # lazily: it pulls in the Canyon converters

    manifest = dict(schema=1, recipe=RECIPE, world=WORLD, level_sha256=record["level_sha256"], textures={}, slots={})
    with ExitStack() as stack:
        level = stack.enter_context(ZipFile(game / "Levels" / SLUG / "level.pak"))
        lib = Library(game, level, folder, stack)
        materials = {key: survey["scene"]["materials"][key] for key in keys}
        donors = {key: donor_material(lib, m["source_material"], m["submaterial"]) for key, m in materials.items()}
        walls = donors[next(k for k, r in keys.items() if r == "dry")]
        rock_pixels, rock_info, source = rock_scan(cache, offline)
        strata_pixels, strata_info = strata_map(lib, walls["maps"]["Bumpmap"])
        moss_file = walls["maps"]["Custom"]
        moss = donor_image(lib, moss_file)
        strata_sha, moss_sha = donor_hash(lib, walls["maps"]["Bumpmap"]), donor_hash(lib, moss_file)
        moss_pixels = np.asarray(moss)
        terrain = None
        if evidence and "terrain/terrain.dat" in index(level):
            from terrain import Terrain

            terrain = Terrain(level.read(index(level)["terrain/terrain.dat"]))
    outputs = {
        "T_FC_CliffRock_NR": (rock_pixels, dict(source="scan:" + SCAN, **rock_info)),
        "T_FC_CliffStrata_NR": (
            strata_pixels,
            dict(source="donor", donor_file=walls["maps"]["Bumpmap"], donor_sha256=strata_sha, **strata_info),
        ),
        "T_FC_CliffMoss_C": (
            moss_pixels,
            dict(
                source="donor",
                donor_file=moss_file,
                donor_sha256=moss_sha,
                pixels=[moss.width, moss.height],
                gloss_mean=round(float(moss_pixels[..., 3].mean()) / 255.0, 4),
            ),
        ),
    }
    for name, (pixels, info) in outputs.items():
        changed = write_if_changed(textures / (name + ".png"), pixels)
        manifest["textures"][name] = dict(file=name + ".png", sha256=sha256(textures / (name + ".png")), **info)
        print(f"{name}: {info['source']} {pixels.shape[1]}x{pixels.shape[0]} {'written' if changed else 'unchanged'}", flush=True)
    for stale in textures.glob("T_FC_Cliff*.png"):
        if stale.stem not in outputs:
            stale.unlink()

    for key, role in keys.items():
        material, donor = survey["scene"]["materials"][key], donors[key]
        image = textures / (material["image"] + ".png")
        with Image.open(image) as picture:
            if picture.mode != "RGBA":
                raise ValueError(f"{image.name} has no alpha: the face's gloss lives there")
            gloss = np.asarray(picture)[..., 3] / 255.0
            pixels = picture.width
        gloss_sd = max(float(gloss.std()), 1e-3)
        center = donor_roughness(donor["shininess"])
        slot = dict(
            role=role,
            master=MASTERS[role],
            source_material=material["source_material"],
            image=material["image"],
            tint=material["tint"],
            tile=material["tile"],
            donor=dict(
                material=donor["name"],
                shininess=donor["shininess"],
                specular=round(donor["specular"], 5),
                blend_factor=donor["blend_factor"],
                blend_falloff=donor["blend_falloff"],
                blend_layer2_tiling=donor["blend_tiling"],
                blend_along_z=donor["along_z"],
            ),
            textures=dict(rock="T_FC_CliffRock_NR", strata="T_FC_CliffStrata_NR", **({"moss": "T_FC_CliffMoss_C"} if role == "moss" else {})),
            # RockScale = tiles per metre u, v, scan relief strength, strata relief strength
            rock_scale=[round(1.0 / rock_info["metres"][0], 5), round(1.0 / rock_info["metres"][1], 5), rock_info["strength"], strata_info["strength"]],
            fade_m=list(FADE_M),
            # Surface = roughness centre, roughness per unit of gloss below the face's mean, the face's mean gloss, scan roughness gain
            surface=[center, round(GLOSS_ROUGHNESS_SD / gloss_sd, 3), round(float(gloss.mean()), 4), 1.0],
            specular=donor_specular(donor["specular"]),
            gloss=dict(mean=round(float(gloss.mean()), 4), sd=round(gloss_sd, 4)),
        )
        if role == "moss":
            # MossK = the donor's falloff exponent and blend factor, how much moss at most, the layer's tiles per UV unit
            slot["moss"] = [donor["blend_falloff"], donor["blend_factor"], 1.0, donor["blend_tiling"]]
            slot["moss_blend"] = dict(factor=donor["blend_factor"], falloff=donor["blend_falloff"], formula="saturate(pow(saturate(normal.z), falloff) * factor)")
        manifest["slots"][key] = slot
    manifest["scan"] = dict(
        id=SCAN, title=source["title"], artists=source["artists"], license=source["license"], url=source["source"], size_m=source["size_m"]
    )
    manifest["credits"] = [f"{source['title']} by {', '.join(source['artists'])}, {source['license']}, {source['source']}"]
    manifest["method"] = [
        "Colour: each slot keeps its exported diffuse and tint; the painted moss and the wet darkening are in those maps.",
        "Relief: the client's own bump map (through the mesh UVs, lined up with the diffuse's cracks) plus a CC0 cliff scan projected along the world axes at its photographed size, so scale does not depend on instance scale or the mesh UVs.",
        "Roughness: centred on the client's shininess for the slot, varied by the face's own gloss (the diffuse alpha) and by the scan's roughness; relief and variation fade to the mean with distance.",
        "Moss: the moss slot blends the client's moss layer on up-facing surfaces, as its BLENDLAYER_BLENDALONGZ shader flag does; the dry, wet and boulder slots blend their moss by vertex colour in the client, which the export does not carry, so they keep their painted diffuse.",
        "Geometry and collision are untouched.",
    ]
    (folder / "ForestCliffs.json").write_text(json.dumps(manifest, indent=2) + "\n")
    if evidence:
        write_evidence(folder, survey, keys, manifest, rock_info, strata_info, terrain, cache)
    return manifest


def write_evidence(folder, survey, keys, manifest, rock_info, strata_info, terrain, cache):
    """Optional proof material: texel density against the exported meshes and review cameras. Ignored by the importer."""
    meshes = measure_meshes(folder, survey, keys)
    slots = {}
    for key, slot in manifest["slots"].items():
        mine = [m for m in meshes.values() if m["slot"] == key]
        m_per_uv = float(np.mean([m["m_per_uv"] for m in mine]))
        with Image.open(folder / "Textures" / (slot["image"] + ".png")) as picture:
            pixels = picture.width
        slots[key] = dict(
            role=slot["role"],
            meshes=sorted(n for n, m in meshes.items() if m["slot"] == key),
            mean_surface_m2=round(float(np.mean([m["area_m2"] for m in mine])), 0),
            diffuse_m_per_uv=round(m_per_uv, 1),
            diffuse_cm_per_pixel=round(m_per_uv / pixels * 100.0, 2),
            strata_cm_per_pixel=round(m_per_uv / strata_info["pixels"][0] * 100.0, 2),
            scan_cm_per_pixel=round(rock_info["metres"][0] / rock_info["pixels"][0] * 100.0, 3),
        )
    document = dict(recipe=RECIPE, slots=slots, meshes=meshes)
    if terrain is not None:
        document["cameras"] = plan_cameras(survey, terrain, mesh_triangles(folder, survey, keys), meshes, keys)
    target = cache / "Cliffs" / "Evidence.json"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(document, indent=2) + "\n")
    print("evidence:", target, flush=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", nargs="?", type=Path, help="2017 client Game directory")
    ap.add_argument("folder", nargs="?", type=Path, help="prepared ForestColony2017 world folder")
    ap.add_argument("--cache", type=Path, default=CACHE)
    ap.add_argument("--offline", action="store_true", help="use only cached scans")
    ap.add_argument("--pin", action="store_true", help="refresh ForestCliffs/Sources.json from the Poly Haven API")
    ap.add_argument("--cameras", action="store_true", help="also measure the mesh fit and plan review cameras (ray tests) into <cache>/Cliffs/Evidence.json")
    args = ap.parse_args()
    if args.pin:
        pin()
    else:
        if not (args.game and args.folder):
            ap.error("give the client Game directory and the prepared world folder")
        result = prepare(args.game, args.folder, args.cache, args.offline, args.cameras)
        print(f"Wrote {len(result['textures'])} maps and ForestCliffs.json for {len(result['slots'])} slots to {args.folder}")
