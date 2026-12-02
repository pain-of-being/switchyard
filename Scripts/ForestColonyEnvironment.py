"""Build Forest Colony's archived river, beach and cloud materials in the calling map's private package."""

import math
from pathlib import Path

import unreal as ue

from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire
import ForestColonyCurrents
import ForestColonySpray


F1 = ue.CustomMaterialOutputType.CMOT_FLOAT1
F2 = ue.CustomMaterialOutputType.CMOT_FLOAT2
F3 = ue.CustomMaterialOutputType.CMOT_FLOAT3


def _color(rgb):
    return ue.LinearColor(*rgb[:3], 1.0)


def _vec(mat, key, xyz, x, y):
    return node(mat, ue.MaterialExpressionVectorParameter, x, y, parameter_name=key, default_value=_color(xyz))


def _scalar(mat, key, value, x, y):
    return node(mat, ue.MaterialExpressionScalarParameter, x, y, parameter_name=key, default_value=value)


def _sample(mat, key, texture, sampler, uv, x, y):
    value = node(mat, ue.MaterialExpressionTextureSampleParameter2D, x, y,
                 parameter_name=key, texture=texture, sampler_type=sampler)
    wire(uv, value, "")
    return value


def _save(mat):
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Could not save " + mat.get_path_name())
    return mat


