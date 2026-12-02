"""Author the October Canyon water and oil surfaces. Water only: it makes M_RetailOil, MI_Water00..02, MPC_RetailWater and the water textures, and nothing else.

Run through ImportRetailCanyon.py (-RetailPass=water, or as part of extras) after ArtSource/Canyon/retail_water_maps.py has written Saved/ClassicCanyon2017/Water.
On an existing October Canyon, -Canyon2017 -RetailPass=ripples refreshes the river, lake and oil instances. Use -RetailPass=lake for the lake alone.

The surface stays what the level surveyed: the same meshes, heights, shorelines and opaque, two-sided draw. What changes is only how its pixels are lit:
  * a wind-driven ripple normal (three layers of one seamless map, advected along a wind direction and breathed by drifting gusts), no vertex motion;
  * the sky and canyon the client's own environment probes showed, reflected with the Fresnel power and bias of the client's Water materials
    (without a reflection method a flat water shows nothing but one broad sun lobe). While Lumen reflections draw, the game sets
    MPC_RetailWater.LumenReflections (URangeWaterReflections) and they replace this captured probe; otherwise it keeps the original look;
  * depth and distance from the baked shore map: a shallow tint, soft foam at the river and lake edges and calmer water along the shore, without touching the shoreline.
"""
import json
from pathlib import Path

import unreal as ue
from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire

# The original water materials supply the colour, Fresnel power and relative reflectivity (oil > lake > river).
# Wind starts with direction in degrees from +X toward +Y and drift in metres per second.
# Ripples gives the primary tile size in metres and its strength, then the fine tile size and strength.
LOOKS = {
    "Water00": {   # cn_river_a: flow, foam crests, no environment reflection in the client -> sediment-brown, matte, busy chop, a restrained warm sky sheen
        "name": "river", "sky": "River", "tint": (1.0, .86, .70),
        "shallow": (.07, .058, .038), "foam": (.316, .298, .267), "shallow_amount": .55, "body": None,
        "wind": (28., .55, 38., .38), "ripples": (59., .15, 16.3, .12),
        "shore": (.34, .42, .9, 3.0), "reflection": (5.0, .035, .70, 20.), "sky_look": (.80, 2.6, .30), "roughness": .12},
    "Water01": {   # cn_lake_a: still, green-tinted sub-surface, weak reflection -> broad slow swell, soft sky sheen over a green-grey body
        "name": "lake", "sky": "Lake", "tint": (.92, .98, .92),
        "shallow": (.030, .046, .016), "foam": (.30, .30, .28), "shallow_amount": .5, "body": (.011, .0155, .0085),
        "wind": (28., .30, 55., .5), "ripples": (118., .14, 27.3, .055),
        "shore": (.26, .38, 1.4, 6.0), "reflection": (4.5, .06, .85, 20.), "sky_look": (.85, 1.6, .15), "roughness": .08},
    "Water02": {   # cn_sludgepit_oil_a: viscous crude, reflection scale 1.7 and the highest Fresnel bias -> dark neutral mirror, slow wide undulation
        "name": "oil", "sky": "River", "tint": (.50, .46, .42),
        "shallow": (.0025, .0022, .0016), "foam": (.02, .018, .014), "shallow_amount": 0., "body": None,
        "wind": (28., .05, 90., .10), "ripples": (157., .09, 25.3, .037),
        "shore": (.3, 0., 1.0, 2.0), "reflection": (3.9, .05, 1.0, 20.), "sky_look": (.34, .9, .82), "roughness": .035},
}
DEFAULT = LOOKS["Water00"]


def configure(tex, srgb, compression, address_x, address_y, never_stream=True):
    tex.set_editor_property("srgb", srgb)
    tex.set_editor_property("compression_settings", compression)
    tex.set_editor_property("address_x", address_x)
    tex.set_editor_property("address_y", address_y)
    tex.set_editor_property("never_stream", never_stream)
    return tex


