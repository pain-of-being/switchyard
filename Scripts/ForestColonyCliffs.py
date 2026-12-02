"""Give the Forest Colony cliff scenery its physical relief and roughness: the Unreal side of ArtSource/Maps/forest_cliffs.py.

Scripts/Import2017Map.py calls this once the generic scenery instances exist and the prepared textures are imported:

    import ForestColonyCliffs
    ...
    ForestColonyCliffs.apply(INPUT, images, MATS, materials, finish_instance)

It builds M_ForestCliff (dry, wet and boulder rock) and M_ForestCliffMoss, then moves the four existing MIs named in
ForestCliffs.json["slots"] onto them with finish_instance(), replacing the entries of `materials` in place. The meshes keep their
slots, so geometry and collision are untouched.

Colour is the generic scenery colour unchanged (diffuse times tint, with the painted moss and wet darkening already in the
diffuse). The moss slot blends the client's moss layer over up-facing surfaces, as its BLENDALONGZ shader flag does. Relief is two
sources added to the vertex normal in world space: the client's own bump map through the mesh UVs (it lines up with the diffuse's
cracks), and a CC0 cliff scan projected along the world axes in metres at its photographed size, so its scale is real whatever the
instance scale. Roughness is centred on the client's shininess for the slot, varied by the face's own gloss (the diffuse alpha, which
must survive import) and by the scan; relief and variation fade to the mean with distance.

Shading quality picks the path: Low keeps the vertex normal and only the gloss roughness, Medium adds both reliefs with the scan on
the face the surface leans toward, High and Epic blend all three scan projections.
"""
import json
from pathlib import Path
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, wire

WORLD = "ForestColony2017"
RECIPE = 1

# Vector parameters reach custom code as float3 (their main pin is RGB); the ones that read .w are joined with their A pin first.
# Scan projections in metres. Each leaves the texture's u and v running along the named world axes (v is world down on a wall, so a
# photographed cliff stands upright); S.xy is tiles per metre.
UV_TOP = "float3 q=P*.01; return float2(q.y,q.x)*S.xy;"
UV_X = "float3 q=P*.01; return float2(q.y,-q.z)*S.xy;"
UV_Y = "float3 q=P*.01; return float2(q.x,-q.z)*S.xy;"
UV_DOMINANT = (
    "float3 q=P*.01; float3 a=abs(N);"
    " return (a.z>=max(a.x,a.y)?float2(q.y,q.x):(a.x>=a.y?float2(q.y,-q.z):float2(q.x,-q.z)))*S.xy;"
)
TILING = "return U*S.xy;"
MOSS_TILING = "return U*K.w;"
COLOUR = "return I*T;"
# The moss layer where the surface looks up: the donor's blend factor and falloff as saturate(pow(up, falloff) * factor) * amount.
COLOUR_MOSS = """float cover = saturate(pow(saturate(normalize(N).z), K.x) * K.y) * K.z;
return lerp(I * T, M, cover);"""

# The client's bump map through the mesh UVs. The face has no tangents, so the frame comes from screen derivatives of the world
# position and the UV (a cotangent frame); a DirectX tangent normal's x runs along u and its y along v, so it bends the normal along
# the world directions those run. The frame's T and B are the reciprocal basis scaled by the sign of the screen orientation
# (dot(n, dp1 x dp2): negative with D3D's downward ddy, positive if an API flips it), so `side` makes the bend the true tilt of the
# bumped surface for plain and mirrored UVs alike; checked numerically against height-displaced patches (cosine 1.0000 both ways).
FRAME = """float3 n = normalize(N);
float3 dp1 = ddx(P), dp2 = ddy(P);
float2 du1 = ddx(U), du2 = ddy(U);
float3 r2 = cross(dp2, n), r1 = cross(n, dp1);
float3 tu = r2 * du1.x + r1 * du2.x;
float3 tv = r2 * du1.y + r1 * du2.y;
float inv = rsqrt(max(max(dot(tu, tu), dot(tv, tv)), 1e-20));
float2 st = D.rg * 2. - 1.;
float reach = 1. - smoothstep(F.x, F.y, length(P - E) * .01);
float side = dot(n, cross(dp1, dp2)) >= 0. ? 1. : -1.;
float3 bend = side * K.w * reach * inv * (st.x * tu + st.y * tv);
"""
SCAN_THREE = """float3 w = pow(abs(n), 6.);
w /= w.x + w.y + w.z;
float2 a = SA.rg * 2. - 1.;
float2 b = SB.rg * 2. - 1.;
float2 c = SC.rg * 2. - 1.;
bend += K.z * reach * (w.x * float3(0., a.x, -a.y) + w.y * float3(b.x, 0., -b.y) + w.z * float3(c.y, c.x, 0.));
float deviation = dot(w, float3(SA.b, SB.b, SC.b)) - .5;
"""
SCAN_ONE = """float3 q = abs(n);
float2 a = SA.rg * 2. - 1.;
bend += K.z * reach * (q.z >= q.x && q.z >= q.y ? float3(a.y, a.x, 0.) : (q.x >= q.y ? float3(0., a.x, -a.y) : float3(a.x, 0., -a.y)));
float deviation = SA.b - .5;
"""
# Roughness: the slot's own centre, its gloss below or above the face's mean, the scan's variation; all fade to the centre.
ROUGHNESS = """float rough = lerp(S.x, S.x + (S.z - G) * S.y + deviation * S.w, reach);
"""
ROUGHNESS_LOW = """float rough = S.x + (S.z - G) * S.y;
"""
MOSS_COVER = """float cover = saturate(pow(saturate(n.z), Z.x) * Z.y) * Z.z;
rough = lerp(rough, saturate(.95 - .4 * MG), cover);
bend *= 1. - .5 * cover;
"""
MOSS_COVER_LOW = """float cover = saturate(pow(saturate(n.z), Z.x) * Z.y) * Z.z;
rough = lerp(rough, saturate(.95 - .4 * MG), cover);
"""
FINISH = """ScanRoughness = saturate(rough);
return normalize(n + bend - n * dot(n, bend));"""