def _master(mats, name):
    mat = asset(mats, name, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("two_sided", True)
    return mat


def _wind_texture(mats):
    # Use the authored source directly so a standalone Forest import needs no cooked Canyon packages.
    source = Path(__file__).resolve().parents[1] / "ArtSource/Canyon/T_CanyonLakeRipples.png"
    folder = mats.rsplit("/", 1)[0] + "/Textures"
    task = ue.AssetImportTask()
    task.filename = str(source)
    task.destination_path = folder
    task.destination_name = "T_ForestWindRipples"
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    tex = assets.load_asset(folder + "/T_ForestWindRipples")
    if not isinstance(tex, ue.Texture2D):
        raise RuntimeError(f"Could not import Forest surface normals from {source}")
    tex.set_editor_property("srgb", False)
    tex.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_NORMALMAP)
    tex.set_editor_property("mip_gen_settings", ue.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    tex.set_editor_property("address_x", ue.TextureAddress.TA_WRAP)
    tex.set_editor_property("address_y", ue.TextureAddress.TA_WRAP)
    if not assets.save_loaded_asset(tex, False):
        raise RuntimeError("Could not save Forest surface normals")
    return tex


def _pool(mats, normal, wind_normal):
    # Single Layer Water takes the actual underlying scene depth. Shared desktop shaders select the
    # current renderer's reflection pass and specified skylight, including on SM5 without Lumen.
    mat = _master(mats, "M_ForestWater")
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_SINGLE_LAYER_WATER)
    mat.set_editor_property("tangent_space_normal", False)
    pos = node(mat, ue.MaterialExpressionWorldPosition, -1450, -450)
    clock = node(mat, ue.MaterialExpressionTime, -1450, -280)
    wave = _vec(mat, "Wave", (2.5, 1.25, 0.18), -1450, -140)
    flow = _vec(mat, "Velocity", (0.0, 0.01, 0.0), -1450, 45)
    # The authored tile contains roughly 31 dominant crests. Its metre repeat controls actual spacing.
    surface = _vec(mat, "WindSurface", (45.0, 0.075, 0.16), -1450, 210)
    direction = custom(mat, "Mission wind direction",
                       "return length(F.xy) > .0001 ? normalize(F.xy) : float2(1,0);",
                       F2, {"F": flow}, -1210, 90)
    uv = custom(mat, "Wind-aligned crest spacing and drift",
                "float2 m=P.xy*.01; float2 side=float2(-D.y,D.x);\n"
                "return (float2(dot(m,D),dot(m,side))-float2(max(length(F.xy),S.y)*T,0))/S.x;",
                F2, {"P": pos, "D": direction, "S": surface, "F": flow, "T": clock}, -1030, -465)
    detail_uv = custom(mat, "Crossing capillary waves",
                       "return (float2(-P.y,P.x)*.01+F.xy*T*.57)*W.y/max(.1,W.x);",
                       F2, {"P": pos, "W": wave, "F": flow, "T": clock}, -1110, -220)
    sampler = ue.MaterialSamplerType.SAMPLERTYPE_NORMAL
    a = _sample(mat, "WindRipples", wind_normal, sampler, uv, -780, -510)
    b = _sample(mat, "Ripple", normal, sampler, detail_uv, -850, -220)
    detail = _scalar(mat, "DetailGain", 0.3, -850, -60)
    bottom = node(mat, ue.MaterialExpressionSceneDepthWithoutWater, -1420, 490, fallback_depth=10000000.0)
    depth = node(mat, ue.MaterialExpressionPixelDepth, -1420, 680)
    eye = node(mat, ue.MaterialExpressionCameraPositionWS, -1420, 820)
    calm = custom(mat, "Shelter along the actual bank",
                  "float cm=max(B-Z,0.)*abs(P.z-E.z)/max(Z,1.);\n"
                  "return lerp(.32,1.,smoothstep(8.,125.,cm));",
                  F1, {"B": bottom, "Z": depth, "P": pos, "E": eye}, -1000, 470)
    relief = custom(mat, "Wind crests over the original Forest waves",
                    "float2 s=A.xy/max(A.z,.35); float2 t=B.xy/max(B.z,.35);\n"
                    "float2 slopes=(D*s.x+float2(-D.y,D.x)*s.y)*S.z;\n"
                    "slopes+=float2(t.y,-t.x)*W.z*K*.55;\n"
                    "return normalize(float3(slopes*Bank,1.));",
                    F3, {"A": a, "B": b, "K": detail, "W": wave, "S": surface,
                         "D": direction, "Bank": calm}, -470, -430)
    prop(relief, "NORMAL")
    # A zero top-layer opacity keeps the water column visible in the single-layer model.
    prop(node(mat, ue.MaterialExpressionConstant, -430, -225, r=0.0), "OPACITY")
    prop(_scalar(mat, "Roughness", 0.29, -430, -75), "ROUGHNESS")
    prop(_scalar(mat, "Specular", 0.5, -430, 60), "SPECULAR")
    output = node(mat, ue.MaterialExpressionSingleLayerWaterMaterialOutput, -250, 390)
    wire(_vec(mat, "Scattering", (0.0001, 0.0002, 0.0001), -650, 305), output, "ScatteringCoefficients")
    wire(_vec(mat, "Absorption", (0.002, 0.002, 0.002), -650, 470), output, "AbsorptionCoefficients")
    return _save(mat)