def ripple_texture(texture):
    source = Path(__file__).resolve().parents[1] / "ArtSource/Canyon/T_CanyonLakeRipples.png"
    wrap = ue.TextureAddress.TA_WRAP
    normals = configure(texture(source, linear=True), False, ue.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP, wrap, wrap)
    # WAVE reads the XYZ normal from RGB and height from alpha. Average unresolved slopes at grazing angles.
    normals.set_editor_property("mip_gen_settings", ue.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    assets.save_loaded_asset(normals, True)
    return normals


def set_ripple_parameters(mi, look, normals):
    edit.set_material_instance_vector_parameter_value(mi, "Ripples", ue.LinearColor(*look["ripples"]))
    edit.set_material_instance_scalar_parameter_value(mi, "Roughness", look["roughness"])
    edit.set_material_instance_texture_parameter_value(mi, "Ripple normals", normals)


def refresh_ripples(mats, texture, *, lake_only=False):
    normals = ripple_texture(texture)
    slots = ("Water01",) if lake_only else LOOKS
    for slot in slots:
        mi = assets.load_asset(mats + "/MI_" + slot)
        if not isinstance(mi, ue.MaterialInstanceConstant):
            raise ValueError(f"Import the Canyon water before refreshing {slot}.")
        set_ripple_parameters(mi, LOOKS[slot], normals)
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi, False)


def water_textures(texture, folder):
    clamp, wrap = ue.TextureAddress.TA_CLAMP, ue.TextureAddress.TA_WRAP
    out = {}
    shore = texture(folder / "T_RetailWaterShore.png", linear=True)
    out["Shore"] = configure(shore, False, ue.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP, clamp, clamp)
    for name in ("River", "Lake", "Oil"):
        sky = texture(folder / f"T_RetailWaterSky{name}.png")
        out["Sky" + name] = configure(sky, True, ue.TextureCompressionSettings.TC_DEFAULT, wrap, clamp)
    for tex in out.values():
        assets.save_loaded_asset(tex, False)
    out["Normal"] = ripple_texture(texture)
    return out


def vec(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=ue.LinearColor(*value))


def vec4(mat, name, value, x, y):
    """A four-value parameter: a vector parameter's own pin is RGB, so its alpha is appended to make a float4."""
    param = vec(mat, name, value, x, y)
    joined = node(mat, ue.MaterialExpressionAppendVector, x + 220, y)
    wire(param, joined, "A")
    wire(param, joined, "B", "A")
    return joined


def scalar(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value)


def tex_object(mat, name, texture, sampler, x, y):
    return node(mat, ue.MaterialExpressionTextureObjectParameter, x, y, parameter_name=name, texture=texture, sampler_type=sampler)


