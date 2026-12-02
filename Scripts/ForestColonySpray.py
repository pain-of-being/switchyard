"""Draw the native Forest splash/mist atlases on soft, view-facing, world-sized emitters."""

import unreal as ue

from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire


# One quad for each original sub-emitter. Sample a bounded set of its live particles together,
# so the whole 2017 mist bank does not require a Niagara system or an actor for every droplet.
SPRITES = """
float2 p=float2(U.x-.5,.5-U.y)*(2.*Spread.w);
float seed=frac(dot(P.xy*.0001,float2(.7548777,.5698403)));
float2 dx=ddx(U)*Spread.w, dy=ddy(U)*Spread.w;
float4 accum=0;
[unroll] for(int i=0;i<8;i++){
    if(i>=Motion.w) break;
    float id=i+seed*11.;
    float4 r=frac(sin(id*float4(17.17,23.08,73.57,41.8)+float4(.19,.92,.57,.35))*4378.5453);
    float life=max(.1,Motion.x*(.82+.18*r.x));
    float age=frac(T/life+r.w);
    float t=age*life, g=Motion.z, drag=Spread.z, v=Motion.y*(.78+.22*r.y);
    float lift=drag>.001?(v+g/max(drag,.001))*(1.-exp(-drag*t))/max(drag,.001)-g*t/max(drag,.001):v*t-.5*g*t*t;
    float2 offset=(r.xy*2.-1.)*Spread.xy+float2((r.z*2.-1.)*v*.30*min(t,1.),lift);
    float radius=max(.05,Look.x*(.82+.18*r.y)*lerp(.35,1.,smoothstep(0.,.75,age)));
    float2 q=(p-offset)/radius;
    if(max(abs(q.x),abs(q.y))>=1.) continue;
    float frame=Grid.z+floor(r.z*Extra.x)*Grid.w+min(Grid.w-1.,floor(age*Grid.w));
    float2 tile=float2(fmod(frame,Grid.x),floor(frame/Grid.x));
    float2 at=(tile+clamp(float2(.5+.5*q.x,.5-.5*q.y),.003,.997))/Grid.xy;
    float4 src=Texture2DSampleGrad(AtlasTex,AtlasTexSampler,at,dx/(radius*Grid.xy),dy/(radius*Grid.xy));
    float fade=smoothstep(0.,.14,age)*(1.-smoothstep(.60,1.,age));
    float a=saturate(src.a*Look.y*fade);
    accum.rgb+=(1.-accum.a)*a*src.rgb;
    accum.a+=(1.-accum.a)*a;
}
float viewFade=1.-smoothstep(100000.,150000.,length(Cam-P));
return float4(accum.rgb/max(accum.a,.00001)*Tint.rgb,accum.a*viewFade);
"""


def _v(values):
    return ue.LinearColor(*(list(values) + [0.0] * 4)[:4])


def _master(mats, atlas, additive):
    name = "M_ForestSprayAdd" if additive else "M_ForestSpray"
    mat = asset(mats, name, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_ADDITIVE if additive else ue.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)
    position = node(mat, ue.MaterialExpressionActorPositionWS, -1320, -460)
    camera = node(mat, ue.MaterialExpressionCameraPositionWS, -1320, -320)
    clock = node(mat, ue.MaterialExpressionTime, -1320, -200)
    uv = node(mat, ue.MaterialExpressionTextureCoordinate, -1320, -70)
    tex = node(mat, ue.MaterialExpressionTextureObjectParameter, -1320, 80, parameter_name="Atlas",
               texture=atlas, sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
    inputs = dict(U=uv, Cam=camera, P=position, T=clock, AtlasTex=tex)
    # Vector parameter's default output is RGB. Append its separate A pin for the four-component inputs.
    for i, key in enumerate(("Motion", "Spread", "Grid", "Extra", "Look", "Tint")):
        y = 235 + i * 155
        param = node(mat, ue.MaterialExpressionVectorParameter, -1320, y,
                     parameter_name=key, default_value=_v([1, 1, 1, 1]))
        if key in ("Motion", "Spread", "Grid"):
            rgba = node(mat, ue.MaterialExpressionAppendVector, -990, y)
            wire(param, rgba, "A")
            wire(param, rgba, "B", "A")
            inputs[key] = rgba
        else:
            inputs[key] = param
    rgba = custom(mat, "Animated donor spray atlas", SPRITES, ue.CustomMaterialOutputType.CMOT_FLOAT4,
                  inputs, -640, -90)
    rgb = node(mat, ue.MaterialExpressionComponentMask, -305, -155, r=True, g=True, b=True)
    a = node(mat, ue.MaterialExpressionComponentMask, -305, 45, r=False, g=False, b=False, a=True)
    wire(rgba, rgb, "")
    wire(rgba, a, "")
    soft = node(mat, ue.MaterialExpressionDepthFade, -90, 105, fade_distance_default=65.0)
    wire(a, soft, "")
    prop(rgb, "EMISSIVE_COLOR")
    prop(soft, "OPACITY")
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat, False):
        raise RuntimeError("Could not save " + mat.get_path_name())
    return mat


