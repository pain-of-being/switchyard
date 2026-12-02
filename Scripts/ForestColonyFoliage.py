"""Build two Forest Colony tree materials on the original mounted mesh slots."""

import json
from pathlib import Path

import unreal as ue

from ImportRangeLook import asset, assets, custom, edit, node, prop, wire

F1 = ue.CustomMaterialOutputType.CMOT_FLOAT1
F2 = ue.CustomMaterialOutputType.CMOT_FLOAT2
F3 = ue.CustomMaterialOutputType.CMOT_FLOAT3
F4 = ue.CustomMaterialOutputType.CMOT_FLOAT4

RELIEF = """
float donorFade = 1.0 - smoothstep(14000.0, 36000.0, Depth);
float2 xy = (Native.rg * 2.0 - 1.0) * donorFade * Scale;
float rough = Surface.x - (Native.b - 0.5) * 0.23 * donorFade;
"""
BARK_DETAIL = """
float close = Surface.z * (1.0 - smoothstep(3600.0, 14000.0, Depth));
xy += (Photo.rg * 2.0 - 1.0) * close;
rough += (Photo.b - 0.5) * 0.24 * close;
"""
NORMAL_ROUGH = """
xy *= min(1.0, 0.92 / max(length(xy), 0.001));
return float4(xy, sqrt(saturate(1.0 - dot(xy, xy))), clamp(rough, 0.38, 0.96));
"""
WIND = """
float dist = length(World - Eye);
[branch] if (Amplitude <= 0.0 || dist >= 18000.0) return 0.0;
float flexibility = smoothstep(Anchor.x, Anchor.y, length(Local.xy)) * smoothstep(85.0, 380.0, Local.z);
float reach = 1.0 - smoothstep(8500.0, 18000.0, dist);
float phase = dot(World.xy, float2(0.00063, 0.00039)) + 0.00048 * Local.z;
float sway = (sin(0.83 * T + phase) + 0.22 * sin(1.91 * T + 1.63 * phase)) / 1.22;
return float3(.87, .47, .13) * (Amplitude * flexibility * reach * sway);
"""


def vec(mat, name, values, x, y):
    return node(
        mat,
        ue.MaterialExpressionVectorParameter,
        x,
        y,
        parameter_name=name,
        default_value=ue.LinearColor(*values, 1.0),
    )


def scalar(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value)


def sample(mat, name, texture, coordinates, x, y, linear=False):
    sampler = (
        ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
        if linear
        else ue.MaterialSamplerType.SAMPLERTYPE_COLOR
    )
    value = node(
        mat,
        ue.MaterialExpressionTextureSampleParameter2D,
        x,
        y,
        parameter_name=name,
        texture=texture,
        sampler_type=sampler,
    )
    wire(coordinates, value, "")
    return value


def rgba(mat, rgb, x, y):
    join = node(mat, ue.MaterialExpressionAppendVector, x, y)
    wire(rgb, join, "A")
    wire(rgb, join, "B", "A")
    return join


def mask(mat, expr, x, y, rgb):
    out = node(mat, ue.MaterialExpressionComponentMask, x, y, r=rgb, g=rgb, b=rgb, a=not rgb)
    wire(expr, out, "")
    return out


