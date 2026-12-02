"""Forest Colony's river, rapid and fall sheets: a moving native normal tied to the archived foam, and foam-aware reflection.

M_ForestRapids animates the foam (and the dirt stream) with the archive's own UV rate, but sampled its normal on the raw mesh UV,
so the relief stood still under moving foam. build() samples the same native normal on the foam's animated UV (same tile, same
rate, same direction, so one sample replaces the existing one) and derives roughness and reflection from the foam it sits under:

    import ForestColonyCurrents
    # in _sheet: keep `coords` (the foam layer's animated UV node) and `roughness` (the existing Roughness scalar node)
    current = ForestColonyCurrents.build(mat, coords, foam, roughness, normal)
    prop(current["normal"], "NORMAL"); prop(current["roughness"], "ROUGHNESS"); prop(current["specular"], "SPECULAR")
    # in water_finishes, beside the existing parameters of each sheet MI:
    **ForestColonyCurrents.parameters(key, records[key], flow)

Nothing here touches the foam coverage, cutout, opacity, dirt layer or tint, and no vertex alpha is invented (the exported river meshes
carry no vertex colours). Reflection and roughness follow the slot's archived material: foam is matte, and a slot the archive gives no
specular (the b and d sheets) keeps none. Falls are recognised from the surface itself (the same slot covers the flat river and the
steep fall mesh): a steep surface is treated as aerated, like foam.
"""
import unreal as ue

from ImportRangeLook import custom, node, wire

F1 = ue.CustomMaterialOutputType.CMOT_FLOAT1
F3 = ue.CustomMaterialOutputType.CMOT_FLOAT3

# The archive's specular colour (mean of its three channels) per placed sheet material, from each .mtl's Specular attribute. The 2017
# Illum shader of the b and d sheets has none, so they reflect nothing. A `specular` key on the flow record (the mean of the
# material's Specular) takes precedence if the preparation adds one. Checked against the archive by the Saved/ForestWater/Current proof.
ARCHIVED_SPECULAR = {
    "forestcolony_water_rapids": 0.12696782,
    "forestcolony_water_rapids_e": (0.05284163 + 0.11657578 + 0.20471011) / 3.0,
    "forestcolony_water_rapids_snow": (0.02072682 + 0.024397142 + 0.033374455) / 3.0,
    "forestcolony_water_rapids_b": 0.0,
    "forestcolony_water_rapids_d": 0.0,
}
# Unreal's Specular input is F0 / 0.08. The archive's colours (0.13 on the main sheet) are artist-boosted well past real water, so the
# reflection is capped at the engine's ordinary dielectric default (0.5, F0 0.04) and scaled to it.
REFLECT_SCALE, REFLECT_CAP = 1.0 / 0.16, 0.5

# The native normal's x,y arrive in -1..1 from the Normal sampler; Relief scales the slopes and the vector is renormalised.
RELIEF = "return normalize(float3(N.xy * K, max(N.z, .05)));"
# Foam coverage is the foam layer's own alpha, shaped to the visible foam. Fall is how far the surface leans from horizontal
# (0 on the flat river, about 0.6 on the fall mesh). Both push roughness toward the matte value and remove reflection.
COVER = """float foam = smoothstep(.25, .9, saturate(F));
float fall = smoothstep(.2, .6, 1. - saturate(abs(normalize(V).z)));
"""
ROUGHNESS = COVER + """float matte = max(R, W);
return saturate(lerp(lerp(R, matte, foam), matte, fall));"""
SPECULAR = COVER + "return saturate(S * (1. - foam) * (1. - .6 * fall));"


def source_stem(record):
    return record["source_material"].lower().rsplit("/", 1)[-1]


def parameters(key, record, flow):
    """Extra instance parameters for one sheet: Relief (the native normal's strength, 1 = as archived) and Reflect (Unreal Specular)."""
    if "specular" in flow:
        archived = float(flow["specular"])
    elif source_stem(record) in ARCHIVED_SPECULAR:
        archived = ARCHIVED_SPECULAR[source_stem(record)]
    else:
        raise KeyError(f"{key}: no archived specular for {record['source_material']}; add it to ARCHIVED_SPECULAR or the flow record")
    return {"Relief": 1.0, "Reflect": round(min(REFLECT_CAP, archived * REFLECT_SCALE), 4)}


def build(mat, coords, foam, roughness, normal, x=-1500, y=620):
    """Add the foam-aligned normal, roughness and reflection to the river sheet master. `coords` is the foam layer's animated UV node
    (UV * tile + time * speed), `foam` its sample node (alpha is coverage), `roughness` the existing Roughness scalar node (the
    archived clear-water roughness) and `normal` the native normal Texture2D (the default of the existing Ripple parameter)."""
    ripple = node(
        mat,
        ue.MaterialExpressionTextureSampleParameter2D,
        x,
        y,
        parameter_name="Ripple",
        texture=normal,
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_NORMAL,
    )
    wire(coords, ripple, "")
    relief = node(mat, ue.MaterialExpressionScalarParameter, x, y + 140, parameter_name="Relief", default_value=1.0)
    shaped = custom(mat, "Moving native relief on the foam's UV", RELIEF, F3, {"N": ripple, "K": relief}, x + 330, y)
    vertex = node(mat, ue.MaterialExpressionVertexNormalWS, x, y + 280)
    matte = node(mat, ue.MaterialExpressionScalarParameter, x, y + 420, parameter_name="FoamRough", default_value=0.85)
    rough = custom(
        mat,
        "Roughness from foam and fall",
        ROUGHNESS,
        F1,
        {"R": roughness, "F": foam, "W": matte, "V": vertex},
        x + 330,
        y + 280,
    )
    # Coverage is the foam sample's own alpha pin, as the existing foam opacity reads it.
    wire(foam, rough, "F", "A")
    reflect = node(mat, ue.MaterialExpressionScalarParameter, x, y + 560, parameter_name="Reflect", default_value=0.5)
    spec = custom(mat, "Reflection from foam and fall", SPECULAR, F1, {"S": reflect, "F": foam, "V": vertex}, x + 330, y + 560)
    wire(foam, spec, "F", "A")
    return dict(normal=shaped, roughness=rough, specular=spec)
