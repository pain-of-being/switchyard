"""Bake Siltbreak's field materials and nonblocking scenery from its own terrain export."""
from pathlib import Path
import math
import unreal as ue
from ImportRangeLook import asset,node,prop,wire,edit,assets
DEST='/Game/Switchyard/Siltbreak'
SOURCE=Path(__file__).resolve().parents[1]/'ArtSource'/'SiltbreakCanyon'/'Generated'
F1=ue.CustomMaterialOutputType.CMOT_FLOAT1
F2=ue.CustomMaterialOutputType.CMOT_FLOAT2
F3=ue.CustomMaterialOutputType.CMOT_FLOAT3

def custom(mat,description,code,output,inputs,x,y):
    expr=node(mat,ue.MaterialExpressionCustom,x,y,description=description,code=code,output_type=output)
    pins=expr.get_editor_property('inputs')
    if [str(pin.get_editor_property('input_name')) for pin in pins]!=list(inputs):
        pins=[]
        for name in inputs:
            pin=ue.CustomInput()
            pin.set_editor_property('input_name',name)
            pins.append(pin)
        expr.set_editor_property('inputs',pins)
    for name,src in inputs.items():
        wire(src,expr,name)
    return expr

def stone_scan(mat,layer,tex,uv,x,y):
    sample=node(mat,ue.MaterialExpressionTextureSample,x,y,texture=assets.load_asset('/Game/Switchyard/Range/Textures/T_'+layer+'_'+tex),
                sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_NORMAL if tex=='Normal' else ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
    wire(uv,sample,'')
    return sample

def finish(mat):
    edit.recompile_material(mat)
    assets.save_loaded_asset(mat,False)
    return mat

def terrain_material():
    task=ue.AssetImportTask();task.filename=str(SOURCE/'T_SiltGround.png');task.destination_path=DEST
    task.automated=True;task.replace_existing=True;task.save=True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex=assets.load_asset(DEST+'/T_SiltGround')
    tex.set_editor_property('srgb',False);tex.set_editor_property('compression_settings',ue.TextureCompressionSettings.TC_MASKS)
    assets.save_loaded_asset(tex,False)
    mat=asset(DEST,'M_SiltbreakStrata',ue.Material,ue.MaterialFactoryNew())
    pos=node(mat,ue.MaterialExpressionWorldPosition,-1280,0)
    # Overlapping world projections keep scanned detail at a constant scale on steep faces.
    uv=custom(mat,'West face bedding','return P.yz*float2(.00092,.00114)+float2(.23,.65);',F2,{'P':pos},-960,-350)
    uv_ns=custom(mat,'North face bedding','return P.xz*float2(.00092,.00114)+float2(.76,.18);',F2,{'P':pos},-940,-1050)
    uv2=custom(mat,'River gravel','return P.xy*.0028;',F2,{'P':pos},-960,-90)
    uv3=custom(mat,'Broad sediment changes','return float2(P.x*.84+P.y*.54,-P.x*.54+P.y*.84)*.00012;',F2,{'P':pos},-960,130)
    chart=custom(mat,'North-first habitat map','return float2(.5+P.y/201700.,.5-P.x/201700.);',F2,{'P':pos},-960,320)
    zone=node(mat,ue.MaterialExpressionTextureSample,-680,350,texture=tex,sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_MASKS);wire(chart,zone,'')
    cliff=stone_scan(mat,'Scree','Color',uv,-550,-300)
    uv4=custom(mat,'Oblique joint planes','return float2(.83*U.x+.56*U.y,-.56*U.x+.83*U.y)*.41+float2(.31,.69);',F2,{'U':uv},-935,-670)
    coarse=stone_scan(mat,'Scree','Color',uv4,-550,-675)
    cliff_ns=stone_scan(mat,'Scree','Color',uv_ns,-550,-1050)
    uv_ns2=custom(mat,'North face joints','return float2(.83*U.x+.56*U.y,-.56*U.x+.83*U.y)*.41+float2(.65,.19);',F2,{'U':uv_ns},-925,-1275)
    coarse_ns=stone_scan(mat,'Scree','Color',uv_ns2,-550,-1275)
    silt=stone_scan(mat,'Silt','Color',uv2,-550,485)
    gravel=stone_scan(mat,'Wash','Color',uv2,-550,-100)
    mesa=stone_scan(mat,'Mesa','Color',uv2,-550,50)
    aerial=stone_scan(mat,'Aerial','Color',uv3,-550,210)
    base=custom(mat,'Sand beds, exposed ledges and damp alluvium',"""
float3 normal=abs(normalize(cross(ddx(P),ddy(P))));
float rock=1-smoothstep(.57,.92,normal.z);
float ew=normal.x*normal.x, ns=normal.y*normal.y;
float axis=ew/max(ew+ns,.0001);
float3 fine=lerp(Cn,C,axis), coarse=lerp(Bn,B,axis);
float grain=dot(fine,float3(.27,.55,.18));
float mineral=dot(coarse,float3(.27,.55,.18));
float broad=clamp(dot(A,float3(.299,.587,.114))*2.3+.78,.70,1.25);
float3 m=P*.01;
// Broad horizontal rock beds pinch out laterally, leaving suspended lenses of harder stone.
float drift=.5+.5*sin(m.x*.016+m.y*.011+.84*cos(m.y*.023-m.x*.008));
float outcrop=smoothstep(-.80,.62,sin(m.x*.037+m.y*.019+.86*sin(m.y*.061))+.45*cos(m.y*.049-m.x*.018));
float dip=m.z+.042*m.x-.023*m.y+4.1*sin(.023*m.y+.011*m.x)+2.4*sin(.039*m.x-.022*m.y);
float lith=dip*(.218+.050*drift)+.91*sin(dip*.108)+1.33*sin(m.y*.021+m.x*.015)+mineral*2.4;
float lens=smoothstep(-.56,.64,sin(lith));
float ochre=.5+.5*sin(dip*.103+1.8*sin(dip*.051)+1.47*sin(m.x*.029)+1.2*drift);
float3 lithology=lerp(float3(.065,.046,.034),float3(.129,.086,.061),ochre);
lithology=lerp(lithology,float3(.166,.127,.087),(.19+.31*outcrop)*lens);
float bedding=sin(dip*1.47+.91*sin(dip*.63)+.71*sin(m.x*.033+m.y*.029)+mineral*2.4);
float seam=smoothstep(.875,.99,bedding)*(.12+.61*smoothstep(.04,.24,mineral))*(.17+.83*outcrop);
float2 plane=float2((m.x*.81+m.y*.59)/10.5+.12*sin(dip*.31)+.13*sin(m.x*.19),dip/4.3);
float2 cell=floor(plane), q=frac(plane); float nearest=8., next=8.;
[unroll] for(int j=-1;j<=1;j++) { [unroll] for(int i=-1;i<=1;i++) {
    float2 off=float2(i,j), id=cell+off;
    float2 jitter=frac(sin(float2(dot(id,float2(127.1,311.7)),dot(id,float2(269.5,183.3))))*43758.54);
    float2 delta=off+.19+.62*jitter-q;
    float dsq=dot(delta,delta);
    next=min(next,max(nearest,dsq)); nearest=min(nearest,dsq);
} }
float joints=(1.-smoothstep(.016,.095,next-nearest))*(.25+.75*ochre)*(.22+.78*outcrop);
float detail=clamp(.31+1.96*sqrt(max(grain*.65+mineral*.35,0.)),.42,1.73);
float3 ferric=lerp(fine,coarse,.26)*float3(.79,1.09,1.44);
float3 face=lerp(lithology*detail,ferric,.26+.26*outcrop)*(1.-.26*seam-.25*joints);
face*=lerp(float3(.95,.97,.99),float3(1.07,.99,.92),drift);
float ironwash=(1.-outcrop)*smoothstep(.10,.38,mineral)*(.45+.55*ochre);
face=lerp(face,face*float3(.64,.72,.77),ironwash*.58);
float3 dry=lerp(M*float3(.77,1.25,1.45),G*float3(.86,.93,.92),saturate(Zone.r*.85+.16));
float gain=dot(G,float3(.27,.56,.17));
dry*=float3(.54,.60,.62)*clamp(.73+sqrt(max(gain,0.))*.98,.72,1.20);
dry=lerp(dry,dry*float3(.60,.69,.42),Zone.g);
dry=lerp(dry,lerp(float3(.055,.052,.034),S*float3(.51,.55,.46),.78),Zone.b*.86);
return lerp(dry,face,rock)*broad;
""",F3,{'P':pos,'C':cliff,'Cn':cliff_ns,'B':coarse,'Bn':coarse_ns,'S':silt,'M':mesa,'G':gravel,'A':aerial,'Zone':zone},0,0)
    prop(base,'BASE_COLOR')
    norm=stone_scan(mat,'Wash','Normal',uv2,-550,-510)
    cliff_norm=stone_scan(mat,'Scree','Normal',uv,-550,-855)
    normal_ns=stone_scan(mat,'Scree','Normal',uv_ns,-550,-1480)
    n=custom(mat,'Weathered rock and pebble relief','float3 geon=abs(normalize(cross(ddx(P),ddy(P)))); float2 w=geon.xy*geon.xy; float2 r=lerp(Rn.xy,R.xy,w.x/max(w.x+w.y,.0001)); return normalize(float3(lerp(r*.42,N.xy*.54,smoothstep(.49,.88,geon.z)),1));',F3,{'P':pos,'N':norm,'R':cliff_norm,'Rn':normal_ns},0,-240)
    prop(n,'NORMAL')
    gloss=custom(mat,'Silt moisture','return .90-.23*Zone.b;',F1,{'Zone':zone},0,280)
    prop(gloss,'ROUGHNESS')
    return finish(mat)

def canyon_atmosphere(arena):
    """Photographed high clouds fade into a gently dusty horizon over the valley."""
    sky=asset(DEST,'M_SiltbreakSky',ue.Material,ue.MaterialFactoryNew())
    sky.set_editor_property('shading_model',ue.MaterialShadingModel.MSM_UNLIT)
    sky.set_editor_property('two_sided',True)
    sky.set_editor_property('is_sky',True)
    view=node(sky,ue.MaterialExpressionCameraVectorWS,-1000,0)
    sky_uv=custom(sky,'High cloud deck','''float3 d=normalize(-V);
float2 h=float2(d.x*.935+d.y*.355,d.y*.935-d.x*.355);
return normalize(float3(h,max(d.z*.82+.155,.14)));''',F3,{'V':view},-730,100)
    cloud=node(sky,ue.MaterialExpressionTextureSample,-490,115,texture=assets.load_asset('/Game/Switchyard/Range/Textures/T_QuarrySky'),sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    wire(sky_uv,cloud,'')
    color=custom(sky,'Daylight through airborne silt','''
float3 d=normalize(-V);float altitude=saturate(d.z);
float3 dust=float3(.335,.352,.357), zenith=float3(.097,.171,.263);
float3 air=lerp(dust,zenith,smoothstep(-.045,.48,altitude));
float luma=dot(Cloud,float3(.26,.56,.18));
float puff=smoothstep(.31,.95,luma);
float wisps=smoothstep(.055,.29,altitude)*(.40+.20*altitude);
air=lerp(air,lerp(air*.92,float3(.49,.51,.51),puff),wisps);
float3 moon=normalize(float3(-.974,-.22,.216));
float facing=dot(d,moon);float3 off=d-facing*moon;float r=length(off)/.055;
float disc=step(0.,facing)*(1.-smoothstep(.97,1.,r));
float3 sphere=normalize(off/.055+moon*sqrt(saturate(1.-r*r)));
float phase=saturate(dot(sphere,normalize(float3(-.20,-.83,.52))));
float mare=.85+.11*sin(8.3*sphere.z+3.*sin(sphere.y*4.))*sin(6.1*sphere.y);
air=lerp(air,max(air+float3(.015,.016,.015),float3(.72,.694,.623)*mare),disc*phase*.49);
float sun=saturate(dot(d,normalize(float3(-.49,-.63,.60))));
return air+float3(1.,.84,.59)*(.62*pow(sun,186.)+3.*smoothstep(.99975,.99994,sun));
''',F3,{'V':view,'Cloud':cloud},-135,10)
    prop(color,'EMISSIVE_COLOR')
    mat=finish(sky)
    for comp in arena.get_components_by_class(ue.StaticMeshComponent):
        if comp.get_name()=='CanyonSky':comp.set_material(0,mat)
    sun=arena.get_component_by_class(ue.DirectionalLightComponent)
    if sun:
        sun.set_intensity(2.35)
        sun.set_light_color(ue.LinearColor(1.,.879,.740,1.))
    ambient=arena.get_component_by_class(ue.SkyLightComponent)
    if ambient:ambient.set_intensity(.46)
    haze=arena.get_component_by_class(ue.ExponentialHeightFogComponent)
    if haze:
        haze.set_fog_density(.007)
        haze.set_start_distance(18000.)
        haze.set_fog_max_opacity(.46)
        haze.set_fog_inscattering_color(ue.LinearColor(.32,.35,.37,1.))


def dressing_materials():
    mat=asset(DEST,'M_SiltField',ue.Material,ue.MaterialFactoryNew())
    mat.set_editor_property('two_sided',True)
    color=node(mat,ue.MaterialExpressionVertexColor,-280,0)
    prop(color,'BASE_COLOR');rough=node(mat,ue.MaterialExpressionConstant,-280,145,r=.86);prop(rough,'ROUGHNESS')
    edit.set_material_usage(mat,ue.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    finish(mat)
    water=asset(DEST,'M_SiltWater',ue.Material,ue.MaterialFactoryNew())
    water.set_editor_property('two_sided',True)
    water.set_editor_property('blend_mode',ue.BlendMode.BLEND_TRANSLUCENT)
    water.set_editor_property('translucency_lighting_mode',ue.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    pos=node(water,ue.MaterialExpressionWorldPosition,-650,45)
    tim=node(water,ue.MaterialExpressionTime,-650,230)
    shade=custom(water,'Shallow silt water',"""float sandy=.5+.5*sin(P.x*.0017+2.*sin(P.y*.0011));
return lerp(float3(.009,.017,.015),float3(.030,.034,.020),sandy);""",F3,{'P':pos},-290,10)
    prop(shade,'BASE_COLOR')
    ripple=custom(water,'Wind across the ford',"""float warped=P.y*.010+P.x*.0072+.33*sin(P.y*.0038+P.x*.0016)+.28*cos(P.y*.0027-P.x*.0041);
float phase=.85*sin(warped*.117+T*.19)+1.27*cos(P.y*.0012-P.x*.0006);
float r1=cos(warped*2.0+phase+T*1.16),r2=sin(warped*3.49+P.x*.006-phase*1.53+T*.78);
float r3=cos(P.x*.039-P.y*.023+1.5*sin(warped*.141)-T*.41);
return normalize(float3(.004*r1+.0044*r2+.0021*r3,.0101*r1+.0072*r2-.0035*r3,1));""",F3,{'P':pos,'T':tim},-290,245)
    prop(ripple,'NORMAL')
    view=node(water,ue.MaterialExpressionCameraVectorWS,-680,790)
    ray=custom(water,'River sky reflection','''float3 r=reflect(-normalize(V),normalize(float3(N.xy*1.65,N.z)));
return normalize(float3(.935*r.x+.355*r.y,.935*r.y-.355*r.x,max(.10,r.z*.81+.10)));''',
               F3,{'V':view,'N':ripple},-390,790)
    environment=node(water,ue.MaterialExpressionTextureSample,-120,730,texture=assets.load_asset('/Game/Switchyard/Range/Textures/T_QuarrySky'),sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    wire(ray,environment,'')
    reflected=custom(water,'Dark near-bank reflection and rippled sky','''
float3 v=normalize(V); float f=pow(1.-saturate(dot(v,N)),3.0);
float cloud=saturate((dot(H,float3(.26,.55,.19))-.21)*1.08);
float horizon=smoothstep(.08,.36,v.z);
float3 sky=lerp(float3(.038,.044,.030),float3(.077,.102,.116),horizon);
sky+=cloud*float3(.035,.039,.041);
return f*sky*(.82+.22*(N.x*11.+N.y*9.));
''',F3,{'V':view,'N':ripple,'H':environment,'P':pos,'T':tim},160,760)
    prop(reflected,'EMISSIVE_COLOR')
    fade=node(water,ue.MaterialExpressionDepthFade,-275,618,opacity_default=.92,fade_distance_default=40.)
    prop(fade,'OPACITY')
    prop(node(water,ue.MaterialExpressionConstant,-290,425,r=.72),'ROUGHNESS')
    prop(node(water,ue.MaterialExpressionConstant,-290,525,r=.023),'SPECULAR')
    return mat,finish(water)

def dress_siltbreak(layout,world,heights):
    field,water=dressing_materials()
    pipe=ue.InterchangeGenericAssetsPipeline()
    pipe.common_meshes_properties.bake_meshes=False;pipe.mesh_pipeline.collision=False
    pipe.mesh_pipeline.build_nanite=False;pipe.material_pipeline.import_materials=False
    pipe.use_source_name_for_asset=False
    manager=ue.InterchangeManager.get_interchange_manager_scripted();opts=ue.ImportAssetParameters()
    opts.is_automated=True;opts.replace_existing=True;opts.override_pipelines=[ue.SoftObjectPath(pipe.get_path_name())]
    manager.import_asset(DEST,manager.create_source_data(str(SOURCE/'SiltbreakDressing.glb')),opts)
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    for part in ('Rushes','Shale','Spearleaf','Water'):
        name='SM_Silt'+part
        mesh=assets.load_asset(DEST+'/'+name)
        if not isinstance(mesh,ue.StaticMesh) or mesh.get_num_triangles(0)==0:raise RuntimeError('Missing Siltbreak dressing '+name)
        for i in range(len(mesh.static_materials)):mesh.set_material(i,water if part=='Water' else field)
        assets.save_loaded_asset(mesh,False)
        obj=actors.spawn_actor_from_class(ue.StaticMeshActor,ue.Vector(0,0,0))
        obj.set_actor_label('Siltbreak '+part)
        comp=obj.static_mesh_component;comp.set_static_mesh(mesh);comp.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)
        comp.set_cast_shadow(part!='Water');obj.set_actor_enable_collision(False)
    from SiltbreakField import plant_field_and_rock
    plant_field_and_rock(DEST,field,world,heights,layout)
    ue.log('Siltbreak original dressing baked')
    rock=assets.load_asset('/Game/Switchyard/Range/Meshes/SM_TalusA')
    if rock and layout.get('talus_dressing'):
        bb=rock.get_bounding_box()
        mesh_size=bb.max-bb.min
        mesh_origin=(bb.min+bb.max)*.5
        for k,skin in enumerate(layout['talus_dressing']):
            de,dn=skin['xy']
            yaw=skin['yaw_degrees']
            sx,sy,sz=[100*v/max(float(dim),1.) for v,dim in zip(skin['size_m'],(mesh_size.x,mesh_size.y,mesh_size.z))]
            rad=math.radians(yaw)
            dx=mesh_origin.x*sx;dy=mesh_origin.y*sy
            loc=ue.Vector(100*dn-dx*math.cos(rad)+dy*math.sin(rad),100*de-dx*math.sin(rad)-dy*math.cos(rad),100*skin['height_m']-mesh_origin.z*sz)
            obj=actors.spawn_actor_from_class(ue.StaticMeshActor,loc,ue.Rotator(yaw=yaw))
            obj.set_actor_label('Gravel fan cobble '+str(k+1));obj.static_mesh_component.set_static_mesh(rock)
            obj.set_actor_scale3d(ue.Vector(sx,sy,sz));obj.static_mesh_component.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)
            obj.set_actor_enable_collision(False)
