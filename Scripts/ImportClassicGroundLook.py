"""Give the October 2017 Canyon ground its layer normal and specular maps.

Run through UnrealEditor-Cmd after ArtSource/Canyon/classic_ground_maps.py. It builds M_ClassicGround and moves the
existing MI_LayerNN instances onto it, so the terrain meshes and the level keep their material references.
"""
import json
from pathlib import Path
import sys

import unreal as ue
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire

ROOT = Path(__file__).resolve().parents[1]
GROUND = ROOT / "Saved" / "ClassicCanyon2017" / "Ground"
MAPS = GROUND / "Maps"
SCAN_DIR = GROUND / "SurfaceDetail"
BASE = "/Game/LocalPlaytests/ClassicCanyon2017"
MATS = BASE + "/Materials"
TEX = BASE + "/Textures"
survey = json.loads((GROUND / "Survey.json").read_text())
maps = json.loads((MAPS / "Maps.json").read_text())
scans = json.loads((SCAN_DIR / "Surfaces.json").read_text())
if any(survey["level_sha256"] != item["level_sha256"] for item in (maps, scans)):
    raise ValueError("The surface maps and the terrain survey come from different levels")

# Detail and normal relief fade between these distances in metres; the colour map carries the far ground.
FADE = (40., 220.)
# The layer normal maps at full strength read lumpy under the low sun at mech scale, and every layer stops at a
# triangle edge (one layer per 2 m cell, a fifth of all cells on a boundary), so relief stays restrained.
RELIEF = .35
# The cliff and sand layers' fine detail normals have no tiling of their own in the client material.
DETAIL_NORMAL_REPEAT = .25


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
    elif kind == "scan":
        tex.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_BC7)
        tex.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD)
    else:
        tex.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_GRAYSCALE)
        tex.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_WORLD_SPECULAR)
        if kind == "coverage":
            tex.set_editor_property("address_x", ue.TextureAddress.TA_CLAMP)
            tex.set_editor_property("address_y", ue.TextureAddress.TA_CLAMP)
            tex.set_editor_property("filter", ue.TextureFilter.TF_NEAREST)
            tex.set_editor_property("mip_gen_settings", ue.TextureMipGenSettings.TMGS_NO_MIPMAPS)
            tex.set_editor_property("never_stream", True)
    assets.save_loaded_asset(tex, False)
    return tex


def vector(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=ue.LinearColor(*value))


def scalar(mat, name, value, x, y):
    return node(mat, ue.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=value)


def sampler(mat, name, tex, kind, x, y):
    return node(mat, ue.MaterialExpressionTextureObjectParameter, x, y, parameter_name=name, texture=tex, sampler_type=kind)


# Vector parameters reach these as three components. Shared by every output: the world position in metres,
# triplanar weights from the vertex normal, and how near the eye is. Each projection's texture u and v run along
# the named world axes.
PREAMBLE = """float3 n = normalize(N);
float3 w = pow(abs(n), 6.);
w /= w.x + w.y + w.z;
float3 q = P * .01 + float3(2048., 2048., 180.);
float near = 1. - smoothstep(Fade.x, Fade.y, length(P - C) * .01);
"""

COLOUR = PREAMBLE + """float2 s = S.xy;
float3 t = w.z * Texture2DSample(Detail, DetailSampler, q.yx * s).rgb
         + w.x * Texture2DSample(Detail, DetailSampler, q.yz * s).rgb
         + w.y * Texture2DSample(Detail, DetailSampler, q.xz * s).rgb;
// The same layer at a ninth of its frequency, within a tenth either way: enough to hide the repeat at medium
// distance without lifting one layer's patches over the next.
s /= 9.;
float3 m = w.z * Texture2DSample(Detail, DetailSampler, q.yx * s).rgb
         + w.x * Texture2DSample(Detail, DetailSampler, q.yz * s).rgb
         + w.y * Texture2DSample(Detail, DetailSampler, q.xz * s).rgb;
float3 grain = clamp(pow(max(t, .0001) / max(Mean, .004), .54), .45, 2.1);
float3 macro = clamp(pow(max(m, .0001) / max(Mean, .004), .15), .9, 1.1);
return saturate(Base * lerp(1., grain, lerp(.35, 1., near)) * macro);"""

