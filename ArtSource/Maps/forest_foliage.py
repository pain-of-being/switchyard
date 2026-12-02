"""Prepare local surface textures for Forest Colony's existing conifer, cedar and sequoia material slots."""

import argparse
from contextlib import ExitStack
from io import BytesIO
import json
from pathlib import Path
import xml.etree.ElementTree as ET
from zipfile import ZipFile

import numpy as np
from PIL import Image, ImageFilter

from forest_ground import fetch, sha256, unit, write_if_changed
from scene import Library, asset_name

HERE = Path(__file__).resolve().parent
WORLD = "ForestColony2017"
PIN = HERE / "ForestFoliage" / "Sources.json"
CACHE = HERE.parents[1] / "Saved" / "ForestColonyScenery" / "Foliage" / "Scans"
# Only these woody families and needle atlases are upgraded. Vines, broadleaf bushes, deadfall
# cover and the baked fine pine silhouette keep the source geometry and the source material policy.
FAMILIES = {"fc_coniferous_b", "fc_cedrus", "fc_redwood_a", "fc_sequoia_a", "ts_megatree"}
ANCHOR_CM = {
    "fc_coniferous_b": (35, 205),
    "fc_cedrus": (160, 600),
    "fc_redwood_a": (380, 1850),
    "fc_sequoia_a": (670, 2700),
    "ts_megatree": (0, 1),
}
NEEDLES = {
    "fc_coniferous_b_leaf_adf",
    "fc_coniferous_b_leaf_dead_adf",
    "forest_colony_coniferous_a_branch_adf",
}
# Measured, area-weighted metres per UV tile are 1.31x1.24, 23.63x25.99, 14.60x14.18 and
# 24.00x22.30 respectively. Integer repeats preserve tiling across the seam of the original trunk.
BARK = {
    "fc_coniferous_b_bark_sdf": (1, 1, 0.40),
    "fc_sequoia_a_trunk_a_sdf": (12, 13, 0.44),
    "fc_sequoia_a_trunk_b_sdf": (7, 7, 0.29),
    "ts_megatree_moss_a_sdf": (12, 11, 0.18),
}


def channel(image):
    return np.uint8(np.clip(image * 255 + 0.5, 0, 255))


def scan_inputs(cache):
    source = json.loads(PIN.read_text())["pine_bark"]
    files = {name: fetch(item, cache) for name, item in source["files"].items()}
    checksums = {k: sha256(v) for k, v in files.items()}
    if any(checksums[k] != v["sha256"] for k, v in source["files"].items()):
        raise ValueError("Pine Bark source differs from the pinned photographic scan")
    with (
        Image.open(files["normal_dx"]) as n,
        Image.open(files["roughness"]) as r,
        Image.open(files["diffuse"]) as c,
    ):
        normal = np.asarray(n.convert("RGB"))[..., :2]
        rough = unit(r)
        if rough.ndim == 3:
            rough = rough[..., 0]
        colour = c.convert("L")
        # Only luminance variation within the photographic plates. The donor keeps its tree colour and broad bands.
        high = (
            np.asarray(colour, dtype=np.float32)
            - np.asarray(colour.filter(ImageFilter.GaussianBlur(14)), dtype=np.float32)
        ) / 255
        contrast = np.clip(high, -0.22, 0.22) / 0.44 + 0.5
        packed = np.dstack((normal, channel(rough), channel(contrast)))
    return packed, checksums


def native_texture(lib, normal, gloss, specular):
    with Image.open(BytesIO(lib.raw(normal))) as source:
        xy = np.asarray(source.convert("RGB"))[..., :2]
        size = source.size
    # Native Cry texture coordinates and these BC5 normal streams are DirectX. Keep the stored G,
    # just as the landscape and the close foliage atlas do; the UE sampler reads this packed image as linear.
    neutral = np.full(xy.shape[:2], 128, dtype=np.uint8)

    def read_map(file, band):
        if not file:
            return neutral
        with Image.open(BytesIO(lib.raw(file))) as raw:
            rgba = raw.convert("RGBA")
            plane = rgba.getchannel("A") if band == "alpha" else rgba.convert("RGB").convert("L")
            if plane.size != size:
                plane = plane.resize(size, Image.Resampling.BILINEAR)
            return np.asarray(plane)

    # Work around constant-alpha SPC atlases: their RGB is still a valid specularity mask.
    level = read_map(specular, "reflectance")
    smooth = read_map(gloss, "alpha")
    if specular and (not gloss or np.ptp(smooth) < 3):
        smooth = level
    return np.dstack((xy, smooth, level))


