"""Build the beam, projectile and contact materials used by the range."""

import unreal as ue

FOLDER = "/Game/Switchyard/Effects"
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
edit = ue.MaterialEditingLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()


def material(name):
    path = f"{FOLDER}/{name}"
    mat = assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(
        name, FOLDER, ue.Material, ue.MaterialFactoryNew())
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
    return mat


def node(mat, cls, x, y, **props):
    # These graphs can be rooted by the walker CDO during a commandlet import.
    # Rewire their existing nodes in place so repeated bakes preserve references.
    expr = next((n for n in edit.get_material_expressions(mat) if isinstance(n, cls)
                 and tuple(edit.get_material_expression_node_position(n)) == (x, y)), None)
    if expr is None:
        expr = edit.create_material_expression(mat, cls, x, y)
    for key, val in props.items():
        expr.set_editor_property(key, val)
    return expr


def wire(a, b, pin):
    if not edit.connect_material_expressions(a, "", b, pin):
        raise ValueError(f"Cannot connect {a.get_name()} to {pin}")


def custom(mat, name, code, dims, inputs, x, y):
    expr = node(mat, ue.MaterialExpressionCustom, x, y, description=name, code=code,
                output_type=getattr(ue.CustomMaterialOutputType, f"CMOT_FLOAT{dims}"))
    pins = []
    for key in inputs:
        pin = ue.CustomInput()
        pin.set_editor_property("input_name", key)
        pins.append(pin)
    expr.set_editor_property("inputs", pins)
    for key, src in inputs.items():
        wire(src, expr, key)
    return expr


def prop(expr, key):
    if not edit.connect_material_property(expr, "", getattr(ue.MaterialProperty, "MP_" + key)):
        raise ValueError(f"Cannot connect {key}")


def save(mat):
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError(f"Cannot save {mat.get_path_name()}")


def scorch():
    mat = material("M_ImpactMark")
    mat.set_editor_property("material_domain", ue.MaterialDomain.MD_DEFERRED_DECAL)
    coord = node(mat, ue.MaterialExpressionTextureCoordinate, -960, -400)
    shape = node(mat, ue.MaterialExpressionVectorParameter, -960, -200, parameter_name="Shape",
                 default_value=ue.LinearColor(1, .3, 0, 1))
    now = node(mat, ue.MaterialExpressionTime, -960, 0)
    birth = node(mat, ue.MaterialExpressionScalarParameter, -960, 150, parameter_name="Birth", default_value=0)
    life = node(mat, ue.MaterialExpressionScalarParameter, -960, 300, parameter_name="Life", default_value=6)
    hot = node(mat, ue.MaterialExpressionVectorParameter, -480, 410, parameter_name="HotTint",
               default_value=ue.LinearColor(4, 1.8, .35, 1))
    armor = node(mat, ue.MaterialExpressionScalarParameter, -960, 470, parameter_name="Armor", default_value=1)
    mark = custom(mat, "Cut profile, incandescent metal and fading soot", """
float2 p = (UV-.5)*2;
float aspect = max(1., Shape.x);
float axial = p.x*aspect;
float2 cap = float2(max(abs(axial)-(aspect-1),0), p.y);
float seed = Shape.y*71.7;
float seams = sin(13.0*axial + 7*p.y + seed) * sin(9.0*p.y - 4*axial + seed*.7);
float d = length(cap) + .075*seams + .035*sin(25*axial+15*p.y+seed);
float age = max(0.0, Clock-Start);
float edge = 1-smoothstep(.78,1.0,d);
float core = 1-smoothstep(.11,.47,d);
float pulse = lerp(1, .70+.30*cos(axial*7+seed), step(1.5,Shape.z)*(1-step(2.5,Shape.z)));
float weld = core * pulse * exp(-age*(Shape.z>2.5 ? 14.0 : Shape.z>1.5 ? 9.0 : 5.8));
float cinder = (1-smoothstep(.24,.69,d)) * (.70+.30*seams) * exp(-age*2.9);
float a = atan2(cap.y,cap.x);
float rim = 1-smoothstep(.045,.20,abs(d-(.51+.07*seams)));
if (Shape.z>3.5 && Shape.z<4.5) {
    float branch=pow(saturate(.5+.5*cos(a*6+seed+3*d+2*seams)),9);
    weld = (core+.88*rim+branch*(1-d)) * exp(-age*6.0);
    cinder *= .52;
}
if (Shape.z>4.5) {
    weld = (rim+core*.22)*exp(-age*6.8);
    cinder = (rim*.84+(1-smoothstep(.16,.83,d))*.18)*exp(-age*2.6);
}
edge *= lerp(.78+.22*seams, 1., Plate);
float fade = saturate((Lifetime-age)/max(.3, Lifetime*.24));
return float4(edge*fade*.93, weld*fade, cinder*fade, saturate(.4+.56*seams));
""", 4, {"UV": coord, "Shape": shape, "Clock": now, "Start": birth, "Lifetime": life, "Plate": armor}, -580, 0)
    prop(custom(mat, "Oxidised metal", "return lerp(float3(.007,.006,.006),float3(.083,.040,.017),P.w);",
                3, {"P": mark}, -160, -180), "BASE_COLOR")
    prop(custom(mat, "Molten core", "return Tint*P.y + float3(2.1,.32,.035)*P.z;",
                3, {"P": mark, "Tint": hot}, -160, 50), "EMISSIVE_COLOR")
    prop(custom(mat, "Scorch coverage", "return P.x;", 1, {"P": mark}, -160, 240), "OPACITY")
    save(mat)