NORMAL = PREAMBLE + """float2 r = R.xy;
float2 a = Texture2DSample(Relief, ReliefSampler, q.yx * r).rg * 2. - 1.;
float2 b = Texture2DSample(Relief, ReliefSampler, q.yz * r).rg * 2. - 1.;
float2 c = Texture2DSample(Relief, ReliefSampler, q.xz * r).rg * 2. - 1.;
// Green-down maps: red is the slope along u and green along v, so the bend is red on u's axis plus green on v's.
float3 bend = K.x * (w.z * float3(a.y, a.x, 0.) + w.x * float3(0., b.x, b.y) + w.y * float3(c.x, 0., c.y));
r = Q.xy;
a = Texture2DSample(Fine, FineSampler, q.yx * r).rg * 2. - 1.;
b = Texture2DSample(Fine, FineSampler, q.yz * r).rg * 2. - 1.;
c = Texture2DSample(Fine, FineSampler, q.xz * r).rg * 2. - 1.;
bend += K.y * near * (w.z * float3(a.y, a.x, 0.) + w.x * float3(0., b.x, b.y) + w.y * float3(c.x, 0., c.y));
bend *= lerp(.25, 1., near);
return normalize(n + bend - n * dot(n, bend));"""

# The Shading setting selects a material path. Low and Medium sample relief on the dominant
# projection. High uses the full triplanar material above.
SINGLE = """float3 a = abs(n);
bool top = a.z >= max(a.x, a.y), side = a.x >= a.y;
float2 uv = top ? q.yx : (side ? q.yz : q.xz);
"""

# Low keeps the authored colour map, each layer's tone and the large-scale variation, with a coarser grain (+2 mips)
# from one projection: the fine grain and relief are what it sheds.
COLOUR_LOW = PREAMBLE + SINGLE + """float3 t = Texture2DSampleBias(Detail, DetailSampler, uv * S.xy, 2.).rgb;
float3 m = Texture2DSample(Detail, DetailSampler, uv * S.xy / 9.).rgb;
float3 grain = clamp(pow(max(t, .0001) / max(Mean, .004), .54), .45, 2.1);
float3 macro = clamp(pow(max(m, .0001) / max(Mean, .004), .15), .9, 1.1);
return saturate(Base * lerp(1., grain, lerp(.35, 1., near)) * macro);"""

# Low keeps the terrain's broad relief from the same coarse mip, so its large-scale shading still matches.
NORMAL_LOW = PREAMBLE + SINGLE + """float2 g = Texture2DSampleBias(Relief, ReliefSampler, uv * R.xy, 4.).rg * 2. - 1.;
float3 bend = top ? float3(g.y, g.x, 0.) : (side ? float3(0., g.x, g.y) : float3(g.x, 0., g.y));
bend *= K.x * lerp(.25, 1., near);
return normalize(n + bend - n * dot(n, bend));"""

NORMAL_MEDIUM = PREAMBLE + SINGLE + """float2 g = Texture2DSample(Relief, ReliefSampler, uv * R.xy).rg * 2. - 1.;
float3 bend = top ? float3(g.y, g.x, 0.) : (side ? float3(0., g.x, g.y) : float3(g.x, 0., g.y));
bend *= K.x * lerp(.25, 1., near);
return normalize(n + bend - n * dot(n, bend));"""