def build_master(kind, mats, first, photo, images):
    leaf = kind == "needle"
    name = "M_ForestNeedles" if leaf else "M_ForestBark"
    mat = asset(mats, name, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_MASKED if leaf else ue.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("two_sided", leaf)
    if leaf:
        mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        mat.set_editor_property("max_world_position_offset_displacement", 3.3)
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -1700, -260)
    repeats = vec(mat, "Repeat", (1, 1, 0), -1700, -90)
    uv1 = custom(mat, "Donor tree UVs", "return UV * S.xy;", F2, dict(UV=uv, S=repeats), -1450, -200)
    base = sample(mat, "Image", images[first["image"]], uv1, -1110, -350)
    donor = sample(mat, "NativeRelief", images[first["relief"]], uv1, -1110, -70, linear=True)
    native = rgba(mat, donor, -860, -10)
    depth = node(mat, ue.MaterialExpressionPixelDepth, -1100, 180)
    surface = vec(mat, "Surface", (0.7, 0.35, 0.0), -1110, 360)
    tint = vec(mat, "Tint", (1, 1, 1), -1110, -530)
    normal_scale = scalar(mat, "NormalStrength", 0.8, -1110, 510)
    relief_inputs = dict(Native=native, Depth=depth, Surface=surface, Scale=normal_scale)
    color_inputs = dict(Color=base, Tint=tint)
    if leaf:
        color = custom(mat, "Original needle colour", "return Color * Tint;", F3, color_inputs, -620, -470)
    else:
        scan_repeat = vec(mat, "ScanRepeat", (1, 1, 0), -1700, 420)
        uv2 = custom(
            mat, "Measured bark scan tiling", "return UV * S.xy;", F2, dict(UV=uv1, S=scan_repeat), -1440, 530
        )
        p = sample(mat, "PinePhoto", photo, uv2, -1110, 720, linear=True)
        scan = rgba(mat, p, -860, 730)
        relief_inputs["Photo"] = scan
        color_inputs.update(Photo=scan, Depth=depth, Surface=surface)
        color = custom(
            mat,
            "Photographic bark plate contrast",
            "float f=Surface.z*(1.-smoothstep(3600.,14000.,Depth));\n"
            "return Color*Tint*(1.+(Photo.a*2.-1.)*.32*f);",
            F3,
            color_inputs,
            -610,
            -470,
        )
    prop(color, "BASE_COLOR")
    relief = custom(
        mat,
        "Tangent relief and dry roughness",
        RELIEF + ("" if leaf else BARK_DETAIL) + NORMAL_ROUGH,
        F4,
        relief_inputs,
        -500,
        90,
    )
    prop(mask(mat, relief, -230, 65, True), "NORMAL")
    prop(mask(mat, relief, -230, 250, False), "ROUGHNESS")
    spec = custom(
        mat,
        "Native reflectance variation",
        "return clamp(Surface.y*(1.+.65*(Native.a-.5)),.04,.72);",
        F1,
        dict(Surface=surface, Native=native),
        -510,
        360,
    )
    prop(spec, "SPECULAR")
    if leaf:
        cut = scalar(mat, "Cut", 0.5, -1100, -790)
        opacity = custom(
            mat, "Donor needle cutout", "return A >= C ? 1.0 : 0.0;", F1, dict(A=base, C=cut), -540, -780
        )
        wire(base, opacity, "A", "A")
        prop(opacity, "OPACITY_MASK")
        transmission = vec(mat, "Transmission", (0.5, 0.5, 0.5), -1080, -1010)
        sub = custom(
            mat,
            "Source-coloured transmitted sunlight",
            "return Color * Transmission;",
            F3,
            dict(Color=color, Transmission=transmission),
            -530,
            -1030,
        )
        prop(sub, "SUBSURFACE_COLOR")
        # LocalVertexFactory provides the original mesh vertex (centimetres) for every ISM instance.
        local = node(mat, ue.MaterialExpressionPreSkinnedPosition, -1090, 750)
        world = node(mat, ue.MaterialExpressionWorldPosition, -1090, 900)
        eye = node(mat, ue.MaterialExpressionCameraPositionWS, -1090, 1050)
        clock = node(mat, ue.MaterialExpressionTime, -1090, 1200)
        amplitude = scalar(mat, "WindCm", 0.0, -1090, 1350)
        anchor = vec(mat, "AnchorCm", (35, 205, 0), -1090, 1500)
        offset = custom(
            mat,
            "Branches bend away from their fixed roots",
            WIND,
            F3,
            dict(Local=local, World=world, Eye=eye, T=clock, Amplitude=amplitude, Anchor=anchor),
            -520,
            1000,
        )
        prop(offset, "WORLD_POSITION_OFFSET")
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Could not save " + mat.get_path_name())
    return mat


