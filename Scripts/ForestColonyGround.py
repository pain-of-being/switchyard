"""Give the Forest Colony ground its scan relief and roughness: the Unreal side of ArtSource/Maps/forest_ground.py.

Scripts/Import2017Map.py calls this from finishes(), after the generic MI_GroundNN instances exist and the prepared textures are imported:

    import ForestColonyGround
    ...
    if ForestColonyGround.applies(survey, INPUT):
        result.update(ForestColonyGround.finish_layers(survey, INPUT, images, MATS))

It builds M_ForestGround, moves the same seven MI_GroundNN instances onto it and returns them by slot, so the terrain meshes, their
slot names and their collision are untouched. The colour is the generic ground colour unchanged (macro cover times the layer's own
diffuse grain over its mean); the layer assignments, wet soil and bioluminescent sand stay what prepare.py wrote. The master is
marked used with Nanite for the native terrain tiles.

Relief and roughness come from one packed map per surface set (R,G tangent normal, DirectX green down; B final roughness),
projected along the world axes in metres at the size the scan was photographed, so a metre of sand is a metre of sand. Shading
quality picks the path: Low keeps the vertex normal and one roughness, Medium samples the face the surface leans toward, High and
Epic blend all three projections. Relief fades with distance to the mean roughness, so far ground does not shimmer.
"""
import json
from pathlib import Path
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, wire

WORLD = "ForestColony2017"
MASTER = "M_ForestGround"

# Colour: the generic ground colour. The detail grain is projected along the dominant axis of the vertex normal in the client's own
# coordinates (the importer's generic master reads the face normal from screen derivatives, which a Nanite pixel shader cannot give).
COORDS = (
    "float3 p=P*.01+float3(%f,%f,%f); float3 a=abs(N);"
    " return (a.z>=max(a.x,a.y)?p.yx:(a.x>=a.y?p.yz:p.xz))*S.xy;"
)
COLOUR = "return saturate(C*clamp(D/max(M,float3(.007,.007,.007)),.45,1.85));"

# Scan projections, in metres. Each leaves the texture's u and v running along the named world axes (v is world down on a wall, so a
# photographed wall stands upright); S.xy is tiles per metre.
UV_TOP = "float3 q=P*.01; return float2(q.y,q.x)*S.xy;"
UV_X = "float3 q=P*.01; return float2(q.y,-q.z)*S.xy;"
UV_Y = "float3 q=P*.01; return float2(q.x,-q.z)*S.xy;"
UV_DOMINANT = (
    "float3 q=P*.01; float3 a=abs(N);"
    " return (a.z>=max(a.x,a.y)?float2(q.y,q.x):(a.x>=a.y?float2(q.y,-q.z):float2(q.x,-q.z)))*S.xy;"
)

# A tangent normal (x along u, y along v, both as the DirectX map stores them) bends the surface normal along the world directions
# that u and v run. Relief and the scan's roughness fade to the layer's mean roughness between F.x and F.y metres from the eye.
BLEND_TRIPLANAR = """float3 n = normalize(N);
float3 w = pow(abs(n), 6.);
w /= w.x + w.y + w.z;
float2 a = A.rg * 2. - 1.;
float2 b = B.rg * 2. - 1.;
float2 c = C.rg * 2. - 1.;
float3 bend = w.x * float3(0., a.x, -a.y) + w.y * float3(b.x, 0., -b.y) + w.z * float3(c.y, c.x, 0.);
float reach = 1. - smoothstep(F.x, F.y, length(P - E) * .01);
bend *= K.z * reach;
ScanRoughness = lerp(R, dot(w, float3(A.b, B.b, C.b)), reach);
return normalize(n + bend - n * dot(n, bend));"""

BLEND_SINGLE = """float3 n = normalize(N);
float3 a = abs(n);
float2 g = A.rg * 2. - 1.;
float3 bend = a.z >= max(a.x, a.y) ? float3(g.y, g.x, 0.) : (a.x >= a.y ? float3(0., g.x, -g.y) : float3(g.x, 0., -g.y));
float reach = 1. - smoothstep(F.x, F.y, length(P - E) * .01);
bend *= K.z * reach;
ScanRoughness = lerp(R, A.b, reach);
return normalize(n + bend - n * dot(n, bend));"""


def applies(survey, input_dir):
    """True for the prepared Forest Colony world that carries a ground finish manifest."""
    return survey.get("world") == WORLD and (Path(input_dir) / "ForestGround.json").is_file()


