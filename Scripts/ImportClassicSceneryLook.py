"""Give the October 2017 Canyon rock formations and rock arches their authored relief and gloss.

Run through UnrealEditor-Cmd after ArtSource/Canyon/classic_scenery_surfaces.py. It builds M_ClassicScenery and moves
only the opaque Rock and RockBridge instances onto it, keeping their diffuse, tint, UV repeat and original UVs; the
meshes, their collision, masked foliage and every other slot stay as they are.
"""
import json
from pathlib import Path
import sys

import unreal as ue
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire

ROOT = Path(__file__).resolve().parents[1]
SURFACES = ROOT / "Saved" / "ClassicCanyon2017" / "TexturedScenery" / "Surfaces"
BASE = "/Game/LocalPlaytests/ClassicCanyon2017"
MATS = BASE + "/Materials"
TEX = BASE + "/Textures"
surface_data = json.loads((SURFACES / "Surfaces.json").read_text())
survey = json.loads((SURFACES.parents[1] / "Ground" / "Survey.json").read_text())
if surface_data["level_sha256"] != survey["level_sha256"]:
    raise ValueError("The rock surfaces and the terrain survey come from different levels")
manifest = surface_data["slots"]

# How hard the authored relief and the arches' fine detail bend the surface, and the most a wet-looking source
# material may lower roughness to: the client's lobe was not energy-normalised, so its shininess reads glossier here.
RELIEF = .9
DETAIL = .45
SMOOTHEST = .58


def texture(path, kind):
    output = ROOT / "Content" / TEX.removeprefix("/Game/") / (path.stem + ".uasset")
    if not (output.is_file() and output.stat().st_mtime >= path.stat().st_mtime):
        task = ue.AssetImportTask()
        task.filename = str(path)
        task.destination_path = TEX
        task.automated = True
        task.replace_existing = True
        task.save = True
        tools.import_asset_tasks([task])
    tex = assets.load_asset(TEX + "/" + path.stem)
    if not isinstance(tex, ue.Texture2D):
        raise ValueError(f"Failed to import {path}")
    tex.set_editor_property("srgb", False)
    if kind == "normal":
        tex.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD_NORMAL_MAP)
        tex.set_editor_property("flip_green_channel", False)
    else:
        tex.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_GRAYSCALE)
        tex.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD_SPECULAR)
    assets.save_loaded_asset(tex, False)
    return tex


def scalar(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value)


def vector(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=ue.LinearColor(*value))


def sample(mat, name, tex, kind, uv, x, y):
    expr = node(mat, ue.MaterialExpressionTextureSampleParameter2D, x, y, parameter_name=name, texture=tex, sampler_type=kind)
    wire(uv, expr, "")
    return expr


def tiers(mat, x, y, high, low=None, medium=None, epic=None):
    """A quality switch, selected by the Shading tier: High (and anything unconnected) takes the full path."""
    switch = node(mat, ue.MaterialExpressionQualitySwitch, x, y)
    wire(high, switch, "Default")
    for pin, path in (("Low", low), ("Medium", medium), ("Epic", epic)):
        if path:
            wire(path, switch, pin)
    return switch


def master(flat, full_gloss, image):
    mat = asset(MATS, "M_ClassicScenery", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    float1, float3 = ue.CustomMaterialOutputType.CMOT_FLOAT1, ue.CustomMaterialOutputType.CMOT_FLOAT3
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -1500, -200)
    tiled = custom(mat, "Authored UV repeat", "return UV*Scale.xy;", ue.CustomMaterialOutputType.CMOT_FLOAT2,
                   {"UV": uv, "Scale": vector(mat, "Repeat", (1, 1, 0, 1), -1500, -60)}, -1250, -160)
    diffuse = sample(mat, "Image", image, ue.MaterialSamplerType.SAMPLERTYPE_COLOR, tiled, -1000, -420)
    colour = custom(mat, "Diffuse tint", "return Image*Tint;", float3,
                    {"Image": diffuse, "Tint": vector(mat, "Tint", (1, 1, 1, 1), -1000, -260)}, -650, -400)
    relief = sample(mat, "Normal", flat, ue.MaterialSamplerType.SAMPLERTYPE_NORMAL, tiled, -1000, -100)
    fine_uv = custom(mat, "Detail repeat", "return UV*S;", ue.CustomMaterialOutputType.CMOT_FLOAT2,
                     {"UV": uv, "S": scalar(mat, "DetailRepeat", 8., -1500, 60)}, -1250, 40)
    fine = sample(mat, "DetailNormal", flat, ue.MaterialSamplerType.SAMPLERTYPE_NORMAL, fine_uv, -1000, 60)
    strength = scalar(mat, "NormalStrength", RELIEF, -1000, 220)
    bent = custom(mat, "Authored relief", "return normalize(float3(N.xy * K, 1.));", float3,
                  {"N": relief, "K": strength}, -650, -100)
    detailed = custom(mat, "Authored relief with fine detail", "return normalize(float3(N.xy * K + D.xy * F, 1.));", float3,
                      {"N": relief, "K": strength, "D": fine, "F": scalar(mat, "DetailStrength", 0., -1000, 300)}, -650, 0)
    upright = node(mat, ue.MaterialExpressionConstant3Vector, -650, 100, constant=ue.LinearColor(0, 0, 1, 1))
    gloss = sample(mat, "Gloss", full_gloss, ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE, tiled, -1000, 400)
    weight = scalar(mat, "GlossWeight", 0., -1000, 560)
    rough = scalar(mat, "Roughness", .89, -650, 300)
    # The gloss mask lifts or lowers the source material's own roughness and specular around its mean.
    surface = custom(mat, "Roughness from the authored gloss", "return clamp(R - .3 * (G - .5) * W, Smoothest, .98);", float1,
                     {"R": scalar(mat, "SurfaceRoughness", .75, -1000, 640), "G": gloss, "W": weight,
                      "Smoothest": scalar(mat, "Smoothest", SMOOTHEST, -1000, 720)}, -650, 420)
    shine = custom(mat, "Specular from the authored gloss", "return S * lerp(1., lerp(.4, 1.3, G), W);", float1,
                   {"S": scalar(mat, "SpecularLevel", .25, -650, 520), "G": gloss, "W": weight}, -400, 520)
    default_specular = node(mat, ue.MaterialExpressionConstant, -400, 620, r=.5)
    prop(colour, "BASE_COLOR")
    prop(tiers(mat, -300, -60, bent, low=upright, epic=detailed), "NORMAL")
    prop(tiers(mat, -300, 300, surface, low=rough, medium=rough), "ROUGHNESS")
    prop(tiers(mat, -150, 520, shine, low=default_specular, medium=default_specular), "SPECULAR")
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    return mat