def apply(input_dir, images, mats, materials, finish_instance):
    """Reparent the Forest survey's named tree instances in place; return the updated material entries."""
    path = Path(input_dir) / "ForestFoliage.json"
    data = json.loads(path.read_text())
    if (data["schema"], data["world"]) != (1, "ForestColony2017"):
        raise ValueError("Unexpected Forest foliage manifest")
    for label in [data["photo"], *data["packed"]]:
        tex = images[label]
        changed = False
        for key, value in (
            ("srgb", False),
            ("compression_settings", ue.TextureCompressionSettings.TC_BC7),
            ("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD),
            ("flip_green_channel", False),
        ):
            if tex.get_editor_property(key) != value:
                tex.set_editor_property(key, value)
                changed = True
        if changed and not assets.save_loaded_asset(tex, False):
            raise RuntimeError("Could not save packed foliage texture " + label)
    photo = images[data["photo"]]
    masters, updated = {}, {}
    for label, spec in data["slots"].items():
        kind = spec["kind"]
        if kind not in masters:
            masters[kind] = build_master(kind, mats, spec, photo, images)
        values = dict(
            Image=images[spec["image"]],
            NativeRelief=images[spec["relief"]],
            Tint=ue.LinearColor(*spec["tint"], 1),
            Repeat=ue.LinearColor(*spec["tile"], 0, 1),
            Surface=ue.LinearColor(spec["roughness"], spec["specular"], spec.get("scan_strength", 0), 1),
            NormalStrength=0.67 if kind == "needle" else 0.87,
        )
        if kind == "needle":
            values.update(
                Cut=spec["cut"],
                Transmission=ue.LinearColor(*spec["transmission"], 1),
                WindCm=spec["wind_cm"],
                AnchorCm=ue.LinearColor(*spec["anchor_cm"], 0, 1),
            )
        else:
            values.update(PinePhoto=photo, ScanRepeat=ue.LinearColor(*spec["scan_repeat"], 0, 1))
        updated[label] = finish_instance(label, masters[kind], values)
    materials.update(updated)
    ue.log(f"Forest foliage finish updated {len(updated)} existing native tree material slots")
    return updated


def apply_needle_shadow_cache(level_actors):
    """Cache the tiny needle motion in Forest Colony's placed tree shadows. Return the number changed."""
    path = "/Game/LocalPlaytests/Maps2017/ForestColony2017/Materials/M_ForestNeedles"
    if not assets.does_asset_exist(path):
        return 0
    needles = assets.load_asset(path)
    if not isinstance(needles, ue.Material):
        raise RuntimeError("Cannot resolve Forest Colony needle material " + path)
    policy = ue.ShadowCacheInvalidationBehavior.RIGID
    matched = instances = changed = 0
    for actor in level_actors:
        if not (actor.actor_has_tag("Native2017_ForestColony2017") and actor.actor_has_tag("Native2017Visual")):
            continue
        for component in actor.get_components_by_class(ue.InstancedStaticMeshComponent):
            if not component.is_visible() or component.get_editor_property("hidden_in_game"):
                continue
            if not any(
                material and material.get_base_material() == needles for material in component.get_materials()
            ):
                continue
            matched += 1
            instances += component.get_instance_count()
            if component.get_editor_property("shadow_cache_invalidation_behavior") != policy:
                component.modify()
                # Preserve the placed Blueprint component and its instance transforms during the offline bake.
                component.set_editor_property(
                    "shadow_cache_invalidation_behavior", policy, ue.PropertyAccessChangeNotifyMode.NEVER
                )
                changed += 1
    ue.log(f"Forest needle shadow cache | {matched} visual ISMs | {instances} instances | {changed} changed")
    return changed
