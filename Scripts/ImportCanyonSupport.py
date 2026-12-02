"""Build the shared sky, metal finish, and jump jet assets used by the range."""
from pathlib import Path
import sys
import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, node, wire, prop, custom, edit, assets

SOURCE = Path(__file__).resolve().parents[1] / "ArtSource" / "Canyon"
DEST = "/Game/Switchyard/Canyon"


def save(mat):
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat, False)
    return mat


def build_shared_materials():
    metal=asset(DEST,"M_CanyonAlloy",ue.Material,ue.MaterialFactoryNew())
    prop(node(metal,ue.MaterialExpressionConstant3Vector,-200,-160,constant=ue.LinearColor(.13,.119,.105,1)),"BASE_COLOR")
    prop(node(metal,ue.MaterialExpressionConstant,-200,30,r=.65),"METALLIC")
    prop(node(metal,ue.MaterialExpressionConstant,-200,160,r=.69),"ROUGHNESS")
    save(metal)
    plume=asset(DEST,"M_JetExhaust",ue.Material,ue.MaterialFactoryNew())
    plume.set_editor_property("shading_model",ue.MaterialShadingModel.MSM_UNLIT)
    plume.set_editor_property("blend_mode",ue.BlendMode.BLEND_ADDITIVE)
    plume.set_editor_property("two_sided",True)
    uv=node(plume,ue.MaterialExpressionTextureCoordinate,-720,-80)
    clock=node(plume,ue.MaterialExpressionTime,-720,90)
    emission=custom(plume,"Exhaust core and expanding flame","""
float tip=saturate(1-U.y);
float pulse=.84+.16*sin(T*52.+U.x*18.+tip*13.);
return lerp(float3(.20,.58,1.),float3(1.,.29,.07),tip*.6)*pulse*(1.0+2.0*tip);
""",ue.CustomMaterialOutputType.CMOT_FLOAT3,{"U":uv,"T":clock},-270,-100)
    prop(emission,"EMISSIVE_COLOR")
    prop(node(plume,ue.MaterialExpressionConstant,-200,85,r=.50),"OPACITY")
    save(plume)

    sky=asset(DEST,"M_CanyonSky",ue.Material,ue.MaterialFactoryNew())
    sky.set_editor_property("shading_model",ue.MaterialShadingModel.MSM_UNLIT)
    sky.set_editor_property("two_sided",True)
    sky.set_editor_property("is_sky",True)
    view=node(sky,ue.MaterialExpressionCameraVectorWS,-950,-200)
    invert=node(sky,ue.MaterialExpressionMultiply,-750,-200,const_b=-1.)
    wire(view,invert,"A")
    cloud=node(sky,ue.MaterialExpressionTextureSample,-520,90,texture=assets.load_asset("/Game/Switchyard/Range/Textures/T_QuarrySky"),
               sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    wire(invert,cloud,"")
    skycolor=custom(sky,"Clear morning sky and distant satellite","""
float3 v=normalize(D); float h=saturate(v.z);
float3 sky=lerp(float3(.34,.299,.26),float3(.073,.205,.39),smoothstep(-.08,.48,h));
sky=sky*(.94+.10*saturate(dot(HDR,float3(.25,.5,.25))*.27));
float3 m=normalize(float3(.963,-.18,.185));
float a=dot(v,m); float r=.126;
float3 tangent=v-m*a; float q=length(tangent)/r;
float disc=(1-smoothstep(.987,1.,q))*step(0.,a);
float3 surface=normalize(tangent/r+m*sqrt(saturate(1.-q*q)));
float lit=saturate(dot(surface,normalize(float3(.14,-.78,.60))));
float2 map=float2(dot(surface,normalize(cross(m,float3(0,0,1)))),surface.z);
float craters=1.;
[unroll] for(int j=0;j<3;j++){
    float2 cell=map*(3.7+j*j*3.2)+float2(5.3,29.4)*j;
    float2 id=floor(cell);
    float2 jitter=frac(sin(float2(dot(id,float2(17.1,71.7)),dot(id,float2(39.4,21.6))))*21527.51);
    float d=length(frac(cell)-.5-(jitter-.5)*.32)/(.12+.17*jitter.x);
    craters+=(-.12*(1-smoothstep(.2,.94,d))+.085*(1-smoothstep(.0,.19,abs(d-.9))))/(1.+.6*j);
}
craters-=.12*smoothstep(.18,.70,sin(surface.y*9.+sin(surface.z*7.))*sin(surface.z*8.-surface.y*3.));
sky=lerp(sky,lerp(sky*.90,float3(.78,.77,.71)*craters,.70*lit),disc);
float sun=saturate(dot(v,normalize(float3(-.48,-.61,.63))));
return sky+float3(1.0,.86,.65)*(pow(sun,320.)*.48+smoothstep(.99968,.99991,sun)*4.);
""",ue.CustomMaterialOutputType.CMOT_FLOAT3,{"D":invert,"HDR":cloud},-160,-150)
    prop(skycolor,"EMISSIVE_COLOR")
    save(sky)


def import_jet_sound():
    task = ue.AssetImportTask()
    task.filename = str(SOURCE / "JetThrust.wav")
    task.destination_path = DEST
    task.automated = True
    task.replace_existing = True
    task.save = True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    thrust = assets.load_asset(DEST + "/JetThrust")
    thrust.set_editor_property("looping", True)
    assets.save_loaded_asset(thrust, False)


build_shared_materials()
import_jet_sound()
