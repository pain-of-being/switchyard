"""Prepare the Forest Colony ground surface finish: real-world scan relief and roughness for the shore, banks and cliff.

prepare.py writes the original terrain: seven authored layers per 2 m cell, the macro colour cover and each layer's detail
grain. This adds, beside them in the prepared world folder, one packed relief map per surface set plus a manifest that
Scripts/ForestColonyGround.py turns into materials:

    Textures/T_FG_<Set>_NR.png   R,G = tangent normal x,y (DirectX, green down), B = final roughness
    ForestGround.json            which layer samples which map, at how many metres per tile, how strongly

    python forest_ground.py "<client>/Game" Saved/NativeMaps2017/ForestColony2017 [--cache DIR] [--offline] [--require-scans]
    python forest_ground.py --pin            # refresh ForestGround/Sources.json from the Poly Haven API

Sand, wet soil, cliff and beach rock use CC0 Poly Haven scans at their photographed size (the pinned URLs, sizes and
checksums are in ForestGround/Sources.json and are cached under Saved/ForestColonyArt/Scans). The two grass layers, and any
scan that cannot be fetched (unless --require-scans), keep the client's own bump and specular maps. Colour is never touched: the
cover, the diffuse grain and the layer assignments stay exactly as prepare.py wrote them.
"""
import argparse
from contextlib import ExitStack
import hashlib
from io import BytesIO
import json
import math
from pathlib import Path
import shutil
import sys
from tempfile import NamedTemporaryFile
import time
import xml.etree.ElementTree as ET
from urllib.request import Request, urlopen
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import numpy as np
from PIL import Image

from archive import approved_record, index

ROOT = HERE.parents[1]
SOURCES = HERE / "ForestGround" / "Sources.json"
CACHE = ROOT / "Saved" / "ForestColonyArt"
SLUG, WORLD = "forestcolony", "ForestColony2017"
# Bump when the maths below changes, so a stale manifest is recognisable.
RECIPE = 1
API = "https://api.polyhaven.com/"
AGENT = {"User-Agent": "SwitchyardRange/0.4 asset study"}

# The seven authored terrain layers by slot, exactly as the original level's SurfaceTypes list them.
AUTHORED = {
    "Ground00": "materials/terrain/forestcolony_beachsand_c",
    "Ground01": "materials/terrain/fc_grass_b",
    "Ground02": "materials/terrain/forestcolony_soilwet_a",
    "Ground03": "materials/terrain/fc_grass_a",
    "Ground04": "materials/terrain/fc_cliff_walls_a",
    "Ground05": "materials/terrain/fc_beachrock_a",
    "Ground06": "materials/terrain/fc_biolum_sand_a",
}

# Surface sets. The bioluminescent sand (layer 6) is the client's beach sand under another gameplay surface type, so it shares
# the beach sand relief and keeps its own material instance. target_rms is the root-mean-square tangent slope the layer shows
# in the material (a photograph's own slope is scaled down to it, never up): each layer stops at a triangle edge, so ground
# layers stay close to one another and only the rock and cliff are allowed to read stronger. spread is the roughness variation
# (standard deviation) the scan may add around the layer's own authored roughness.
SETS = {
    "BeachSand": dict(layers=("Ground00", "Ground06"), scan="aerial_beach_02", target_rms=0.14, spread=0.035),
    "WetSoil": dict(layers=("Ground02",), scan="coast_land_rocks_01", target_rms=0.20, spread=0.06),
    "CliffWall": dict(layers=("Ground04",), scan="marble_cliff_03", target_rms=0.33, spread=0.04),
    "BeachRock": dict(layers=("Ground05",), scan="aerial_rocks_02", target_rms=0.30, spread=0.05),
    "GrassB": dict(layers=("Ground01",), scan=None),
    "GrassA": dict(layers=("Ground03",), scan=None),
}
# Relief fades out between these distances in metres: scans reach far enough to read on the shore and the cliff walls, the
# client's coarser maps fade as the Canyon ground's do.
FADE_SCAN, FADE_DONOR = (60.0, 500.0), (40.0, 220.0)
# A tangent normal never leans further than this, whatever a photograph's sharpest crack says.
MAX_SLOPE = 0.94