def blend_code(scan, moss):
    """Normal (main output) and roughness (ScanRoughness) with the scan on three projections ('three') or one ('one')."""
    body = FRAME + (SCAN_THREE if scan == "three" else SCAN_ONE) + ROUGHNESS
    if moss:
        body += MOSS_COVER
    return body + FINISH


def low_code(moss):
    """Roughness alone, for the Low shading quality."""
    body = "float3 n = normalize(N);\n" + ROUGHNESS_LOW
    if moss:
        body += MOSS_COVER_LOW
    return body + "return saturate(rough);"


def applies(survey, input_dir):
    return survey.get("world") == WORLD and (Path(input_dir) / "ForestCliffs.json").is_file()


def vector(mat, name, values, x, y):
    return node(mat, ue.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=ue.LinearColor(*values))


def four(mat, param, x, y):
    """A vector parameter's main pin is RGB only: append its separate A pin so custom code can read all four components."""
    join = node(mat, ue.MaterialExpressionAppendVector, x, y)
    wire(param, join, "A")
    wire(param, join, "B", "A")
    return join


def sample(mat, name, uv, texture, kind, x, y):
    result = node(
        mat, ue.MaterialExpressionTextureSampleParameter2D, x, y, parameter_name=name, texture=texture, sampler_type=kind
    )
    wire(uv, result, "")
    return result


def connect_main(src, dst, port):
    """Wire a blend node's main result. A custom node with extra outputs names its first one, so try the likely names."""
    for output in ("return", "", "Output", "Return"):
        if edit.connect_material_expressions(src, output, dst, port):
            return
    raise RuntimeError(f"Unable to connect {src.get_name()} to {dst.get_name()} {port}")


def roughness_output(expr):
    pin = ue.CustomOutput()
    pin.set_editor_property("output_name", "ScanRoughness")
    pin.set_editor_property("output_type", ue.CustomMaterialOutputType.CMOT_FLOAT1)
    expr.set_editor_property("additional_outputs", [pin])