def _sheet(mats, white, normal):
    mat = _master(mats, "M_ForestRapids")
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("translucency_lighting_mode", ue.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -1500, -310)
    clock = node(mat, ue.MaterialExpressionTime, -1500, -160)
    sampler = ue.MaterialSamplerType.SAMPLERTYPE_COLOR
    scroll = "return U*S.xy+T*V.xy;"

    def layer(key, y):
        tile = _vec(mat, key + "Tile", (1, 1, 0), -1510, y)
        velocity = _vec(mat, key + "Speed", (0, 0, 0), -1510, y + 115)
        coords = custom(mat, key + " native UV scroll", scroll, F2,
                        {"U": uv, "S": tile, "V": velocity, "T": clock}, -1170, y)
        return _sample(mat, key, white, sampler, coords, -900, y), coords

    foam, foam_uv = layer("Foam", -30)
    stream, _ = layer("Stream", 290)
    tint = _vec(mat, "Tint", (1, 1, 1), -900, -290)
    vertex = node(mat, ue.MaterialExpressionVertexColor, -920, 985)
    dirt_tint = _vec(mat, "DirtTint", (1, 1, 1), -615, 1025)
    dirt = custom(mat, "Native Illum dirt mask", "return G*lerp(1.,A,K)*(1.-V);", F1,
                  {"G": _scalar(mat, "DirtStrength", 0, -890, 535), "A": stream,
                   "K": _scalar(mat, "DirtAlphaInfluence", 0, -930, 1140), "V": vertex}, -605, 650)
    wire(stream, dirt, "A", "A")
    wire(vertex, dirt, "V", "A")
    # Illum mixes the two sampled layers first; the material diffuse tint modulates the result.
    rgb = custom(mat, "Native stream diffuse and tinted dirt", "return T*lerp(F,S*D,G);",
                 F3, {"F": foam, "T": tint, "S": stream, "D": dirt_tint, "G": dirt}, -485, -20)
    prop(rgb, "BASE_COLOR")
    opacity = _scalar(mat, "Opacity", 0.39, -900, 710)
    alpha = custom(mat, "Source foam coverage", "return A*O*step(C,A);", F1,
                   {"A": foam, "O": opacity, "C": _scalar(mat, "Cut", 0, -900, 840)}, -485, 290)
    wire(foam, alpha, "A", "A")
    prop(alpha, "OPACITY")
    rough = _scalar(mat, "Roughness", 0.35, -990, -590)
    current = ForestColonyCurrents.build(mat, foam_uv, foam, rough, normal)
    prop(current["normal"], "NORMAL")
    prop(current["roughness"], "ROUGHNESS")
    prop(current["specular"], "SPECULAR")
    return _save(mat)


def _cloud(mats, source, images, lighting):
    mat = _master(mats, "M_ForestCloudDome")
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("use_translucency_vertex_fog", False)
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    cloud = node(mat, ue.MaterialExpressionTextureSample, -920, -30, texture=images[source["image"]])
    # Forest uses the SIMPLE branch of 2017 DistanceClouds.cfxb. It tints source RGB and applies
    # the public Opacity to the source alpha. The dome's texture has intentionally uniform alpha.
    shade = _vec(mat, "CloudTint", source["tint"], -915, 135)
    bright = custom(mat, "Native cloud radiance", "return C*L;", F3, {"C": cloud, "L": shade}, -460, -25)
    opacity = _scalar(mat, "Coverage", lighting["forest_sky"]["cloud_opacity"], -915, 330)
    density = node(mat, ue.MaterialExpressionMultiply, -460, 240)
    wire(cloud, density, "A", "A")
    wire(opacity, density, "B")
    prop(bright, "EMISSIVE_COLOR")
    prop(density, "OPACITY")
    return _save(mat)


def surface_finishes(survey, images, mats, finish_instance):
    """Update only the assigned Forest water bodies and flowing sheets."""
    water = survey["water"]
    forest = water["forest"]
    records = survey["scene"]["materials"]
    normals = {f["normal"] for f in forest["flows"].values()} | {forest["wave_normal"]}
    for name in normals:
        tex = images[name]
        if tex.get_editor_property("srgb") or tex.get_editor_property("compression_settings") != ue.TextureCompressionSettings.TC_NORMALMAP:
            tex.set_editor_property("srgb", False)
            tex.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_NORMALMAP)
            if not assets.save_loaded_asset(tex, False):
                raise RuntimeError("Could not save Forest water normal " + name)
    pool = _pool(mats, images[forest["wave_normal"]], _wind_texture(mats))
    finished = {}
    for name, source in water["materials"].items():
        exposed = source["material"].startswith("materials/ocean/")
        wind_surface = (105.0, 0.25, 0.25) if exposed else (45.0, 0.075, 0.16)
        finished[name] = finish_instance("MI_" + name, pool, dict(
            Wave=_color(source["wave"]), Velocity=_color([*source["velocity"], 0]),
            WindSurface=_color(wind_surface), DetailGain=source["wave"][3],
            Roughness=source["roughness"] * (0.66 if exposed else 0.43), Specular=source["specular_ue"],
            Absorption=_color(source["absorption_cm"]), Scattering=_color(source["scattering_cm"])))
    white = assets.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    sheet = _sheet(mats, white, images[forest["wave_normal"]])
    for key, flow in forest["flows"].items():
        s = records[key]
        detail = flow.get("detail")
        finished[key] = finish_instance(key, sheet, dict(
            Foam=images[s["image"]], FoamTile=_color([*s["tile"], 0]), FoamSpeed=_color([*flow["speed"], 0]),
            Stream=images[detail["image"]] if detail else white,
            DirtTint=_color(detail["tint"] if detail else [1, 1, 1]),
            DirtStrength=detail["strength"] if detail else 0.0,
            DirtAlphaInfluence=detail["alpha_influence"] if detail else 0.0,
            StreamTile=_color([*detail["tile"], 0]) if detail else _color([1, 1, 0]),
            StreamSpeed=_color([*detail["speed"], 0]) if detail else _color([0, 0, 0]),
            Ripple=images[flow["normal"]], Tint=_color(s["tint"]), Opacity=s["opacity"], Cut=s["alpha_test"],
            Roughness=flow["roughness"], **ForestColonyCurrents.parameters(key, s, flow)))
    return finished


