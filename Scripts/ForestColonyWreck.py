"""Install the Forest Colony wreck finishes on the four existing scenery meshes."""

import json

import unreal as ue
from ImportRangeLook import asset, assets, custom, edit, node, prop, wire


def master(folder, masked, color, surface):
    name = "M_ForestWreck" + ("Masked" if masked else "")
    mat = asset(folder, name, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    if masked:
        mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_MASKED)
        mat.set_editor_property("two_sided", True)
    image = node(
        mat,
        ue.MaterialExpressionTextureSampleParameter2D,
        -680,
        -120,
        parameter_name="Image",
        texture=color,
    )
    tint = node(
        mat,
        ue.MaterialExpressionVectorParameter,
        -680,
        50,
        parameter_name="Tint",
        default_value=ue.LinearColor(1, 1, 1, 1),
    )
    rgb = node(mat, ue.MaterialExpressionMultiply, -355, -120)
    wire(image, rgb, "A")
    wire(tint, rgb, "B")
    prop(rgb, "BASE_COLOR")
    packed = node(
        mat,
        ue.MaterialExpressionTextureSampleParameter2D,
        -680,
        300,
        parameter_name="Surface",
        texture=surface,
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR,
    )
    normal = custom(
        mat,
        "Reconstruct tangent normal",
        "float2 n = S.rg*2-1; return normalize(float3(n,sqrt(saturate(1-dot(n,n)))));",
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
        {"S": packed},
        -355,
        250,
    )
    prop(normal, "NORMAL")
    prop(packed, "ROUGHNESS", "B")
    prop(packed, "METALLIC", "A")
    if masked:
        cut = node(
            mat,
            ue.MaterialExpressionScalarParameter,
            -680,
            550,
            parameter_name="Cut",
            default_value=0.5,
        )
        alpha = custom(
            mat,
            "Original cutout",
            "return A>=C ? 1 : 0;",
            ue.CustomMaterialOutputType.CMOT_FLOAT1,
            {"A": image, "C": cut},
            -355,
            550,
        )
        wire(image, alpha, "A", "A")
        prop(alpha, "OPACITY_MASK")
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Could not save " + name)
    return mat


def apply(folder, images, dest, materials, finish_instance):
    slots = json.loads((folder / "ForestWreck.json").read_text())["slots"]
    survey = json.loads((folder / "Survey.json").read_text())["scene"]["materials"]
    masters = {}
    for texture in {images[v["surface"]] for v in slots.values()}:
        texture.set_editor_property("srgb", False)
        texture.set_editor_property(
            "compression_settings", ue.TextureCompressionSettings.TC_BC7
        )
        texture.set_editor_property("compression_no_alpha", False)
        if not assets.save_loaded_asset(texture, False):
            raise RuntimeError("Could not save " + texture.get_name())
    for key, slot in slots.items():
        mat = survey[key]
        if mat["tile"] != [1, 1]:
            raise ValueError("Expected native atlas UVs for " + key)
        color, surface = images[slot["image"]], images[slot["surface"]]
        masked = mat["alpha_test"] > 0
        if masked not in masters:
            masters[masked] = master(dest, masked, color, surface)
        params = dict(
            Image=color, Surface=surface, Tint=ue.LinearColor(*mat["tint"], 1)
        )
        if masked:
            params["Cut"] = mat["alpha_test"]
        materials[key] = finish_instance(key, masters[masked], params)
    return len(slots)
