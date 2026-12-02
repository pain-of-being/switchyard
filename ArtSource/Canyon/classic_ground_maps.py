"""Extract the October 2017 Canyon terrain layers' surface maps for the classic ground material.

The first terrain pass kept only each layer's diffuse. The client's layer materials also carry a tangent-space
normal map, usually a specular map, and on the cliff layer a fine detail normal. This writes them beside the
existing ground sources, normalised to the engine's DirectX green-down convention, with a manifest of tiling.

    python classic_ground_maps.py "<client>/Game"
"""
import argparse
import hashlib
import json
from io import BytesIO
from pathlib import Path
import xml.etree.ElementTree as ET
from zipfile import ZipFile

import numpy as np
from PIL import Image

from canyon_surface_detail import prepare as prepare_surface_detail

ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "Saved" / "ClassicCanyon2017" / "Ground" / "Maps"
CLASSIC_LEVEL_HASH = "d015fa54f2c7b414ab320047d1591f007a1647679929cb115da252a958320895"


def dds_path(file):
    return str(Path(file).with_suffix(".dds")).replace("\\", "/").lower()


def tile(texture):
    mod = texture.find("TexMod")
    return None if mod is None else (float(mod.get("TileU", "1")), float(mod.get("TileV", "1")))


def green_down(rgb):
    """Whether a tangent-space normal map follows the DirectX green-down convention.

    For a height field h over image columns u and rows v, a green-down map stores R = -dh/du and G = -dh/dv, so
    dR/dv and dG/du agree; a green-up map stores G = +dh/dv and they disagree."""
    n = rgb[..., :2].astype(np.float64) / 127.5 - 1.
    dr_dv = np.diff(n[..., 0], axis=0)[:, :-1]
    dg_du = np.diff(n[..., 1], axis=1)[:-1, :]
    return float(np.sum(dr_dv * dg_du)) > 0., float(np.corrcoef(dr_dv.ravel(), dg_du.ravel())[0, 1])


def normal_png(data, destination):
    # The client's maps are green-down like the engine's: every map with a clear curl signal agrees (0.13 to 0.42
    # on this level), and the weak ones (-0.07 to 0.06, mostly flat soils) are too noisy to decide alone.
    rgb = np.array(Image.open(BytesIO(data)).convert("RGB"))
    down, agreement = green_down(rgb)
    if agreement < -.15:
        raise ValueError(f"{destination.name} reads green-up ({agreement:.2f}); this level's maps are expected green-down")
    xy = rgb[..., :2].astype(np.float64) / 127.5 - 1.
    z = np.sqrt(np.clip(1. - (xy ** 2).sum(-1), 0., 1.))
    out = np.dstack([xy, z]) * 127.5 + 127.5
    Image.fromarray(np.clip(out + .5, 0, 255).astype(np.uint8), "RGB").save(destination)
    return {"source_green_down": down, "curl_agreement": round(agreement, 3), "size": list(rgb.shape[1::-1])}


def grey_png(data, destination):
    im = Image.open(BytesIO(data)).convert("RGB")
    grey = np.array(im).astype(np.float64).mean(-1)
    Image.fromarray(np.clip(grey + .5, 0, 255).astype(np.uint8), "L").save(destination)
    return {"size": list(im.size), "mean": round(float(grey.mean()) / 255., 4), "spread": round(float(grey.std()) / 255., 4)}


def classic_level(game):
    level_path = game / "Levels/canyonnetwork/level.pak"
    with level_path.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != CLASSIC_LEVEL_HASH:
            raise ValueError("The selected level does not match the October 2017 release")
    return level_path


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game", type=Path, help="MWO Game folder containing GameData.pak and Textures.pak")
    g = ap.parse_args().game
    level_path = classic_level(g)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    manifest = {"level_sha256": CLASSIC_LEVEL_HASH, "layers": {}}
    with ZipFile(level_path) as level, ZipFile(g / "GameData.pak") as game, ZipFile(g / "Textures.pak") as textures:
        materials = {p.lower(): p for p in game.namelist()}
        sources = {p.lower(): p for p in textures.namelist()}
        for layer in ET.fromstring(level.read("leveldata.xml")).find("SurfaceTypes"):
            index = int(layer.get("SurfaceTypeID"))
            mat = ET.fromstring(game.read(materials[layer.get("Name").lower() + ".mtl"]))
            sub = mat.find("./SubMaterials/Material[@Name='z']")
            mat = sub if sub is not None else mat
            maps = {t.get("Map"): t for t in mat.find("Textures")}
            name = f"Layer{index:02}"
            # The layer's own lighting response: specular colour and Blinn-Phong shininess.
            spec = [float(v) for v in mat.get("Specular", "0.04,0.04,0.04").split(",")]
            entry = {"material": layer.get("Name"), "diffuse_tile": tile(maps["Diffuse"]),
                     "specular_level": round(sum(spec) / 3., 5), "shininess": float(mat.get("Shininess", "10"))}
            for kind, suffix, write in (("Bumpmap", "N", normal_png), ("Specular", "S", grey_png), ("Detail", "D", normal_png)):
                texture = maps.get(kind)
                if texture is None or dds_path(texture.get("File")) not in sources:
                    continue
                file = f"T_Classic{name}_{suffix}.png"
                info = write(textures.read(sources[dds_path(texture.get("File"))]), OUTPUT / file)
                entry[kind.lower()] = {"file": file, "source": texture.get("File"), "tile": tile(texture), **info}
            manifest["layers"][name] = entry
            print(name, layer.get("Name"), {k: (v["file"], v.get("tile"), v.get("source_green_down")) for k, v in entry.items()
                                           if isinstance(v, dict)})
        prepare_surface_detail(OUTPUT.parent / "SurfaceDetail", level.read("terrain/terrain.dat"),
                               manifest["layers"], CLASSIC_LEVEL_HASH)
    # Neutral stand-ins for layers without a map, so every layer shares one material.
    Image.new("RGB", (4, 4), (128, 128, 255)).save(OUTPUT / "T_ClassicFlat_N.png")
    Image.new("L", (4, 4), 64).save(OUTPUT / "T_ClassicNeutral_S.png")
    (OUTPUT / "Maps.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Wrote {sum(isinstance(m, dict) for v in manifest['layers'].values() for m in v.values())} surface maps for {len(manifest['layers'])} layers to {OUTPUT}")


if __name__ == "__main__":
    main()