WAVE = """
float2 m = P.xy * 0.01;
float spd = Wind.y;
float a0 = radians(Wind.x);
float2 w0 = float2(cos(a0), sin(a0));
float2 w1 = float2(cos(a0 + 0.31), sin(a0 + 0.31));
float2 w2 = float2(cos(a0 - 0.52), sin(a0 - 0.52));
float L0 = max(Ripples.x, 0.05);
float L1 = L0 * 0.38;
float L2 = max(Ripples.z, 0.05);
float2 uv0 = (m - w0 * spd * T) / L0;
float2 rm = float2(0.8 * m.x - 0.6 * m.y, 0.6 * m.x + 0.8 * m.y);
float2 uv1 = (rm - w1 * spd * 1.7 * T) / L1 + float2(0.19, 0.53);
float2 uv2 = (m - w2 * spd * 2.6 * T) / L2 + float2(0.37, 0.71);
float4 s0 = Texture2DSample(NormalTex, NormalTexSampler, uv0);
float4 s1 = Texture2DSample(NormalTex, NormalTexSampler, uv1);
float4 s2 = Texture2DSample(NormalTex, NormalTexSampler, uv2);
float3 n0 = float3(s0.xy * 2.0 - 1.0, max(s0.z * 2.0 - 1.0, 0.25));
float3 n1 = float3(s1.xy * 2.0 - 1.0, max(s1.z * 2.0 - 1.0, 0.25));
float3 n2 = float3(s2.xy * 2.0 - 1.0, max(s2.z * 2.0 - 1.0, 0.25));
float2 sl0 = n0.xy / n0.z;
float2 sl1 = n1.xy / n1.z;
float2 sl1w = float2(0.8 * sl1.x + 0.6 * sl1.y, -0.6 * sl1.x + 0.8 * sl1.y);
float2 sl2 = n2.xy / n2.z;
float gl = max(Wind.z, 1.0);
float2 q1 = m / gl - w0 * spd * 0.12 * T / gl;
float2 i1 = floor(q1); float2 f1 = frac(q1); float2 u1 = f1 * f1 * (3.0 - 2.0 * f1);
float a1 = frac(sin(dot(i1, float2(127.1, 311.7))) * 43758.5453);
float b1 = frac(sin(dot(i1 + float2(1, 0), float2(127.1, 311.7))) * 43758.5453);
float c1 = frac(sin(dot(i1 + float2(0, 1), float2(127.1, 311.7))) * 43758.5453);
float d1 = frac(sin(dot(i1 + float2(1, 1), float2(127.1, 311.7))) * 43758.5453);
float g1 = lerp(lerp(a1, b1, u1.x), lerp(c1, d1, u1.x), u1.y);
float2 q2 = q1 * 2.7 + float2(5.2, 1.3);
float2 i2 = floor(q2); float2 f2 = frac(q2); float2 u2 = f2 * f2 * (3.0 - 2.0 * f2);
float a2 = frac(sin(dot(i2, float2(127.1, 311.7))) * 43758.5453);
float b2 = frac(sin(dot(i2 + float2(1, 0), float2(127.1, 311.7))) * 43758.5453);
float c2 = frac(sin(dot(i2 + float2(0, 1), float2(127.1, 311.7))) * 43758.5453);
float d2 = frac(sin(dot(i2 + float2(1, 1), float2(127.1, 311.7))) * 43758.5453);
float g2 = lerp(lerp(a2, b2, u2.x), lerp(c2, d2, u2.x), u2.y);
float gust = 0.65 * g1 + 0.35 * g2;
float gmod = 1.0 + Wind.w * (2.0 * gust - 1.0);
float2 suv = (m - ShoreFrame.xy) / ShoreFrame.zw;
float4 sh = Texture2DSample(ShoreTex, ShoreTexSampler, suv);
float known = step(0.0, suv.x) * step(suv.x, 1.0) * step(0.0, suv.y) * step(suv.y, 1.0) * step(0.5, sh.b);
float depthM = lerp(4.0, sh.r * 4.0, known);
float shoreM = lerp(48.0, sh.g * 48.0, known);
float calm = lerp(0.3, 1.0, smoothstep(0.0, max(Shore.w, 0.1), shoreM));
float2 sl = (Ripples.y * sl0 + Ripples.y * 0.7 * sl1w + Ripples.w * sl2) * gmod * calm;
float3 n = normalize(float3(sl, 1.0));
float edge = smoothstep(0.0, 0.16, depthM);
float band = edge * (1.0 - smoothstep(0.16, max(Shore.x, 0.2), depthM));
float reach = 1.0 - smoothstep(1.5, 4.5, shoreM);
float shimmer = sin(6.2831853 * (T * 0.11 + s2.a * 3.0));
float breakup = smoothstep(0.42, 0.82, 0.38 * s0.a + 0.30 * s1.a + 0.32 * gust + 0.10 * shimmer);
float foam = Shore.y * band * reach * breakup * (0.6 + 0.8 * gust);
return float4(n.xy, saturate(foam), depthM);
"""

BODY = """
float depthM = A.w;
float shallow = saturate(exp(-depthM / max(Shore.z, 0.05)) * ShallowAmount);
float3 col = lerp(Pool, Shallow, shallow);
col = lerp(col, Foam, saturate(A.z));
float slope = length(A.xy);
float r = lerp(Rough, Rough * 1.8 + 0.07, saturate(slope * 2.6));
r = lerp(r, 0.55, saturate(A.z));
return float4(col, clamp(r, 0.03, 0.9));
"""

SHEEN = """
float3 n = normalize(float3(A.x, A.y, sqrt(max(1e-3, 1.0 - dot(A.xy, A.xy)))));
float3 v = normalize(V);
float ndv = saturate(dot(n, v));
float fres = Refl.y + (1.0 - Refl.y) * pow(1.0 - ndv, Refl.x);
float3 r = 2.0 * dot(n, v) * n - v;
r.z = abs(r.z);
float ang = radians(Refl.w);
float cs = cos(ang);
float sn = sin(ang);
float3 rr = normalize(float3(cs * r.x - sn * r.y, sn * r.x + cs * r.y, r.z));
float u = atan2(rr.y, rr.x) * 0.15915494 + 0.5;
float vv = 0.5 - asin(clamp(rr.z, -1.0, 1.0)) * 0.31830989;
float3 sky = Texture2DSampleLevel(SkyTex, SkyTexSampler, float2(u, vv), SkyLook.y).rgb;
sky = lerp(sky, dot(sky, float3(0.299, 0.587, 0.114)).xxx, SkyLook.z);
return sky * Tint * SkyLook.x * fres * Refl.z * (1.0 - saturate(A.z * 1.3)) * Probe;
"""