def srgb_to_linear(values):
    return [((v + 0.055) / 1.055) ** 2.4 if v > 0.04045 else v / 12.92 for v in values]


def read_manifest(survey, input_dir):
    manifest = json.loads((Path(input_dir) / "ForestGround.json").read_text())
    layers = survey["ground"]["layers"]
    if manifest.get("schema") != 1 or manifest.get("world") != WORLD:
        raise ValueError("ForestGround.json is not a Forest Colony ground manifest this script reads")
    if set(manifest["layers"]) != set(layers) or any(manifest["layers"][k]["material"] != v["material"] for k, v in layers.items()):
        raise ValueError("ForestGround.json was prepared for different terrain layers than Survey.json describes")
    return manifest


def scan_textures(manifest, images):
    """The packed relief maps as linear data: R,G the normal, B the roughness, none of it colour."""
    result = {}
    for name, info in manifest["textures"].items():
        texture = images.get(name)
        if not isinstance(texture, ue.Texture2D):
            raise RuntimeError(f"{name} was not imported; run ArtSource/Maps/forest_ground.py on the prepared folder first")
        changed = False
        for key, value in (
            ("srgb", False),
            ("compression_settings", ue.TextureCompressionSettings.TC_BC7),
            ("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD),
            ("flip_green_channel", False),
        ):
            if texture.get_editor_property(key) != value:
                texture.set_editor_property(key, value)
                changed = True
        if changed and not assets.save_loaded_asset(texture, False):
            raise RuntimeError("Failed to save " + texture.get_path_name())
        result[name] = texture
    return result


def vector(mat, name, values, x, y):
    return node(mat, ue.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=ue.LinearColor(*values))


def scan_sample(mat, name, uv, texture, x, y):
    sample = node(
        mat,
        ue.MaterialExpressionTextureSampleParameter2D,
        x,
        y,
        parameter_name=name,
        texture=texture,
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR,
    )
    wire(uv, sample, "")
    return sample


def connect_main(src, dst, port):
    """Wire a blend node's main result. A custom node with extra outputs names its first one, so try that name before the bare one."""
    for output in ("return", ""):
        if edit.connect_material_expressions(src, output, dst, port):
            return
    raise RuntimeError(f"Unable to connect {src.get_name()} to {dst.get_name()} {port}")


def roughness_output(expr):
    """Give a blend node its second result next to the normal it returns."""
    pin = ue.CustomOutput()
    pin.set_editor_property("output_name", "ScanRoughness")
    pin.set_editor_property("output_type", ue.CustomMaterialOutputType.CMOT_FLOAT1)
    expr.set_editor_property("additional_outputs", [pin])


def build_master(survey, mats_path, cover, default_scan):
    """M_ForestGround: generic ground colour plus tiered scan relief and roughness."""
    float1, float2, float3 = (
        ue.CustomMaterialOutputType.CMOT_FLOAT1,
        ue.CustomMaterialOutputType.CMOT_FLOAT2,
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
    )
    white = assets.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    mat = asset(mats_path, MASTER, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    # The terrain tiles are Nanite meshes: the master must be compiled for Nanite, and the relief normal is written in world space.
    mat.set_editor_property("used_with_nanite", True)
    if not mat.get_editor_property("used_with_nanite"):
        edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_NANITE)
    mat.set_editor_property("tangent_space_normal", False)

    world = node(mat, ue.MaterialExpressionWorldPosition, -1500, -200)
    normal = node(mat, ue.MaterialExpressionVertexNormalWS, -1500, -60)
    eye = node(mat, ue.MaterialExpressionCameraPositionWS, -1500, 80)

    # Colour, as the generic ground master.
    ox, oy, oz = survey["origin_m"]
    ratio = vector(mat, "Repeat", (1.0, 1.0, 0.0, 1.0), -1500, 220)
    uv = custom(mat, "Source detail coordinates", COORDS % (oy, ox, oz), float2, {"P": world, "S": ratio, "N": normal}, -1200, 110)
    cover_sample = node(mat, ue.MaterialExpressionTextureSample, -900, -120, texture=cover)
    detail = node(mat, ue.MaterialExpressionTextureSampleParameter2D, -900, 100, parameter_name="Detail", texture=white)
    wire(uv, detail, "")
    mean = vector(mat, "Mean", (0.25, 0.25, 0.25, 1.0), -900, 330)
    colour = custom(
        mat, "Native cover and surface grain", COLOUR, float3, {"C": cover_sample, "D": detail, "M": mean}, -560, 60
    )
    prop(colour, "BASE_COLOR")

    # Relief and roughness. K = (tiles per metre u, v, relief strength), F = (fade start, fade end) in metres.
    scale = vector(mat, "ScanScale", (0.05, 0.05, 1.0, 0.0), -1500, 560)
    fade = vector(mat, "Fade", (60.0, 500.0, 0.0, 0.0), -1500, 700)
    mean_roughness = node(mat, ue.MaterialExpressionScalarParameter, -1500, 840, parameter_name="RoughMean", default_value=0.88)
    shared = {"P": world, "N": normal, "E": eye, "K": scale, "F": fade, "R": mean_roughness}

    sides = [
        custom(mat, "Scan coordinates, wall facing x", UV_X, float2, {"P": world, "S": scale}, -1200, 900),
        custom(mat, "Scan coordinates, wall facing y", UV_Y, float2, {"P": world, "S": scale}, -1200, 1020),
        custom(mat, "Scan coordinates, ground", UV_TOP, float2, {"P": world, "S": scale}, -1200, 1140),
    ]
    maps = [scan_sample(mat, "Scan", c, default_scan, -900, 900 + 120 * i) for i, c in enumerate(sides)]
    triplanar = custom(
        mat, "Scan relief, three projections", BLEND_TRIPLANAR, float3, {**shared, "A": maps[0], "B": maps[1], "C": maps[2]}, -560, 1000
    )
    roughness_output(triplanar)

    dominant = custom(mat, "Scan coordinates, facing projection", UV_DOMINANT, float2, {"P": world, "N": normal, "S": scale}, -1200, 1300)
    single_map = scan_sample(mat, "Scan", dominant, default_scan, -900, 1300)
    single = custom(mat, "Scan relief, facing projection", BLEND_SINGLE, float3, {**shared, "A": single_map}, -560, 1300)
    roughness_output(single)

    # Shading quality: Low sheds the relief, Medium reads one projection, High and Epic blend three.
    bent = node(mat, ue.MaterialExpressionQualitySwitch, -200, 1000)
    connect_main(triplanar, bent, "Default")
    wire(normal, bent, "Low")
    connect_main(single, bent, "Medium")
    rough = node(mat, ue.MaterialExpressionQualitySwitch, -200, 1200)
    wire(triplanar, rough, "Default", "ScanRoughness")
    wire(mean_roughness, rough, "Low")
    wire(single, rough, "Medium", "ScanRoughness")
    prop(bent, "NORMAL")
    prop(rough, "ROUGHNESS")

    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Failed to save " + MASTER)
    return mat


def finish_layers(survey, input_dir, images, mats_path):
    """Build M_ForestGround and put the seven MI_GroundNN instances on it. Returns {"Ground00": instance, ...} by slot."""
    manifest = read_manifest(survey, input_dir)
    scans = scan_textures(manifest, images)
    master = build_master(survey, mats_path, images["T_Cover"], scans[manifest["layers"]["Ground00"]["texture"]])
    white = assets.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    result, lines = {}, []
    for slot, layer in survey["ground"]["layers"].items():
        finish = manifest["layers"][slot]
        mi = asset(mats_path, "MI_" + slot, ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(mi, master)
        edit.set_material_instance_texture_parameter_value(mi, "Detail", images.get(layer["image"], white))
        edit.set_material_instance_vector_parameter_value(mi, "Repeat", ue.LinearColor(*layer["tile"], 0.0, 1.0))
        edit.set_material_instance_vector_parameter_value(mi, "Mean", ue.LinearColor(*srgb_to_linear(layer["mean_srgb"][:3]), 1.0))
        edit.set_material_instance_texture_parameter_value(mi, "Scan", scans[finish["texture"]])
        edit.set_material_instance_vector_parameter_value(
            mi, "ScanScale", ue.LinearColor(1.0 / finish["metres"][0], 1.0 / finish["metres"][1], finish["strength"], 0.0)
        )
        edit.set_material_instance_vector_parameter_value(mi, "Fade", ue.LinearColor(finish["fade_m"][0], finish["fade_m"][1], 0.0, 0.0))
        edit.set_material_instance_scalar_parameter_value(mi, "RoughMean", finish["rough_mean"])
        edit.update_material_instance(mi)
        if not assets.save_loaded_asset(mi, False):
            raise RuntimeError("Failed to save " + mi.get_path_name())
        result[slot] = mi
        lines.append(f"{slot} {finish['set']} {finish['source']} {finish['metres'][0]:g} m strength {finish['strength']:g}")
    ue.log("Forest Colony ground finished | " + " | ".join(lines))
    return result
