"""Assemble the installed 2017 AS7-D and the Reaper refit in the private study folder."""

import argparse
import importlib.util
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
SHARED = HERE.parent / "Cataphract3D"
sys.path.append(str(SHARED))
from donor import read
from refit import (
    PAINT,
    native_part,
    prepare_textures,
    refit_castings,
    seat_missile_caps,
)

SPEC = importlib.util.spec_from_file_location("rig_export", SHARED / "build.py")
export = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(export)


def pack_blend(parts, joints, folder, textures, *, model="AtlasReaper", finishes=PAINT):
    import bpy

    path = folder / ("SK_" + model + ".blend")
    export.write_blend(parts, joints, path, finishes=finishes, label=model)
    for name, files in textures.items():
        mat = bpy.data.materials[name]
        nodes, links = mat.node_tree.nodes, mat.node_tree.links
        shader = nodes.get("Principled BSDF")
        for role, file in files.items():
            tex = nodes.new("ShaderNodeTexImage")
            tex.image = bpy.data.images.load(
                str(folder / "Textures" / file), check_existing=True
            )
            if role != "color":
                tex.image.colorspace_settings.name = "Non-Color"
            if role == "normal":
                normal = nodes.new("ShaderNodeNormalMap")
                # The donor atlas stores DirectX tangent Y; Blender expects OpenGL Y.
                curve = nodes.new("ShaderNodeRGBCurve")
                pts = curve.mapping.curves[1].points
                pts[0].location = (0, 1)
                pts[-1].location = (1, 0)
                curve.mapping.update()
                links.new(tex.outputs["Color"], curve.inputs["Color"])
                links.new(curve.outputs["Color"], normal.inputs["Color"])
                links.new(normal.outputs["Normal"], shader.inputs["Normal"])
            else:
                links.new(
                    tex.outputs["Color"],
                    shader.inputs["Base Color" if role == "color" else "Roughness"],
                )
            tex.image.pack()
    bpy.ops.wm.save_as_mainfile(filepath=str(path), compress=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("--blend", action="store_true")
    args = parser.parse_args()
    folder = ROOT / "Saved/AtlasReaper"
    folder.mkdir(parents=True, exist_ok=True)
    base = []
    donor = read(args.game, lambda section, part: native_part(section, part, base))
    seat_missile_caps(base, donor["joints"])
    armor = refit_castings(base)
    parts = base + armor
    textures = prepare_textures(args.game, folder / "Textures")
    donor["visual_triangles"] = export.write_glb(
        parts,
        donor["joints"],
        folder / "SK_AtlasReaper.glb",
        finishes=PAINT,
        asset="SK_AtlasReaper",
        rig_name="AtlasReaper",
        label="Atlas Reaper",
        description="AS7-D field refit",
    )
    donor.update(
        finishes=PAINT,
        visual_parts=len(parts),
        textures=textures,
        native_triangles=sum(len(p.faces) for p in base),
        native_parts=len(base),
    )
    (folder / "AtlasReaper.json").write_text(
        json.dumps(donor, separators=(",", ":")) + "\n"
    )
    print(
        f"{len(base)} native pieces, {len(armor)} new castings, {donor['visual_triangles']} total triangles",
        flush=True,
    )
    if args.blend:
        pack_blend(parts, donor["joints"], folder, textures)


if __name__ == "__main__":
    main()