def reflection_collection(mats):
    """MPC_RetailWater.LumenReflections: URangeWaterReflections sets it to 1 while Lumen reflections draw. It defaults
    to 0, so the captured probe stays wherever the game does not set it."""
    mpc = asset(mats, "MPC_RetailWater", ue.MaterialParameterCollection, ue.MaterialParameterCollectionFactoryNew())
    params = list(mpc.get_editor_property("scalar_parameters"))
    if not any(str(p.get_editor_property("parameter_name")) == "LumenReflections" for p in params):
        param = ue.CollectionScalarParameter()
        param.set_editor_property("parameter_name", "LumenReflections")
        param.set_editor_property("default_value", 0.)
        mpc.set_editor_property("scalar_parameters", params + [param])
        assets.save_loaded_asset(mpc, False)
    return mpc


def probe_weight(mat, collection, x, y):
    """1 keeps the captured probe; 0 leaves the water's reflections to Lumen while Lumen reflections draw."""
    lumen = node(mat, ue.MaterialExpressionCollectionParameter, x, y, collection=collection, parameter_name="LumenReflections")
    kept = node(mat, ue.MaterialExpressionOneMinus, x + 260, y)
    wire(lumen, kept, "")
    return kept


def build_master(mats, textures, shore_frame):
    mat = asset(mats, "M_RetailOil", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("tangent_space_normal", False)
    d = DEFAULT
    linear = ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    color = ue.MaterialSamplerType.SAMPLERTYPE_COLOR
    pos = node(mat, ue.MaterialExpressionWorldPosition, -1700, 0)
    time = node(mat, ue.MaterialExpressionTime, -1700, 120)
    cam = node(mat, getattr(ue, "MaterialExpressionCameraVectorWS", None) or ue.MaterialExpressionCameraVector, -1700, 240)
    wind = vec4(mat, "Wind", (*d["wind"],), -1700, 360)
    ripples = vec4(mat, "Ripples", (*d["ripples"],), -1700, 480)
    frame = vec4(mat, "Shore frame", shore_frame, -1700, 600)
    shore = vec4(mat, "Shore response", (*d["shore"],), -1700, 720)
    normal_tex = tex_object(mat, "Ripple normals", textures["Normal"], linear, -1700, 840)
    shore_tex = tex_object(mat, "Shore map", textures["Shore"], linear, -1700, 960)
    sky_tex = tex_object(mat, "Sky", textures["SkyRiver"], color, -1700, 1080)
    refl = vec4(mat, "Reflection", (*d["reflection"],), -1700, 1200)
    look = vec4(mat, "Sky look", (*d["sky_look"], 0), -1700, 1320)
    tint = vec(mat, "Sky tint", (*d["tint"],), -1100, 1080)
    pool = vec(mat, "Pool color", (.006, .009, .011), -1100, 1200)
    shallow = vec(mat, "Shallow color", (*d["shallow"],), -1100, 1320)
    foam = vec(mat, "Foam color", (*d["foam"],), -1100, 1440)
    rough = scalar(mat, "Roughness", d["roughness"], -1100, 1560)
    amount = scalar(mat, "Shallow amount", d["shallow_amount"], -1100, 1680)
    specular = scalar(mat, "Specular", .5, -1100, 1800)

    wave = custom(mat, "Wind ripples, gusts and shore response", WAVE, ue.CustomMaterialOutputType.CMOT_FLOAT4,
                  {"P": pos, "T": time, "Wind": wind, "Ripples": ripples, "ShoreFrame": frame, "Shore": shore, "NormalTex": normal_tex, "ShoreTex": shore_tex}, -700, 400)
    body = custom(mat, "Water colour and roughness", BODY, ue.CustomMaterialOutputType.CMOT_FLOAT4,
                  {"A": wave, "Pool": pool, "Shallow": shallow, "Foam": foam, "Shore": shore, "ShallowAmount": amount, "Rough": rough}, -300, 400)
    probe = probe_weight(mat, reflection_collection(mats), -1400, 1900)
    sheen = custom(mat, "Sky reflection", SHEEN, ue.CustomMaterialOutputType.CMOT_FLOAT3,
                   {"A": wave, "V": cam, "Refl": refl, "SkyLook": look, "Tint": tint, "SkyTex": sky_tex, "Probe": probe}, -300, 800)
    normal = custom(mat, "World normal", "return float3(A.x, A.y, sqrt(max(1e-3, 1.0 - dot(A.xy, A.xy))));", ue.CustomMaterialOutputType.CMOT_FLOAT3,
                    {"A": wave}, -300, 0)
    mask_rgb = node(mat, ue.MaterialExpressionComponentMask, 0, 300, r=True, g=True, b=True, a=False)
    mask_a = node(mat, ue.MaterialExpressionComponentMask, 0, 420, r=False, g=False, b=False, a=True)
    wire(body, mask_rgb, "")
    wire(body, mask_a, "")
    prop(mask_rgb, "BASE_COLOR")
    prop(mask_a, "ROUGHNESS")
    prop(specular, "SPECULAR")
    prop(sheen, "EMISSIVE_COLOR")
    prop(normal, "NORMAL")
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    return mat


def legacy_oil(mats, classic, specs):
    """The flat material the importer made before the water maps existed. Kept for the retail port, which has no baked water inputs."""
    mat = asset(mats, "M_RetailOil", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("two_sided", True)
    prop(vec(mat, "Pool color", (.006, .009, .011), -260, 0), "BASE_COLOR")
    prop(scalar(mat, "Roughness", .18, -260, 90), "ROUGHNESS")
    prop(scalar(mat, "Specular", .5, -260, 180), "SPECULAR")
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    materials = {"Pool": mat}
    if classic:
        for slot, spec in specs.items():
            mi = asset(mats, "MI_" + slot, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
            edit.set_material_instance_parent(mi, mat)
            edit.set_material_instance_vector_parameter_value(mi, "Pool color", ue.LinearColor(*spec["color"], 1))
            # Convert the original specular exponent to the roughness of a microfacet surface.
            edit.set_material_instance_scalar_parameter_value(mi, "Roughness", (2 / (spec["shininess"] + 2)) ** .25)
            edit.set_material_instance_scalar_parameter_value(mi, "Specular", min(1, max(spec["specular"]) / .08))
            edit.update_material_instance(mi)
            assets.save_loaded_asset(mi, False)
            materials[slot] = mi
    return materials


def author_water(mats, input_root, texture, classic, specs):
    """specs: WaterMaterials.json (slot -> colour, specular, shininess) in classic mode. Returns {slot: material} for the surface mesh."""
    water = Path(input_root) / "Water"
    if not classic or not (water / "Water.json").is_file():
        return legacy_oil(mats, classic, specs)
    info = json.loads((water / "Water.json").read_text())["shore"]
    x0, z0 = info["origin_gltf_m"]
    nx, ny = info["size_px"]
    res = info["metres_per_pixel"]
    textures = water_textures(texture, water)
    master = build_master(mats, textures, (x0, z0, nx * res, ny * res))
    materials = {"Pool": master}
    if classic:
        for slot, spec in specs.items():
            look = LOOKS.get(slot, DEFAULT)
            mi = asset(mats, "MI_" + slot, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
            edit.set_material_instance_parent(mi, master)
            v, s = edit.set_material_instance_vector_parameter_value, edit.set_material_instance_scalar_parameter_value
            v(mi, "Pool color", ue.LinearColor(*(look["body"] or spec["color"]), 1))
            v(mi, "Shallow color", ue.LinearColor(*look["shallow"], 1))
            v(mi, "Foam color", ue.LinearColor(*look["foam"], 1))
            v(mi, "Wind", ue.LinearColor(*look["wind"]))
            set_ripple_parameters(mi, look, textures["Normal"])
            v(mi, "Shore response", ue.LinearColor(*look["shore"]))
            v(mi, "Reflection", ue.LinearColor(*look["reflection"]))
            v(mi, "Sky look", ue.LinearColor(*look["sky_look"], 0))
            v(mi, "Sky tint", ue.LinearColor(*look["tint"], 1))
            s(mi, "Shallow amount", look["shallow_amount"])
            edit.set_material_instance_texture_parameter_value(mi, "Sky", textures["Sky" + look["sky"]])
            edit.update_material_instance(mi)
            assets.save_loaded_asset(mi, False)
            materials[slot] = mi
    return materials
