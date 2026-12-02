"""Build independent Atlas cosmetic models on the AS7-D bind rig."""

import argparse
import json
from pathlib import Path
import shutil
from concept_finishes import PALETTES, death_mask, forged_plate, native_body

from build import (
    ROOT,
    export,
    native_part,
    pack_blend,
    prepare_textures,
    read,
    seat_missile_caps,
)
from refit import PAINT
from concepts import DESIGNS, armor


def colorway(name, source, dest, textures, parts):
    finishes = {
        **PAINT,
        **PALETTES[name],
        "Furnace": ("ff711c", 0.18, 0.55, 3.1 if name == "Hellforged" else 1.35),
    }
    inputs = {
        "FactoryArmor": native_body(name, source, dest, textures["FactoryArmor"]),
        "DeathMask": death_mask(name, parts, source, dest, textures["DeathMask"]),
        "WeaponArmor": dict(textures["WeaponArmor"]),
    }
    for slot in ("Mantle", "Trim"):
        inputs[slot] = forged_plate(name, slot, dest, source, textures["Underplate"])
    for maps in inputs.values():
        for file in maps.values():
            if not file.startswith(name + "_"):
                shutil.copyfile(source / file, dest / file)
    return finishes, inputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("--variant", choices=DESIGNS)
    parser.add_argument("--blend", action="store_true")
    args = parser.parse_args()
    root = ROOT / "Saved/AtlasVariants"
    source = root / "Shared/Textures"
    textures = prepare_textures(args.game, source)
    base = []
    donor = read(args.game, lambda section, part: native_part(section, part, base))
    seat_missile_caps(base, donor["joints"])
    for name in [args.variant] if args.variant else DESIGNS:
        folder = root / name
        target = folder / "Textures"
        target.mkdir(exist_ok=True, parents=True)
        finishes, images = colorway(name, source, target, textures, base)
        parts = base + armor(name)
        used = {f.finish for p in parts for f in p.faces}
        finishes = {k: v for k, v in finishes.items() if k in used}
        images = {k: v for k, v in images.items() if k in used}
        model = "Atlas" + name
        count = export.write_glb(
            parts,
            donor["joints"],
            folder / ("SK_" + model + ".glb"),
            finishes=finishes,
            asset="SK_" + model,
            rig_name=model,
            label="Atlas " + name,
            description="AS7-D cosmetic refit",
        )
        manifest = dict(
            donor,
            native_parts=len(base),
            visual_parts=len(parts),
            visual_triangles=count,
            native_triangles=sum(len(p.faces) for p in base),
            finishes=finishes,
            textures=images,
        )
        (folder / (model + ".json")).write_text(
            json.dumps(manifest, separators=(",", ":")) + "\n"
        )
        print(
            f"{name}: {count} triangles, {len(parts) - len(base)} refit pieces",
            flush=True,
        )
        if args.blend:
            pack_blend(
                parts, donor["joints"], folder, images, model=model, finishes=finishes
            )


if __name__ == "__main__":
    main()