def sha256(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def md5(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "md5").hexdigest()


# ---- pinned scan sources ---------------------------------------------------------------------------------------------------------------

def api(path):
    with urlopen(Request(API + path, headers=AGENT), timeout=60) as response:
        return json.loads(response.read())


def pin():
    """Rewrite ForestGround/Sources.json from the Poly Haven API: 2k PNG normal (DirectX) and roughness for each scan used."""
    sources = {}
    for key in sorted({s["scan"] for s in SETS.values() if s["scan"]}):
        info, files = api("info/" + key), api("files/" + key)
        entry = dict(
            title=info["name"],
            artists=[f"{name} ({role.strip()})" for name, role in info["authors"].items()],
            source=f"https://polyhaven.com/a/{key}",
            license="CC0-1.0",
            size_m=[round(info["dimensions"][0] / 1000.0, 3), round(info["dimensions"][1] / 1000.0, 3)],
            files={},
        )
        for label, name in (("normal", "nor_dx"), ("roughness", "Rough")):
            item = files[name]["2k"]["png"]
            entry["files"][label] = dict(
                name=item["url"].rsplit("/", 1)[-1], url=item["url"], size=item["size"], md5=item["md5"]
            )
        sources[key] = entry
    SOURCES.parent.mkdir(parents=True, exist_ok=True)
    SOURCES.write_text(json.dumps(sources, indent=2, sort_keys=True) + "\n")
    print(f"Pinned {len(sources)} scans to {SOURCES}")


def fetch(entry, folder):
    """Download one pinned file unless the cache already holds exactly that file."""
    path = folder / entry["name"]
    if path.is_file() and path.stat().st_size == entry["size"] and md5(path) == entry["md5"]:
        return path
    folder.mkdir(parents=True, exist_ok=True)
    for attempt in range(3):
        with NamedTemporaryFile(dir=folder, delete=False) as scratch:
            temp = Path(scratch.name)
        try:
            with urlopen(Request(entry["url"], headers=AGENT), timeout=120) as source, temp.open("wb") as target:
                shutil.copyfileobj(source, target)
            if temp.stat().st_size != entry["size"] or md5(temp) != entry["md5"]:
                raise ValueError(f"Source checksum differs for {entry['name']}")
            temp.replace(path)
            print("fetched", path.name, flush=True)
            return path
        except (OSError, ValueError):
            if attempt == 2:
                raise
            time.sleep(attempt + 1)
        finally:
            temp.unlink(missing_ok=True)


def scan_files(key, cache, offline):
    """The cached normal and roughness maps of a pinned scan, fetched when missing."""
    entry = json.loads(SOURCES.read_text())[key]
    folder = cache / "Scans" / key
    paths = {}
    for label, item in entry["files"].items():
        if offline:
            path = folder / item["name"]
            if not (path.is_file() and path.stat().st_size == item["size"] and md5(path) == item["md5"]):
                raise FileNotFoundError(f"{key} is not in the cache and --offline was given")
            paths[label] = path
        else:
            paths[label] = fetch(item, folder)
    return entry, paths


# ---- image maths -----------------------------------------------------------------------------------------------------------------------

def unit(image):
    """Float image in 0..1 from an 8 or 16 bit file."""
    values = np.asarray(image)
    deep = values.dtype != np.uint8 and values.max() > 255
    return values.astype(np.float32) / (65535.0 if deep else 255.0)


def curl_agreement(xy):
    """Positive for a green-down (DirectX) map. For a height field h over columns u and rows v that stores R = -dh/du and
    G = -dh/dv, dR/dv and dG/du agree; a green-up map stores G = +dh/dv and they disagree."""
    dr_dv = np.diff(xy[..., 0], axis=0)[:, :-1]
    dg_du = np.diff(xy[..., 1], axis=1)[:-1, :]
    return float(np.corrcoef(dr_dv.ravel(), dg_du.ravel())[0, 1])


def limit_slope(xy):
    length = np.hypot(xy[..., 0], xy[..., 1])
    return xy * np.where(length > MAX_SLOPE, MAX_SLOPE / np.maximum(length, 1e-6), 1.0)[..., None]


def donor_roughness(shininess):
    """The client's Blinn-Phong shininess as a roughness, kept in a dry-ground band as the Canyon ground does: a layer that
    stops at a triangle edge shows its patch outline if its sheen differs too much from the next layer's."""
    value = min(0.97, max(0.45, (2.0 / (shininess + 2.0)) ** 0.25 + 0.3))
    return 0.70 + (value - 0.45) / 0.52 * 0.25


def pack(xy, rough):
    return np.dstack([xy[..., 0] * 127.5 + 127.5, xy[..., 1] * 127.5 + 127.5, rough * 255.0]).round().clip(0, 255).astype(np.uint8)


def roughness_from(r, center, spread):
    """The scan's roughness variation around the layer's own authored roughness, never amplified past 1.5x."""
    gain = min(1.5, spread / max(float(r.std()), 1e-3))
    lo, hi = max(0.45, center - 0.20), min(0.98, center + 0.10)
    return np.clip(center + (r - float(r.mean())) * gain, lo, hi)


def lit_preview(xy, rough):
    """A CPU swatch for inspection: the normal lit by the level's low sun from a fixed side, beside the final roughness."""
    size = min(512, xy.shape[0], xy.shape[1])
    y0, x0 = (xy.shape[0] - size) // 2, (xy.shape[1] - size) // 2
    n = limit_slope(xy[y0 : y0 + size, x0 : x0 + size])
    z = np.sqrt(np.clip(1.0 - (n**2).sum(-1), 0.0, 1.0))
    azimuth, elevation = math.radians(120.0), math.radians(32.0)
    light = np.array([math.cos(elevation) * math.cos(azimuth), math.cos(elevation) * math.sin(azimuth), math.sin(elevation)])
    shade = np.clip((np.dstack([n[..., 0], -n[..., 1], z]) * light).sum(-1) / math.sin(elevation) * 0.55, 0, 1)
    swatch = Image.new("L", (2 * size, size))
    swatch.paste(Image.fromarray((shade * 255).astype(np.uint8)), (0, 0))
    swatch.paste(Image.fromarray((rough[y0 : y0 + size, x0 : x0 + size] * 255).astype(np.uint8)), (size, 0))
    return swatch


# ---- the client's own surface records --------------------------------------------------------------------------------------------------

def donor_surface(lib, material):
    """Shininess, bump and specular maps (with their own tile counts per metre) of a terrain layer material, picked as the
    importer picks its diffuse: the 'z' projection of a split material, else the material itself."""
    root = ET.fromstring(lib.raw(material + ".mtl").decode("utf8", "replace"))
    subs = root.find("SubMaterials")
    mat = next((m for m in subs if m.get("Name", "").lower() == "z"), subs[0]) if subs is not None else root
    maps = {}
    for texture in mat.find("Textures"):
        mod = texture.find("TexMod")
        tile = (float(mod.get("TileU", 1)), float(mod.get("TileV", 1))) if mod is not None else (1.0, 1.0)
        maps[texture.get("Map")] = (texture.get("File", ""), tile)
    return dict(shininess=float(mat.get("Shininess", 10)), maps=maps)


def donor_relief(lib, surface):
    """The client's tangent normal x,y as the engine reads it (green down), its source path and its tiles per metre."""
    file, tile = surface["maps"]["Bumpmap"]
    key = lib.texture(file)
    if not key:
        raise ValueError(f"Missing client bump map {file}")
    with Image.open(BytesIO(lib.raw(key))) as image:
        rgb = unit(image.convert("RGB"))
    xy = rgb[..., :2] * 2.0 - 1.0
    agreement = curl_agreement(xy)
    flipped = agreement < -0.10
    if flipped:
        xy = xy * np.array([1.0, -1.0], np.float32)
    return limit_slope(xy), file, tile, round(agreement, 3), flipped


def donor_gloss(lib, surface):
    """The client's specular map as a variation field, unless it is just the diffuse map reused."""
    file, _ = surface["maps"].get("Specular", ("", None))
    if not file or file == surface["maps"]["Diffuse"][0]:
        return None
    key = lib.texture(file)
    if not key:
        return None
    with Image.open(BytesIO(lib.raw(key))) as image:
        return unit(image.convert("RGB")).mean(-1)


# ---- surface sets ----------------------------------------------------------------------------------------------------------------------

def scan_set(name, spec, center, cache, offline):
    entry, paths = scan_files(spec["scan"], cache, offline)
    with Image.open(paths["normal"]) as image:
        rgb = unit(image.convert("RGB"))
    xy = rgb[..., :2] * 2.0 - 1.0
    agreement = curl_agreement(xy)
    if agreement < -0.10:
        raise ValueError(f"{spec['scan']} normal map reads green-up ({agreement:.2f}); expected DirectX")
    with Image.open(paths["roughness"]) as image:
        rough = unit(image)
    if rough.ndim == 3:
        rough = rough[..., :3].mean(-1)
    if rough.shape != xy.shape[:2]:
        rough = np.asarray(Image.fromarray(rough).resize(xy.shape[1::-1], Image.Resampling.BILINEAR))
    final = roughness_from(rough, center, spec["spread"])
    xy = limit_slope(xy)
    metres = entry["size_m"]
    info = dict(
        source="scan:" + spec["scan"],
        scan=spec["scan"],
        metres=metres,
        curl_agreement=round(agreement, 3),
        scan_roughness_mean=round(float(rough.mean()), 4),
    )
    return xy, final, metres, info


def donor_set(name, spec, lib, surface, center, reason=None):
    xy, file, tile, agreement, flipped = donor_relief(lib, surface)
    gloss = donor_gloss(lib, surface)
    if gloss is None:
        final = np.full(xy.shape[:2], center, np.float32)
    else:
        if gloss.shape != xy.shape[:2]:
            gloss = np.asarray(Image.fromarray(gloss).resize(xy.shape[1::-1], Image.Resampling.BILINEAR))
        # Brighter specular reads smoother, a little, around the layer's own roughness, as the Canyon ground does.
        final = np.clip(center - 0.12 * (gloss - float(gloss.mean())), max(0.45, center - 0.2), min(0.98, center + 0.1))
    metres = [round(1.0 / tile[0], 3), round(1.0 / tile[1], 3)]
    info = dict(source="donor", donor_file=file, metres=metres, curl_agreement=agreement, flipped_green=flipped)
    if reason:
        info["fallback_reason"] = reason
    # Maps tiled coarser than one repeat per 20 m make metre-wide lumps; they get less (as the Canyon ground does).
    info["strength"] = round(0.35 * min(1.0, max(0.4, tile[0] / 0.05)), 3)
    return xy, final, metres, info


def write_if_changed(path, array):
    """Write a PNG only when its content changes, so a repeat leaves file times (and the importer's work) alone."""
    with NamedTemporaryFile(dir=path.parent, suffix=".png", delete=False) as scratch:
        temp = Path(scratch.name)
    try:
        Image.fromarray(array).save(temp, compress_level=2)
        if path.is_file() and sha256(path) == sha256(temp):
            return False
        temp.replace(path)
        return True
    finally:
        temp.unlink(missing_ok=True)


def prepare(game, folder, cache=None, offline=False, require_scans=False):
    """Write the ground finish maps and manifest into a prepared Forest Colony world folder. Returns the manifest."""
    game, folder, cache = Path(game), Path(folder), Path(cache) if cache else CACHE
    survey = json.loads((folder / "Survey.json").read_text())
    if survey.get("schema") != 1 or survey.get("world") != WORLD:
        raise ValueError(f"{folder} is not a prepared {WORLD}")
    layers = survey["ground"]["layers"]
    if {k: v["material"] for k, v in layers.items()} != AUTHORED:
        raise ValueError("The prepared ground layers differ from the seven authored Forest Colony surfaces")
    record = approved_record(game, SLUG)
    textures = folder / "Textures"
    textures.mkdir(exist_ok=True)
    manifest = dict(
        schema=1, recipe=RECIPE, world=WORLD, level_sha256=record["level_sha256"], textures={}, layers={}, credits=[], notes=[]
    )
    previews = cache / "Previews"
    previews.mkdir(parents=True, exist_ok=True)
    produced = set()
    # Imported lazily: scene pulls in the Canyon converters, which only a preparation needs.
    from scene import Library

    with ExitStack() as stack:
        level = stack.enter_context(ZipFile(game / "Levels" / SLUG / "level.pak"))
        lib = Library(game, level, folder, stack)
        for name, spec in SETS.items():
            surfaces = [donor_surface(lib, AUTHORED[layer]) for layer in spec["layers"]]
            first = surfaces[0]
            if any(s["shininess"] != first["shininess"] or s["maps"].get("Bumpmap") != first["maps"].get("Bumpmap") for s in surfaces[1:]):
                raise ValueError(f"The layers of {name} no longer share one authored surface")
            center = donor_roughness(surfaces[0]["shininess"])
            reason = None
            if spec["scan"]:
                try:
                    xy, rough, metres, info = scan_set(name, spec, center, cache, offline)
                    rms = float(np.sqrt((xy**2).sum(-1).mean()))
                    info["strength"] = round(min(1.0, spec["target_rms"] / rms), 3)
                except (OSError, ValueError) as error:
                    if require_scans:
                        raise
                    reason = f"{spec['scan']}: {error}"
                    print("WARNING scan unavailable, using the client's maps for", name, "-", reason, flush=True)
            if not spec["scan"] or reason:
                xy, rough, metres, info = donor_set(name, spec, lib, surfaces[0], center, reason)
            file = f"T_FG_{name}_NR"
            changed = write_if_changed(textures / (file + ".png"), pack(xy, rough))
            lit_preview(xy, rough).save(previews / (file + ".png"))
            produced.add(file + ".png")
            manifest["textures"][file] = dict(
                file=file + ".png",
                size=[int(xy.shape[1]), int(xy.shape[0])],
                sha256=sha256(textures / (file + ".png")),
                rms_slope=round(float(np.sqrt((xy**2).sum(-1).mean())), 4),
                roughness=[round(float(rough.min()), 3), round(float(rough.mean()), 3), round(float(rough.max()), 3)],
                **{k: v for k, v in info.items() if k != "strength"},
            )
            for layer in spec["layers"]:
                manifest["layers"][layer] = dict(
                    material=AUTHORED[layer],
                    set=name,
                    texture=file,
                    source=info["source"],
                    metres=metres,
                    strength=info["strength"],
                    rough_mean=round(float(rough.mean()), 4),
                    fade_m=list(FADE_SCAN if info["source"].startswith("scan") else FADE_DONOR),
                )
            print(f"{name}: {info['source']} {xy.shape[1]}x{xy.shape[0]} {'written' if changed else 'unchanged'}", flush=True)
    for stale in textures.glob("T_FG_*.png"):
        if stale.name not in produced:
            stale.unlink()
    pinned = json.loads(SOURCES.read_text())
    for name, texture in manifest["textures"].items():
        if texture.get("scan"):
            source = pinned[texture["scan"]]
            manifest["credits"].append(
                f"{source['title']} by {', '.join(source['artists'])}, {source['license']}, {source['source']}"
            )
    manifest["credits"] = sorted(set(manifest["credits"]))
    manifest["notes"] = [
        "Colour, cover and layer assignments are untouched; this only adds relief and roughness.",
        "Roughness is centred on each layer's own authored roughness (from the client's shininess); a scan only adds variation.",
        "Relief is in tangent space, DirectX green down; the material projects it along the world axes in metres.",
    ]
    (folder / "ForestGround.json").write_text(json.dumps(manifest, indent=2) + "\n")
    return manifest


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", nargs="?", type=Path, help="2017 client Game directory")
    ap.add_argument("folder", nargs="?", type=Path, help="prepared ForestColony2017 world folder")
    ap.add_argument("--cache", type=Path, default=CACHE)
    ap.add_argument("--offline", action="store_true", help="use only cached scans")
    ap.add_argument("--require-scans", action="store_true", help="fail instead of falling back to the client's maps")
    ap.add_argument("--pin", action="store_true", help="refresh ForestGround/Sources.json from the Poly Haven API")
    args = ap.parse_args()
    if args.pin:
        pin()
    else:
        if not (args.game and args.folder):
            ap.error("give the client Game directory and the prepared world folder")
        result = prepare(args.game, args.folder, args.cache, args.offline, args.require_scans)
        print(f"Wrote {len(result['textures'])} maps and ForestGround.json for {len(result['layers'])} layers to {args.folder}")