# Epic adds the same layer at four times its frequency inside 35 m, and holds detail and relief half again as far.
EPIC_REACH = "float near = 1. - smoothstep(Fade.x, Fade.y, length(P - C) * .01);"
EPIC_PREAMBLE = PREAMBLE.replace(EPIC_REACH, EPIC_REACH.replace("Fade.x, Fade.y", "Fade.x * 1.5, Fade.y * 1.5")) + \
    "float nearer = 1. - smoothstep(10., 35., length(P - C) * .01);\n"

COLOUR_EPIC = COLOUR.replace(PREAMBLE, EPIC_PREAMBLE).replace("""return saturate(""", """s = S.xy * 4.;
float3 f = w.z * Texture2DSample(Detail, DetailSampler, q.yx * s).rgb
         + w.x * Texture2DSample(Detail, DetailSampler, q.yz * s).rgb
         + w.y * Texture2DSample(Detail, DetailSampler, q.xz * s).rgb;
macro *= lerp(1., clamp(pow(max(f, .0001) / max(Mean, .004), .3), .85, 1.18), nearer);
return saturate(""")

NORMAL_EPIC = NORMAL.replace(PREAMBLE, EPIC_PREAMBLE).replace("""bend *= lerp(.25, 1., near);""", """r = R.xy * 4.;
a = Texture2DSample(Relief, ReliefSampler, q.yx * r).rg * 2. - 1.;
b = Texture2DSample(Relief, ReliefSampler, q.yz * r).rg * 2. - 1.;
c = Texture2DSample(Relief, ReliefSampler, q.xz * r).rg * 2. - 1.;
bend += .5 * K.x * nearer * (w.z * float3(a.y, a.x, 0.) + w.x * float3(0., b.x, b.y) + w.y * float3(c.x, 0., c.y));
bend *= lerp(.25, 1., near);""")

ROUGHNESS = PREAMBLE + """float2 g = G.xy;
float s = w.z * Texture2DSample(Gloss, GlossSampler, q.yx * g).r
        + w.x * Texture2DSample(Gloss, GlossSampler, q.yz * g).r
        + w.y * Texture2DSample(Gloss, GlossSampler, q.xz * g).r;
// The layer's roughness, a little smoother where its specular map is brighter than its own average.
return saturate((Rough + .12 * (G.z - s) * Weight) * lerp(1.03, 1., near));"""


def response(surface):
    """Roughness and specular level for a layer from its Blinn-Phong shininess and specular colour.

    The client's lobe was not energy-normalised and its terrain kept highlights faint; a physically based lobe at
    the converted roughness, (2 / (n + 2)) ** .25, reflects the sky at grazing angles, and since every layer stops
    at a triangle edge, a brighter layer shows its patch outline. So each layer keeps the client's order within a
    narrow dry-ground band around the previous constant ground (.91 roughness, .15 specular)."""
    rough = min(.97, max(.88, (2. / (surface["shininess"] + 2.)) ** .25 + .3))
    level = .12 + .08 * min(1., surface["specular_level"] / .25)
    return rough, level


def tiers(mat, x, y, high, low=None, medium=None, epic=None):
    """A quality switch: High (and anything unconnected) takes the full path."""
    switch = node(mat, ue.MaterialExpressionQualitySwitch, x, y)
    wire(high, switch, "Default")
    for pin, path in (("Low", low), ("Medium", medium), ("Epic", epic)):
        if path:
            wire(path, switch, pin)
    return switch