def build_master(mats_path, name, moss, defaults):
    """One cliff master. `defaults` holds the imported strata, rock (and moss) textures used as parameter defaults."""
    float1, float2, float3 = (
        ue.CustomMaterialOutputType.CMOT_FLOAT1,
        ue.CustomMaterialOutputType.CMOT_FLOAT2,
        ue.CustomMaterialOutputType.CMOT_FLOAT3,
    )
    linear = ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    colour_type = ue.MaterialSamplerType.SAMPLERTYPE_COLOR
    white = assets.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    mat = asset(mats_path, name, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    mat.set_editor_property("tangent_space_normal", False)

    world = node(mat, ue.MaterialExpressionWorldPosition, -1700, -300)
    normal = node(mat, ue.MaterialExpressionVertexNormalWS, -1700, -160)
    eye = node(mat, ue.MaterialExpressionCameraPositionWS, -1700, -20)
    texcoord = node(mat, ue.MaterialExpressionTextureCoordinate, -1700, 120)

    # Colour, as the generic scenery master: the diffuse's own tiling, then diffuse times tint.
    repeat = vector(mat, "Repeat", (1.0, 1.0, 0.0, 1.0), -1700, 260)
    tiled = custom(mat, "Original material tiling", TILING, float2, {"U": texcoord, "S": repeat}, -1400, 120)
    image = node(mat, ue.MaterialExpressionTextureSampleParameter2D, -1100, 120, parameter_name="Image", texture=white)
    wire(tiled, image, "")
    tint = vector(mat, "Tint", (1.0, 1.0, 1.0, 1.0), -1100, 320)
    if moss:
        moss_k = four(mat, vector(mat, "MossK", (0.5, 1.37, 1.0, 2.5), -1700, 1500), -1520, 1500)
        moss_uv = custom(mat, "Moss layer tiling", MOSS_TILING, float2, {"U": tiled, "K": moss_k}, -1400, 1500)
        moss_map = sample(mat, "Moss", moss_uv, defaults["moss"], colour_type, -1100, 1500)
        colour = custom(
            mat,
            "Diffuse and tint, moss on up-facing surfaces",
            COLOUR_MOSS,
            float3,
            {"I": image, "T": tint, "M": moss_map, "N": normal, "K": moss_k},
            -760,
            120,
        )
    else:
        colour = custom(mat, "Original diffuse and tint", COLOUR, float3, {"I": image, "T": tint}, -760, 120)
    prop(colour, "BASE_COLOR")

    # Relief and roughness. K = (scan tiles per metre u, v, scan strength, strata strength), F = (fade start, end) in metres,
    # S = (roughness centre, roughness per unit of gloss, the face's mean gloss, scan roughness gain).
    # Custom code reads K.w and S.w, so those two (and the moss layer's K.w above) are four-component; Fade reads x and y only.
    scale = four(mat, vector(mat, "RockScale", (0.17, 0.17, 0.5, 0.6), -1700, 700), -1520, 700)
    fade = vector(mat, "Fade", (80.0, 600.0, 0.0, 0.0), -1700, 840)
    surface = four(mat, vector(mat, "Surface", (0.83, 0.33, 0.24, 1.0), -1700, 980), -1520, 980)
    strata = sample(mat, "Strata", tiled, defaults["strata"], linear, -1100, 700)
    shared = {"P": world, "N": normal, "E": eye, "U": tiled, "K": scale, "F": fade, "S": surface, "D": strata}
    sides = [
        custom(mat, "Scan coordinates, wall facing x", UV_X, float2, {"P": world, "S": scale}, -1400, 860),
        custom(mat, "Scan coordinates, wall facing y", UV_Y, float2, {"P": world, "S": scale}, -1400, 980),
        custom(mat, "Scan coordinates, ground", UV_TOP, float2, {"P": world, "S": scale}, -1400, 1100),
    ]
    maps = [sample(mat, "Rock", c, defaults["rock"], linear, -1100, 860 + 120 * i) for i, c in enumerate(sides)]
    dominant = custom(mat, "Scan coordinates, facing projection", UV_DOMINANT, float2, {"P": world, "N": normal, "S": scale}, -1400, 1260)
    single_map = sample(mat, "Rock", dominant, defaults["rock"], linear, -1100, 1260)

    def blend(description, code, inputs, x, y, outputs=True):
        expr = custom(mat, description, code, float3 if outputs else float1, inputs, x, y)
        # The face's gloss is the diffuse alpha, wired from the Image sample's own alpha output.
        wire(image, expr, "G", "A")
        if moss:
            wire(moss_map, expr, "MG", "A")
        if outputs:
            roughness_output(expr)
        return expr

    inputs = dict(shared, G=image)
    if moss:
        inputs.update(Z=moss_k, MG=moss_map)
    triplanar = blend("Cliff relief, three projections", blend_code("three", moss), dict(inputs, SA=maps[0], SB=maps[1], SC=maps[2]), -760, 900)
    single = blend("Cliff relief, facing projection", blend_code("one", moss), dict(inputs, SA=single_map), -760, 1260)
    low_inputs = {"N": normal, "S": surface, "G": image}
    if moss:
        low_inputs.update(Z=moss_k, MG=moss_map)
    low = blend("Cliff roughness, gloss only", low_code(moss), low_inputs, -760, 1560, outputs=False)

    # Shading quality: Low keeps the vertex normal and the gloss roughness, Medium reads one scan projection, High and Epic three.
    bent = node(mat, ue.MaterialExpressionQualitySwitch, -380, 900)
    connect_main(triplanar, bent, "Default")
    wire(normal, bent, "Low")
    connect_main(single, bent, "Medium")
    rough = node(mat, ue.MaterialExpressionQualitySwitch, -380, 1100)
    wire(triplanar, rough, "Default", "ScanRoughness")
    wire(low, rough, "Low")
    wire(single, rough, "Medium", "ScanRoughness")
    prop(bent, "NORMAL")
    prop(rough, "ROUGHNESS")
    prop(node(mat, ue.MaterialExpressionScalarParameter, -380, 1300, parameter_name="Specular", default_value=0.5), "SPECULAR")

    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Failed to save " + name)
    return mat


def prepare_textures(manifest, images):
    """The packed relief maps are linear data (R,G normal, B roughness deviation); the moss layer and the diffuses are colour."""
    result = {}
    for name in manifest["textures"]:
        texture = images.get(name)
        if not isinstance(texture, ue.Texture2D):
            raise RuntimeError(f"{name} was not imported; run ArtSource/Maps/forest_cliffs.py on the prepared folder first")
        packed = not name.endswith("_C")
        wanted = [("srgb", not packed)]
        if packed:
            wanted += [
                ("compression_settings", ue.TextureCompressionSettings.TC_BC7),
                ("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD),
                ("flip_green_channel", False),
            ]
        changed = False
        for key, value in wanted:
            if texture.get_editor_property(key) != value:
                texture.set_editor_property(key, value)
                changed = True
        if changed and not assets.save_loaded_asset(texture, False):
            raise RuntimeError("Failed to save " + texture.get_path_name())
        result[name] = texture
    return result


def keep_gloss(image):
    """The face's gloss is the diffuse's alpha: it must stay in the compressed texture."""
    if image.get_editor_property("compression_no_alpha"):
        image.set_editor_property("compression_no_alpha", False)
        if not assets.save_loaded_asset(image, False):
            raise RuntimeError("Failed to save " + image.get_path_name())


def apply(INPUT, images, MATS, materials, finish_instance):
    """Move the four cliff MIs onto the cliff masters. `materials` maps slot name to MI and is updated in place; returns the four."""
    manifest = json.loads((Path(INPUT) / "ForestCliffs.json").read_text())
    survey = json.loads((Path(INPUT) / "Survey.json").read_text())
    if manifest.get("schema") != 1 or manifest.get("world") != WORLD or manifest.get("recipe") != RECIPE:
        raise ValueError("ForestCliffs.json is not a Forest Colony cliff manifest this script reads")
    slots = manifest["slots"]
    missing = [name for name in slots if name not in materials or name not in survey["scene"]["materials"]]
    if missing:
        raise KeyError(f"The importer has no existing MI for the cliff slots {missing}")
    textures = prepare_textures(manifest, images)
    defaults = {"rock": textures["T_FC_CliffRock_NR"], "strata": textures["T_FC_CliffStrata_NR"], "moss": textures["T_FC_CliffMoss_C"]}
    masters = {name: build_master(MATS, name, name.endswith("Moss"), defaults) for name in sorted({s["master"] for s in slots.values()})}
    result, lines = {}, []
    for name, slot in slots.items():
        exported = survey["scene"]["materials"][name]
        if exported["image"] != slot["image"] or exported["tint"] != slot["tint"] or exported["tile"] != slot["tile"]:
            raise ValueError(f"{name} changed since ForestCliffs.json was prepared; rerun forest_cliffs.py")
        image = images[exported["image"]]
        keep_gloss(image)
        params = dict(
            Image=image,
            Tint=ue.LinearColor(*exported["tint"][:3], 1.0),
            Repeat=ue.LinearColor(*exported["tile"], 0.0, 1.0),
            Strata=textures[slot["textures"]["strata"]],
            Rock=textures[slot["textures"]["rock"]],
            RockScale=ue.LinearColor(*slot["rock_scale"]),
            Fade=ue.LinearColor(slot["fade_m"][0], slot["fade_m"][1], 0.0, 0.0),
            Surface=ue.LinearColor(*slot["surface"]),
            Specular=slot["specular"],
        )
        if slot["role"] == "moss":
            params.update(Moss=textures[slot["textures"]["moss"]], MossK=ue.LinearColor(*slot["moss"]))
        materials[name] = result[name] = finish_instance(name, masters[slot["master"]], params)
        lines.append(f"{name} {slot['role']} on {slot['master']}")
    ue.log("Forest Colony cliffs finished | " + " | ".join(lines))
    return result
