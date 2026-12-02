"""Build the cockpit vision post-process material with a depth-tested thermal return."""

import unreal as ue

folder = "/Game/Switchyard/Chassis"
name = "M_CockpitOptics"
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)
edit = ue.MaterialEditingLibrary
material = assets.load_asset(f"{folder}/{name}") if assets.does_asset_exist(f"{folder}/{name}") else ue.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, ue.Material, ue.MaterialFactoryNew())
material.set_editor_property("material_domain", ue.MaterialDomain.MD_POST_PROCESS)


def node(cls, x, y, **properties):
    expr = next((item for item in edit.get_material_expressions(material)
                 if isinstance(item, cls) and tuple(edit.get_material_expression_node_position(item)) == (x, y)), None)
    if not expr:
        expr = edit.create_material_expression(material, cls, x, y)
    for key, value in properties.items():
        expr.set_editor_property(key, value)
    return expr

inputs = {}
for i, (param, id_name) in enumerate((
    ("Scene", "PPI_POST_PROCESS_INPUT0"), ("Depth", "PPI_SCENE_DEPTH"),
    ("MarkedDepth", "PPI_CUSTOM_DEPTH"), ("Marked", "PPI_CUSTOM_STENCIL")
)):
    inputs[param] = node(ue.MaterialExpressionSceneTexture, -600, 150*i, scene_texture_id=getattr(ue.SceneTextureId, id_name))

inputs["Mode"] = node(ue.MaterialExpressionScalarParameter, -600, 630, parameter_name="Mode", default_value=1.0)
expr = node(ue.MaterialExpressionCustom, -210, 0, description="Cockpit image intensifier and thermal sensor",
    output_type=ue.CustomMaterialOutputType.CMOT_FLOAT3, code="""
float lum = dot(max(Scene.rgb, 0), float3(.2126,.7152,.0722));
float value = saturate(lum / (.4 + lum));
float visible = step(.5, Marked.r) * step(MarkedDepth.r, Depth.r + 3.0);
float background = .065 + .33 * value;
float heat = saturate(Marked.r / 255.0);
float signature = lerp(background, saturate(.13 + .97 * heat + .12 * value), visible);
float3 thermal = float3(signature * .94, signature * .98, signature);
float gain = pow(saturate(lum), .72);
float3 night = lerp(float3(.014,.048,.024), float3(.52,.88,.59), gain);
return Mode < 1.5 ? thermal : night;
""")
pins = []
for param in inputs:
    pin = ue.CustomInput()
    pin.set_editor_property("input_name", param)
    pins.append(pin)
expr.set_editor_property("inputs", pins)
for param, src in inputs.items():
    if not edit.connect_material_expressions(src, "", expr, param):
        raise RuntimeError(param)
if not edit.connect_material_property(expr, "", ue.MaterialProperty.MP_EMISSIVE_COLOR):
    raise RuntimeError("Missing output")
edit.recompile_material(material)
assets.save_loaded_asset(material, False)
ue.log("Switchyard cockpit optics imported.")