def prepare(game, folder, cache=CACHE):
    folder, game = Path(folder), Path(game)
    survey = json.loads((folder / "Survey.json").read_text())
    if survey["world"] != WORLD:
        raise ValueError("Forest foliage requires the original Forest Colony survey")
    output = folder / "Textures"
    output.mkdir(exist_ok=True)
    photo, checksums = scan_inputs(Path(cache))
    photo_name = "T_FF_PineBark_Scan"
    write_if_changed(output / (photo_name + ".png"), photo)
    packed, slots = {}, {}
    with ExitStack() as stack:
        level = stack.enter_context(ZipFile(game / "Levels" / "forestcolony" / "level.pak"))
        lib = Library(game, level, folder, stack)
        for key, source in survey["scene"]["materials"].items():
            material = source["source_material"]
            texture = Path(source["source_diffuse"] or "").stem
            if Path(material).parent.name not in FAMILIES or texture not in NEEDLES | BARK.keys():
                continue
            root = ET.fromstring(lib.raw(material + ".mtl"))
            sub = root.find("SubMaterials")[source["submaterial"]]
            entry = lib.material(material)[source["submaterial"]]
            maps = entry["maps"]
            normal = lib.texture(maps.get("Bumpmap", ""))
            specular = lib.texture(maps.get("Specular", ""))
            if not normal:
                raise ValueError(f"Missing native normal for {material}, slot {source['submaterial']}")
            is_leaf = texture in NEEDLES
            # An ADF alpha cuts the original needles. Never use that alpha as a gloss texture.
            gloss = specular or (source["source_diffuse"] if texture.endswith("_sdf") else None)
            signature = "|".join((normal, gloss or "", specular or ""))
            label = asset_name("T_FF", signature)
            if label not in packed:
                values = native_texture(lib, normal, gloss, specular)
                write_if_changed(output / (label + ".png"), values)
                packed[label] = dict(
                    normal=normal, gloss=gloss, specular=specular, size=list(values.shape[1::-1])
                )
            shine = float(sub.get("Shininess", "18"))
            rough = float(np.clip((2.0 / (shine + 2)) ** 0.25 + 0.16, 0.54, 0.88))
            f0 = np.array([float(v) for v in sub.get("Specular", "0.025,0.025,0.025").split(",")])
            reflectance = float(np.clip(np.dot(f0, [0.2126, 0.7152, 0.0722]) / 0.08, 0.10, 0.55))
            info = dict(
                kind="needle" if is_leaf else "bark",
                source=material,
                index=source["submaterial"],
                image=source["image"],
                relief=label,
                tint=source["tint"],
                tile=source["tile"],
                roughness=round(rough, 5),
                specular=round(reflectance, 5),
            )
            if is_leaf:
                if source["alpha_test"] <= 0 or not entry["backlight"]:
                    raise ValueError("Expected a cutout with authored back lighting: " + key)
                dead = "_dead_" in texture
                family = Path(material).parent.name
                back = np.array(entry["backlight"])
                info.update(
                    cut=source["alpha_test"],
                    donor_backlight=back.tolist(),
                    transmission=np.clip((0.44 + np.sqrt(back)) * (0.67 if dead else 1.0), 0.26, 0.94)
                    .round(5)
                    .tolist(),
                    wind_cm=0.0 if family == "ts_megatree" else 1.4 if dead else 3.2,
                    anchor_cm=list(ANCHOR_CM[family]),
                )
            else:
                repeat_u, repeat_v, strength = BARK[texture]
                info.update(scan_repeat=[repeat_u, repeat_v], scan_strength=strength)
            slots[key] = info
    if {s["kind"] for s in slots.values()} != {"bark", "needle"}:
        raise ValueError("Forest survey contains no supported conifer bark or needles")
    manifest = dict(
        schema=1,
        world=WORLD,
        photo=photo_name,
        scan_source="https://polyhaven.com/a/pine_bark",
        scan_source_sha256=checksums,
        packed=packed,
        slots=slots,
    )
    (folder / "ForestFoliage.json").write_text(json.dumps(manifest, sort_keys=True, indent=2) + "\n")
    return manifest


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("game", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--cache", type=Path, default=CACHE)
    args = p.parse_args()
    result = prepare(args.game, args.folder, args.cache)
    print(
        f"Prepared {len(result['slots'])} tree materials, {len(result['packed'])} native packed textures and one bark scan."
    )