def water_finishes(survey, images, mats, finish_instance):
    """Build Forest's liquid surfaces, cloud dome and spray on a full map import."""
    finished = surface_finishes(survey, images, mats, finish_instance)
    lighting = survey["lighting"]
    records = survey["scene"]["materials"]
    slot = lighting["forest_sky"]["cloud_slot"]
    finished[slot] = finish_instance(slot, _cloud(mats, records[slot], images, lighting), {})
    finished.update(ForestColonySpray.finishes(survey, images, mats, finish_instance))
    return finished


def place_spray(survey, images, base, mats, spawn):
    ForestColonySpray.place(survey, base, mats, spawn)


def apply_sky(arena, survey, mats):
    lighting = survey["lighting"]
    bands = lighting["forest_sky"]["bands"]
    mat = _master(mats, "M_ForestSky")
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("is_sky", True)
    view = node(mat, ue.MaterialExpressionCameraVectorWS, -780, -15)
    lines = ["float3 d=-normalize(V); float h=degrees(asin(saturate(d.z)));",
             "float3 c=float3(%.6f,%.6f,%.6f);" % tuple(bands[0]["rgb"])]
    for last, band in zip(bands, bands[1:]):
        lines.append("c=lerp(c,float3(%.6f,%.6f,%.6f),smoothstep(%.3f,%.3f,h));"
                     % (*band["rgb"], last["degrees"], band["degrees"]))
    yaw, pitch = math.radians(lighting["sun_yaw"]), math.radians(lighting["sun_pitch"])
    sun = [-math.cos(pitch) * math.cos(yaw), -math.cos(pitch) * math.sin(yaw), -math.sin(pitch)]
    dome_sun = [c * lighting["sun_intensity"] / max(lighting["sun"]) for c in lighting["sun"]]
    # The beach probe contains no resolved disc. Use the ordinary 0.535-degree solar diameter at the
    # mission's actual light direction and leave the archived cloud dome to occlude it.
    lines += ["float s=dot(d,float3(%.8f,%.8f,%.8f));" % tuple(sun),
              "return c+float3(%.5f,%.5f,%.5f)*(.10*pow(saturate(s),310.)+smoothstep(.999978,.999996,s));"
              % tuple(dome_sun)]
    prop(custom(mat, "Morning sky from the beach probe", "\n".join(lines), F3, {"V": view}, -410, -15),
         "EMISSIVE_COLOR")
    _save(mat)
    sky = next(c for c in arena.get_components_by_class(ue.StaticMeshComponent) if c.get_name() == "CanyonSky")
    sky.set_material(0, mat)
    # The original 480-triangle cloud mesh is 10–28 km from map origin. Keep the backing sphere behind it.
    sky.set_relative_scale3d(ue.Vector(80000.0, 80000.0, 80000.0))