def ground_transitions(mat, world, normal, eye, uv, atlas, colour, bent, rough, spec, coverage, deposits, scan_textures):
    mask = node(mat, ue.MaterialExpressionTextureSample, -660, 840, texture=coverage,
                sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
    wire(uv, mask, "")
    widths = custom(mat, "Distance to each kind of terrain boundary", """
uint flags = (uint)round(Flags.r*255.);
float2 cell = frac(float2(P.y,-P.x)/200.+1024.);
float4 sides = float4(cell.x,1.-cell.x,cell.y,1.-cell.y);
float2 nearest = 1.;
[unroll] for (uint i=0; i<4; ++i) {
    if (flags & (16u<<i)) nearest.x=min(nearest.x,sides[i]);
    if (flags & (1u<<i)) nearest.y=min(nearest.y,sides[i]);
}
float margin=.32+.055*sin(.009*P.x+.005*P.y)+.035*sin(.016*P.y);
return smoothstep(float2(0.,0.),float2(margin,.34),nearest);""",
                    ue.CustomMaterialOutputType.CMOT_FLOAT2, {"P": world, "Flags": mask}, -360, 795)
    weight = node(mat, ue.MaterialExpressionComponentMask, -130, 815, r=True, g=False, b=False, a=False)
    wire(widths, weight, "")
    linear = ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
    inputs = {"P": world, "N": normal, "Weight": weight,
              "MixMap": sampler(mat, "Deposits", deposits, linear, -920, 1560)}
    for i, kind in enumerate(("Soil", "Silt", "Pebbles")):
        inputs[kind] = sampler(mat, "Boundary" + kind, scan_textures[kind], linear, -920, 1640+i*86)
    packed = custom(mat, "Sediment carried across material edges", """
float3 m=P*.01, n=abs(N);
float3 q=(m+.14*sin(.28*m.yzx+sin(.17*m.zxy)))*.5;
float2 uv=n.z>=max(n.x,n.y) ? q.yx : (n.x>=n.y ? float2(q.y,-q.z) : float2(q.x,-q.z));
float2 field=float2(.5,.5)+float2(m.y,-m.x)/4096.;
field+=.75*sin(.48*m.yx+sin(.19*m.xy))/4096.;
float2 dx=ddx(uv), dy=ddy(uv), mx=ddx(field), my=ddy(field);
if (Weight>=.9999) return float4(.5,.5,.85,.5);
float2 mix=Texture2DSampleGrad(MixMap,MixMapSampler,field,mx,my).rg;
float3 amounts=float3(max(0.,1.-mix.x-mix.y),mix.y,mix.x);
float4 s=0.;
[branch] if (amounts.x>.003) s+=amounts.x*Texture2DSampleGrad(Soil,SoilSampler,uv,dx,dy);
[branch] if (amounts.y>.003) s+=amounts.y*Texture2DSampleGrad(Silt,SiltSampler,uv,dx,dy);
[branch] if (amounts.z>.003) s+=amounts.z*Texture2DSampleGrad(Pebbles,PebblesSampler,uv,dx,dy);
return s/max(.99,amounts.x+amounts.y+amounts.z);""", ue.CustomMaterialOutputType.CMOT_FLOAT4, inputs, -220, 1310)
    surf = custom(mat, "Deposited stones and clay over the colour atlas", """
float near=1.-smoothstep(30.,160.,length(P-C)*.01);
float strength=near*(.65+2.15*(1.-Edges.g));
return lerp(Atlas*exp2((Sediment.a-.5)*strength), Current, Edges.r);""",
                  ue.CustomMaterialOutputType.CMOT_FLOAT3,
                  {"P": world, "C": eye, "Atlas": atlas, "Current": colour, "Edges": widths, "Sediment": packed},
                  120, -305)

    def blend(shared, native, y):
        mix = node(mat, ue.MaterialExpressionLinearInterpolate, 105, y)
        wire(shared, mix, "A")
        wire(native, mix, "B")
        wire(weight, mix, "Alpha")
        return mix

    boundary_normal = custom(mat, "Sediment relief on the dominant face", """
float3 n=normalize(N), a=abs(n);
float2 slope=(Sediment.rg*2.-1.)*.55*(1.-Edges.g);
float3 b=a.z>=max(a.x,a.y) ? float3(slope.yx,0.) :
         (a.x>=a.y ? float3(0.,slope.x,-slope.y) : float3(slope.x,0.,-slope.y));
return normalize(n+b-n*dot(b,n));""", ue.CustomMaterialOutputType.CMOT_FLOAT3,
                             {"Sediment": packed, "N": normal, "Edges": widths}, -115, 135)
    combined = node(mat, ue.MaterialExpressionNormalize, 295, 20)
    wire(blend(boundary_normal, bent, 20), combined, "")
    boundary_rough = custom(mat, "Sediment roughness", "return .44+.5*Sediment.b;",
                            ue.CustomMaterialOutputType.CMOT_FLOAT1, {"Sediment": packed}, -115, 400)
    return (surf, combined, blend(boundary_rough, rough, 330),
            blend(node(mat, ue.MaterialExpressionConstant, -115, 525, r=.16), spec, 450), widths)


def scan_surface(mat, world, normal, eye, colour, bent, rough, edges, packed, beds):
    """One packed scan sample per projection serves colour, normals and roughness together."""
    amount = tiers(mat, -510, 1070,
                   node(mat, ue.MaterialExpressionConstant, -780, 940, r=.82),
                   low=node(mat, ue.MaterialExpressionConstant, -780, 1000, r=.29),
                   medium=node(mat, ue.MaterialExpressionConstant, -780, 1060, r=.48),
                   epic=node(mat, ue.MaterialExpressionConstant, -780, 1120, r=1.))
    expr = custom(mat, "Canyon scan at its photographed scale", """
ScanNormal = BaseNormal;
ScanRoughness = BaseRough;
float3 n = normalize(N);
float metres = length(P - Eye)*.01;
float cover = Amount*Edge.g;
float nearScan = Edge.g * (1. - smoothstep(30., 95. + 55.*Amount, metres));
float factor = Amount*nearScan;
float outcrop = cover*Scale.z*smoothstep(.13,.58,1.-abs(n.z))*(1.-smoothstep(140.,380.,metres));
float3 w = pow(abs(n), 6.);
w /= w.x + w.y + w.z;
float3 m = P*.01;
float3 q = m;
// A slow shift makes the repeating stones less regular without rotating the sediment beds.
q += .14*sin(.28*q.yzx + sin(.17*q.zxy));
q *= Scale.x;
// Evaluate texture footprints before adjacent pixels diverge at coverage and projection edges.
float3 dx = ddx(q), dy = ddy(q);
// Every face shares the same dipping beds, including where the near scan changes projection.
float strike = dot(m.xy,float2(.72,.69)) + 2.1*sin(.022*m.y) + .8*sin(.035*m.x);
float dip = -m.z + dot(m.xy,float2(.062,.028)) + .55*sin(.045*m.x+.021*m.y);
float2 geologyUV = float2(strike/32., dip/16.);
float2 bx = ddx(geologyUV), byUV = ddy(geologyUV);
if (factor + outcrop <= .001) return BaseColour;
float4 a, b, c;
// Low carries the same deposit colours from a coarse mip. Medium resolves the dominant face;
// High and Epic crossfade all three projections on slopes.
if (Amount < .6) {
    w = w.z >= max(w.x,w.y) ? float3(0,0,1) : (w.x >= w.y ? float3(1,0,0) : float3(0,1,0));
    float2 uv = w.z > 0. ? q.yx : (w.x > 0. ? float2(q.y,-q.z) : float2(q.x,-q.z));
    float2 du = w.z > 0. ? dx.yx : (w.x > 0. ? float2(dx.y,-dx.z) : float2(dx.x,-dx.z));
    float2 dv = w.z > 0. ? dy.yx : (w.x > 0. ? float2(dy.y,-dy.z) : float2(dy.x,-dy.z));
    float footprint = Amount < .3 ? 4. : 1.;
    a = b = c = Texture2DSampleGrad(Pack, PackSampler, uv, du*footprint, dv*footprint);
} else {
    a = Texture2DSampleGrad(Pack, PackSampler, float2(q.y,-q.z), float2(dx.y,-dx.z), float2(dy.y,-dy.z));
    b = Texture2DSampleGrad(Pack, PackSampler, float2(q.x,-q.z), float2(dx.x,-dx.z), float2(dy.x,-dy.z));
    c = Texture2DSampleGrad(Pack, PackSampler, q.yx, dx.yx, dy.yx);
}
float4 fields = a*w.x + b*w.y + c*w.z;
float2 ax = a.rg*2.-1., by = b.rg*2.-1., cz = c.rg*2.-1.;
float3 bend = w.x*float3(0.,ax.x,-ax.y) + w.y*float3(by.x,0.,-by.y) + w.z*float3(cz.y,cz.x,0.);
// The broad colour of a deposit persists on coarse mips and still identifies the bed.
// Preset strength controls the fine surface slopes and reflected light independently.
float stops = 2.55*max(Amount,.67)*nearScan*(fields.a-.5);
float variation = .52*factor*(fields.b-Scale.y);
bend *= .68*factor;
if (outcrop > .001) {
    float4 beds = Texture2DSampleGrad(Beds, BedsSampler, geologyUV, bx, byUV);
    float2 slopes = beds.rg*2.-1.;
    bend += outcrop*(slopes.x*float3(.72,.69,0.) + slopes.y*float3(.062,.028,-1.));
    stops += 3.*outcrop*(beds.a-.5);
    variation += outcrop*(beds.b-.88);
}
ScanNormal = normalize(BaseNormal + bend - n*dot(n,bend));
ScanRoughness = saturate(BaseRough + variation);
return saturate(BaseColour*exp2(stops));""",
                  ue.CustomMaterialOutputType.CMOT_FLOAT3,
                  {"P": world, "Eye": eye, "N": normal, "BaseColour": colour, "BaseNormal": bent,
                   "BaseRough": rough, "Amount": amount, "Edge": edges,
                   "Scale": vector(mat, "ScanScale", (.5, .8, 0., 0.), -780, 1240),
                   "Pack": sampler(mat, "ScanPack", packed, ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR,
                                   -780, 1330),
                   "Beds": sampler(mat, "SandstoneBeds", beds, ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR,
                                   -780, 1420)}, 140, 590)
    outputs = []
    for name, kind in (("ScanNormal", ue.CustomMaterialOutputType.CMOT_FLOAT3),
                       ("ScanRoughness", ue.CustomMaterialOutputType.CMOT_FLOAT1)):
        pin = ue.CustomOutput()
        pin.set_editor_property("output_name", name)
        pin.set_editor_property("output_type", kind)
        outputs.append(pin)
    expr.set_editor_property("additional_outputs", outputs)
    prop(expr, "BASE_COLOR", "return")
    prop(expr, "NORMAL", "ScanNormal")
    prop(expr, "ROUGHNESS", "ScanRoughness")


def master(coverage, deposits, scan_textures, scan_inputs=None):
    flat = texture(MAPS / "T_ClassicFlat_N.png", "normal")
    neutral = texture(MAPS / "T_ClassicNeutral_S.png", "grey")
    cover = assets.load_asset(TEX + "/T_RetailCover")
    # The one 4096 m colour atlas stays resident, so the Low and Medium mip bias sheds only surface detail and the
    # map's broad landforms keep their colour.
    if not cover.get_editor_property("never_stream"):
        cover.set_editor_property("never_stream", True)
        assets.save_loaded_asset(cover, False)
    detail = assets.load_asset(TEX + "/T_RetailLayer00")
    mat = asset(MATS, "M_ClassicGroundScanned" if scan_inputs else "M_ClassicGround",
                ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("tangent_space_normal", False)
    world = node(mat, ue.MaterialExpressionWorldPosition, -1500, -200)
    normal = node(mat, ue.MaterialExpressionVertexNormalWS, -1500, -60)
    eye = node(mat, ue.MaterialExpressionCameraPositionWS, -1500, 80)
    fade = vector(mat, "Fade", (FADE[0], FADE[1], 0., 0.), -1500, 220)
    uv = custom(mat, "North-up terrain cover", "return float2(.5+P.y/409600.,.5-P.x/409600.);",
                ue.CustomMaterialOutputType.CMOT_FLOAT2, {"P": world}, -1200, -420)
    base = node(mat, ue.MaterialExpressionTextureSample, -950, -460, texture=cover,
                sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
    wire(uv, base, "")
    shared = {"P": world, "N": normal, "C": eye, "Fade": fade}
    grain = {**shared, "Base": base, "Mean": vector(mat, "Mean", (.5, .5, .5, 1.), -1200, -260),
             "S": vector(mat, "Repeat", (.05, .05, 0., 1.), -1200, -180),
             "Detail": sampler(mat, "Detail", detail, ue.MaterialSamplerType.SAMPLERTYPE_COLOR, -1200, -100)}
    relief = {**shared, "R": vector(mat, "NormalRepeat", (.05, .05, 0., 0.), -1200, 40),
              "Q": vector(mat, "DetailNormalRepeat", (DETAIL_NORMAL_REPEAT, DETAIL_NORMAL_REPEAT, 0., 0.), -1200, -20),
              "K": vector(mat, "NormalStrength", (1., 0., 0., 0.), -1200, 120),
              "Relief": sampler(mat, "Normal", flat, ue.MaterialSamplerType.SAMPLERTYPE_NORMAL, -1200, 200),
              "Fine": sampler(mat, "DetailNormal", flat, ue.MaterialSamplerType.SAMPLERTYPE_NORMAL, -1200, 280)}
    gloss = {**shared, "G": vector(mat, "Gloss", (.05, .05, .25, 0.), -1200, 380),
             "Weight": scalar(mat, "GlossWeight", 0., -1200, 540),
             "Rough": scalar(mat, "Roughness", .92, -1200, 620),
             "Gloss": sampler(mat, "Specular", neutral, ue.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE, -1200, 460)}
    float3, float1 = ue.CustomMaterialOutputType.CMOT_FLOAT3, ue.CustomMaterialOutputType.CMOT_FLOAT1
    colour = tiers(mat, -300, -300,
                   custom(mat, "Layer grain over the colour map", COLOUR, float3, grain, -600, -420),
                   low=custom(mat, "Layer tone from a coarse mip", COLOUR_LOW, float3, grain, -600, -340),
                   epic=custom(mat, "Grain with a close fine octave", COLOUR_EPIC, float3, grain, -600, -260))
    bent = tiers(mat, -300, 20,
                 custom(mat, "Layer relief in world space", NORMAL, float3, relief, -600, 20),
                 low=custom(mat, "Broad relief from a coarse mip", NORMAL_LOW, float3, relief, -600, -60),
                 medium=custom(mat, "Relief, facing projection only", NORMAL_MEDIUM, float3, relief, -600, 100),
                 epic=custom(mat, "Relief with a close fine octave", NORMAL_EPIC, float3, relief, -600, 180))
    rough = tiers(mat, -300, 320,
                  custom(mat, "Roughness from the layer's specular", ROUGHNESS, float1, gloss, -600, 320),
                  low=gloss["Rough"], medium=gloss["Rough"])
    spec = scalar(mat, "SpecularLevel", .2, -300, 420)
    colour, bent, rough, spec, edges = ground_transitions(
        mat, world, normal, eye, uv, base, colour, bent, rough, spec, coverage, deposits, scan_textures)
    if scan_inputs:
        scan_surface(mat, world, normal, eye, colour, bent, rough, edges, *scan_inputs)
    else:
        prop(colour, "BASE_COLOR")
        prop(bent, "NORMAL")
        prop(rough, "ROUGHNESS")
    prop(spec, "SPECULAR")
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    return mat, flat, neutral


def layers(mat, flat, neutral, scan_mat, scan_textures):
    done = []
    for name, layer in survey["layers"].items():
        surface = maps["layers"][name]
        mi = assets.load_asset(f"{MATS}/MI_{name}")
        if not isinstance(mi, ue.MaterialInstanceConstant):
            raise ValueError(f"The terrain has no MI_{name}")
        scan = scans["layers"].get(name)
        edit.set_material_instance_parent(mi, scan_mat if scan else mat)
        if scan:
            info = scans["surfaces"][scan]
            edit.set_material_instance_texture_parameter_value(mi, "ScanPack", scan_textures[scan])
            bedding = 1. if scan == "Cliff" else (.50 if name in ("Layer00", "Layer04") else 0.)
            edit.set_material_instance_vector_parameter_value(mi, "ScanScale", ue.LinearColor(
                1. / info["span_m"], info["mean_roughness"], bedding, 0.))
        edit.set_material_instance_texture_parameter_value(mi, "Detail", assets.load_asset(f"{TEX}/T_Retail{name}"))
        edit.set_material_instance_vector_parameter_value(mi, "Repeat", ue.LinearColor(layer["u"], layer["v"], 0, 1))
        mean = [((c + .055) / 1.055) ** 2.4 if c > .04045 else c / 12.92 for c in layer["mean"]]
        edit.set_material_instance_vector_parameter_value(mi, "Mean", ue.LinearColor(*mean, 1))
        bump, fine, spec = surface.get("bumpmap"), surface.get("detail"), surface.get("specular")
        bump_tile = (bump or {}).get("tile") or (layer["u"], layer["v"])
        edit.set_material_instance_texture_parameter_value(mi, "Normal", texture(MAPS / bump["file"], "normal") if bump else flat)
        edit.set_material_instance_texture_parameter_value(mi, "DetailNormal", texture(MAPS / fine["file"], "normal") if fine else flat)
        edit.set_material_instance_vector_parameter_value(mi, "NormalRepeat", ue.LinearColor(bump_tile[0], bump_tile[1], 0, 0))
        # Maps tiled coarser than one repeat per 20 m make metre-wide lumps; they get less.
        relief = RELIEF * min(1., max(.4, bump_tile[0] / .05)) if bump else 0.
        edit.set_material_instance_vector_parameter_value(mi, "NormalStrength", ue.LinearColor(relief, .3 if fine else 0., 0, 0))
        spec_tile = (spec or {}).get("tile") or (layer["u"], layer["v"])
        edit.set_material_instance_texture_parameter_value(mi, "Specular", texture(MAPS / spec["file"], "grey") if spec else neutral)
        edit.set_material_instance_vector_parameter_value(mi, "Gloss", ue.LinearColor(
            spec_tile[0], spec_tile[1], spec["mean"] if spec else .25, 0))
        edit.set_material_instance_scalar_parameter_value(mi, "GlossWeight", 1. if spec else 0.)
        rough, level = response(surface)
        edit.set_material_instance_scalar_parameter_value(mi, "Roughness", rough)
        edit.set_material_instance_scalar_parameter_value(mi, "SpecularLevel", level)
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi, False)
        done.append(f"{name} relief {relief:.2f} spec {'yes' if spec else 'no'} fine {'yes' if fine else 'no'} "
                    f"roughness {rough:.2f} specular {level:.2f}")
    return done


def main():
    scan_textures = {key: texture(SCAN_DIR / info["file"], "scan") for key, info in scans["surfaces"].items()}
    coverage = texture(SCAN_DIR / "T_CanyonDetailCoverage.png", "coverage")
    deposits = texture(SCAN_DIR / "T_CanyonDeposits.png", "scan")
    beds = texture(SCAN_DIR / "T_CanyonSandstoneBeds.png", "scan")
    mat, flat, neutral = master(coverage, deposits, scan_textures)
    scanned, _, _ = master(coverage, deposits, scan_textures, (scan_textures["Cliff"], beds))
    done = layers(mat, flat, neutral, scanned, scan_textures)
    ue.log("Classic ground look applied | " + " | ".join(done))


if __name__ == "__main__":
    main()
