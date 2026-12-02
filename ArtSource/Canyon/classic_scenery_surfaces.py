"""Extract the October 2017 Canyon rock formations' and rock arches' authored surface maps.

The scenery conversion kept each slot's diffuse only. The client's materials also carry a tangent-space normal map,
a gloss mask in the diffuse alpha, and on the arches a fine detail normal. This writes them beside the converted
scenery with a manifest the importer reads. Only the Rock and RockBridge slots are taken; the arches' blend layer and
every slot's vertex tint ride on vertex colours, which the converted meshes do not carry, so they are left out.

    python classic_scenery_surfaces.py "<client>/Game"
"""
import argparse
import io
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

import numpy as np
from PIL import Image

from classic_ground_maps import CLASSIC_LEVEL_HASH, classic_level, normal_png
import retail_materials

ROOT = Path(__file__).resolve().parents[2]
SCENERY = ROOT / "Saved" / "ClassicCanyon2017" / "TexturedScenery"
OUTPUT = SCENERY / "Surfaces"
GROUPS = {"Rock", "RockBridge"}
# A gloss mask with less spread than this is one flat value, and the material's own specular says the same.
FLAT_GLOSS = .02


def dds_key(path):
    return re.sub(r"\.\w+$", ".dds", path.lower().replace("\\", "/"))


def read(library, path):
    archive, name = library.files[dds_key(path)]
    return archive.read(name)


def gloss_png(data, destination):
    image = Image.open(io.BytesIO(data))
    if "A" not in image.getbands():
        return None
    alpha = np.array(image.getchannel("A")).astype(np.float64) / 255.
    if alpha.std() < FLAT_GLOSS:
        return None
    Image.fromarray(np.clip(alpha * 255. + .5, 0, 255).astype(np.uint8), "L").save(destination)
    return {"size": list(image.size), "mean": round(float(alpha.mean()), 4), "spread": round(float(alpha.std()), 4)}


def source_material(library, source):
    """The client sub-material a slot came from: '<material or model path>#<index> <name>'."""
    path, rest = source.split("#", 1)
    index = int(rest.split()[0])
    key = path.lower().replace("\\", "/")
    key = key if key.endswith(".mtl") else re.sub(r"\.cgf$", "", key) + ".mtl"
    archive, name = library.files[key]
    root = ET.fromstring(archive.read(name).decode("utf8", "replace"))
    subs = root.find("SubMaterials")
    return (list(subs) if subs is not None else [root])[index]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game", type=Path, help="MWO Game folder containing GameData.pak and the regional model packs")
    game = ap.parse_args().game
    classic_level(game)
    library = retail_materials.Library(game)
    slots = json.loads((SCENERY / "Materials.json").read_text())["slots"]
    OUTPUT.mkdir(parents=True, exist_ok=True)
    manifest = {"level_sha256": CLASSIC_LEVEL_HASH,
                "about": "Rock and rock-arch surface maps keyed by GLB material slot. Vertex tint and the arches' blend "
                         "layer need vertex colours the converted meshes do not carry.", "slots": {}}
    for slot, spec in sorted(slots.items()):
        if not GROUPS & set(spec.get("groups", [])) or spec.get("alpha_test", 0) > 0 or not spec.get("diffuse"):
            continue
        material = source_material(library, spec["sources"][0])
        features = material.get("StringGenMask", "")
        maps = {t.get("Map"): t for t in material.iter("Texture")}
        entry = {"source": spec["sources"][0], "features": features,
                 "specular": round(float(np.mean([float(v) for v in material.get("Specular", "0,0,0").split(",")])), 5),
                 "shininess": float(material.get("Shininess", "10"))}
        bump = maps.get("Bumpmap")
        if bump is not None and dds_key(bump.get("File")) in library.files:
            file = f"T_Scenery_{Path(dds_key(bump.get('File'))).stem}.png"
            entry["normal"] = {"file": file, "texture": bump.get("File"), **normal_png(read(library, bump.get("File")), OUTPUT / file)}
        if "%GLOSS_DIFFUSEALPHA" in features:
            file = f"T_Scenery_{Path(dds_key(spec['source_texture'])).stem}_gloss.png"
            gloss = gloss_png(read(library, spec["source_texture"]), OUTPUT / file)
            if gloss:
                entry["gloss"] = {"file": file, "texture": spec["source_texture"], **gloss}
        detail = maps.get("Detail")
        if detail is not None and "%DETAIL_TEXTURE_IS_NORMALMAP" in features and dds_key(detail.get("File")) in library.files:
            file = f"T_Scenery_{Path(dds_key(detail.get('File'))).stem}.png"
            params = material.find("PublicParams")
            mod = detail.find("TexMod")
            tile = float(mod.get("TileU", "1")) if mod is not None else float((params.attrib if params is not None else {}).get("DetailTiling", "8"))
            entry["detail"] = {"file": file, "texture": detail.get("File"), "tile": tile,
                               **normal_png(read(library, detail.get("File")), OUTPUT / file)}
        manifest["slots"][slot] = entry
        print(slot, {k: (v["file"], v.get("curl_agreement", v.get("mean"))) for k, v in entry.items() if isinstance(v, dict)},
              "specular", entry["specular"], "shininess", entry["shininess"])
    Image.new("RGB", (4, 4), (128, 128, 255)).save(OUTPUT / "T_Scenery_Flat_N.png")
    Image.new("L", (4, 4), 255).save(OUTPUT / "T_Scenery_FullGloss.png")
    (OUTPUT / "Surfaces.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Wrote surface maps for {len(manifest['slots'])} rock and arch slots to {OUTPUT}")


if __name__ == "__main__":
    main()