def sprites():
    mat = material("M_ImpactSprite")
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -780, -200)

    def instance(index, vector=False):
        cls = ue.MaterialExpressionPerInstanceCustomData3Vector if vector else ue.MaterialExpressionPerInstanceCustomData
        val = node(mat, cls, -900, 70+index*115, data_index=index)
        interp = node(mat, ue.MaterialExpressionVertexInterpolator, -620, 70+index*115)
        wire(val, interp, "")
        return interp

    tint = instance(0, True)
    alpha, style, seed = (instance(i) for i in (3, 4, 5))
    mask = custom(mat, "Glow, tapered ember or smoke puff", """
float2 p = (UV-.5)*2;
float d = dot(p,p);
float falloff = saturate(1-d);
float flash = falloff * falloff * (.30+.70*exp(-6*d));
float spark = pow(saturate(1-abs(p.y)),2.0) * saturate(1-abs(p.x));
float n = sin(4*p.x+Rand*21.3)*cos(5*p.y-Rand*13.1);
float eddy = .57 + .20*n + .08*sin(11*p.x+9*p.y+Rand*44.7);
float smoke = (1-smoothstep(.19,.91,length(p)+n*.12))*eddy;
float r=length(p), a=atan2(p.y,p.x);
float filaments=sin(5*a+Rand*7)+.48*sin(9*a-3*Rand);
float corona=1-smoothstep(.035,.16,abs(r-(.59+.10*filaments)));
float plasma=saturate(.82*corona + .82*flash + .12*falloff);
float shock=(1-smoothstep(.024,.11,abs(r-.66))) * (.56+.32*saturate(p.y+.3)) + .15*flash;
return saturate(Opacity * (Profile<.5 ? flash : Profile<1.5 ? spark : Profile<2.5 ? smoke : Profile<3.5 ? plasma : shock));
""", 1, {"UV": uv, "Opacity": alpha, "Profile": style, "Rand": seed}, -200, 210)
    prop(tint, "EMISSIVE_COLOR")
    prop(mask, "OPACITY")
    save(mat)


def beam_core():
    mat = material("M_BeamCore")
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_ADDITIVE)
    color = node(mat, ue.MaterialExpressionVectorParameter, -820, -290, parameter_name="Color",
                 default_value=ue.LinearColor(1, 1, 1, 1))
    emission = node(mat, ue.MaterialExpressionScalarParameter, -820, -130, parameter_name="Emission", default_value=3.5)
    prop(custom(mat, "Incandescent core", "return Tint * Power;", 3, {"Tint": color, "Power": emission}, -280, -210),
         "EMISSIVE_COLOR")
    local = node(mat, ue.MaterialExpressionLocalPosition, -820, 20)
    inputs = {"Local": local}
    for index, (pin, default) in enumerate((("Span", 1.), ("Optimal", 300.), ("Reach", 600.), ("Pulse", 1.))):
        inputs[pin] = node(mat, ue.MaterialExpressionScalarParameter, -820, 190 + index * 130,
                           parameter_name=pin, default_value=default, use_custom_primitive_data=True,
                           primitive_data_index=index)
    # The native 100 cm cylinder is centered on local Z, with its positive cap at the traced hit.
    fade = custom(mat, "Beam transmission along the actual contact segment", """
float metres = saturate(Local.z*.01+.5)*Span;
float nearLoss = saturate(metres/max(1.,Optimal));
float farLoss = smoothstep(Optimal,max(Optimal+1.,Reach),metres);
return saturate(Pulse*(1.-.16*nearLoss)*(1.-.90*farLoss));
""", 1, inputs, -260, 190)
    prop(fade, "OPACITY")
    save(mat)


scorch()
sprites()
beam_core()
ue.log("Range beam core, impact mark and flight sprite materials saved.")