def response(entry):
    """The source material's own shininess and specular colour, converted as on the ground and kept restrained."""
    rough = min(.97, max(SMOOTHEST, (2. / (entry["shininess"] + 2.)) ** .25 + .25))
    level = .1 + .3 * min(1., entry["specular"] / .3)
    return rough, level


def main():
    flat = texture(SURFACES / "T_Scenery_Flat_N.png", "normal")
    full_gloss = texture(SURFACES / "T_Scenery_FullGloss.png", "grey")
    first = assets.load_asset(f"{MATS}/MI_{next(iter(manifest))}")
    mat = master(flat, full_gloss, edit.get_material_instance_texture_parameter_value(first, "Image"))
    done = []
    for slot, entry in manifest.items():
        mi = assets.load_asset(f"{MATS}/MI_{slot}")
        if not isinstance(mi, ue.MaterialInstanceConstant):
            raise ValueError(f"The scenery has no MI_{slot}")
        # The converted values, carried over unchanged.
        image = edit.get_material_instance_texture_parameter_value(mi, "Image")
        tint = edit.get_material_instance_vector_parameter_value(mi, "Tint")
        repeat = edit.get_material_instance_vector_parameter_value(mi, "Repeat")
        base_rough = edit.get_material_instance_scalar_parameter_value(mi, "Roughness")
        edit.set_material_instance_parent(mi, mat)
        edit.set_material_instance_texture_parameter_value(mi, "Image", image)
        edit.set_material_instance_vector_parameter_value(mi, "Tint", tint)
        edit.set_material_instance_vector_parameter_value(mi, "Repeat", repeat)
        edit.set_material_instance_scalar_parameter_value(mi, "Roughness", base_rough)
        normal, gloss, detail = entry.get("normal"), entry.get("gloss"), entry.get("detail")
        edit.set_material_instance_texture_parameter_value(mi, "Normal", texture(SURFACES / normal["file"], "normal") if normal else flat)
        edit.set_material_instance_scalar_parameter_value(mi, "NormalStrength", RELIEF if normal else 0.)
        edit.set_material_instance_texture_parameter_value(mi, "Gloss", texture(SURFACES / gloss["file"], "grey") if gloss else full_gloss)
        edit.set_material_instance_scalar_parameter_value(mi, "GlossWeight", 1. if gloss else 0.)
        edit.set_material_instance_texture_parameter_value(mi, "DetailNormal", texture(SURFACES / detail["file"], "normal") if detail else flat)
        edit.set_material_instance_scalar_parameter_value(mi, "DetailStrength", DETAIL if detail else 0.)
        edit.set_material_instance_scalar_parameter_value(mi, "DetailRepeat", detail["tile"] if detail else 8.)
        rough, level = response(entry)
        edit.set_material_instance_scalar_parameter_value(mi, "SurfaceRoughness", rough)
        edit.set_material_instance_scalar_parameter_value(mi, "SpecularLevel", level)
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi, False)
        done.append(f"{slot} normal {'yes' if normal else 'no'} gloss {'yes' if gloss else 'no'} detail {'yes' if detail else 'no'} "
                    f"roughness {rough:.2f} specular {level:.2f}")
    ue.log("Classic scenery look applied | " + " | ".join(done))


if __name__ == "__main__":
    main()