def finishes(survey, images, mats, finish_instance):
    styles = survey["water"]["forest"]["spray"]["styles"]
    first = images[next(iter(styles.values()))["texture"]]
    parents = {mode: _master(mats, first, mode) for mode in (False, True)}
    sky = survey["lighting"]["sky"]
    result = {}
    for label, s in styles.items():
        cols, rows, start, variants, frames = s["atlas"]
        # Preserve opacity per particle while representing the largest of the old 48-particle clouds
        # with eight sampled sprites. Fractional alpha accumulates as transmission.
        alpha = 1.0 - (1.0 - min(s["alpha"], 1.0)) ** (s["count"] / s["samples"])
        diff, emit = s["light"]
        tint = [c * (emit + diff * (ambient + .5)) for c, ambient in zip(s["color"], sky)]
        params = dict(Atlas=images[s["texture"]], Grid=_v([cols, rows, start, frames]), Extra=_v([variants]),
                      Tint=_v(tint), Look=_v([s["size"], alpha]), Spread=_v([*s["spread"], s["drag"], max(s["half_extent"])]),
                      Motion=_v([s["life"], s["speed"], s["gravity"], s["samples"]]))
        result[label] = finish_instance(label, parents[s["additive"]], params)
    return result


def _blueprint(base):
    path = base + "/BP_ForestWaterSpray"
    if assets.does_asset_exist(path):
        return assets.load_asset(path).generated_class()
    factory = ue.BlueprintFactory()
    factory.set_editor_property("parent_class", ue.Actor)
    bp = tools.create_asset("BP_ForestWaterSpray", base, ue.Blueprint, factory)
    subsystem = ue.get_engine_subsystem(ue.SubobjectDataSubsystem)
    root = subsystem.k2_gather_subobject_data_for_blueprint(bp)[0]
    _, error = subsystem.add_new_subobject(ue.AddNewSubobjectParams(
        parent_handle=root, new_class=ue.MaterialBillboardComponent, blueprint_context=bp))
    if str(error):
        raise RuntimeError(str(error))
    ue.BlueprintEditorLibrary.compile_blueprint(bp)
    if not assets.save_loaded_asset(bp, False):
        raise RuntimeError("Could not save " + bp.get_path_name())
    return bp.generated_class()


def place(survey, base, mats, spawn):
    data = survey["water"]["forest"]["spray"]
    actor_class = _blueprint(base)
    styles = {k: assets.load_asset(mats + "/" + k) for k in data["styles"]}
    for e in data["emitters"]:
        label = f"Forest waterfall {e['entity']} {e['source_child']}"
        actor = spawn(actor_class, label, "Native2017WaterSpray")
        actor.set_actor_location(ue.Vector(*e["cm"]), False, False)
        c = actor.get_component_by_class(ue.MaterialBillboardComponent)
        c.set_collision_profile_name("NoCollision")
        c.set_cast_shadow(False)
        c.set_cull_distance(150000.0)
        radius_cm = 100.0 * max(data["styles"][e["style"]]["half_extent"]) * e["scale"]
        c.add_element(styles[e["style"]], None, False, radius_cm, radius_cm, None)
        installed = actor.get_component_by_class(ue.MaterialBillboardComponent)
        if len(installed.get_editor_property("elements")) != 1:
            raise RuntimeError("Missing live spray element on " + label)
    ue.log(f"Forest Colony spray: {len(data['emitters'])} placed native sub-emitters, {len(styles)} styles")
