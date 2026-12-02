"""Bake the locally converted Canyon Network into a separate playable Unreal level.

Run through UnrealEditor-Cmd after converting the local client data.
"""
import json
from pathlib import Path
import re
import struct
import sys

import unreal as ue
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, assets, custom, edit, node, prop, tools, wire

ROOT = Path(__file__).resolve().parents[1]
COMMAND_LINE = ue.SystemLibrary.get_command_line()
CLASSIC = re.search(r"(?:^|\s)-Canyon2017(?:\s|$)",COMMAND_LINE,re.I) is not None
INPUT = ROOT / "Saved" / ("ClassicCanyon2017" if CLASSIC else "RetailCanyonPort")
GROUND = INPUT / "Ground"
BASE = "/Game/LocalPlaytests/" + ("ClassicCanyon2017" if CLASSIC else "CanyonNetwork")
LEVEL = "/Game/LocalPlaytests/" + ("CanyonNetwork2017" if CLASSIC else "CanyonNetworkRetail")
MATS = BASE + "/Materials"
TEX = BASE + "/Textures"
GEO = BASE + "/Geometry"
survey = json.loads((GROUND/"Survey.json").read_text())
if CLASSIC and survey.get("level_sha256")!="d015fa54f2c7b414ab320047d1591f007a1647679929cb115da252a958320895":
    raise ValueError("The classic level requires the October 2017 survey")


def texture(path, linear=False, ui=False):
    output=ROOT/"Content"/TEX.removeprefix("/Game/")/(path.stem+".uasset")
    if output.is_file() and output.stat().st_mtime>=path.stat().st_mtime:
        return assets.load_asset(TEX+"/"+path.stem)
    task=ue.AssetImportTask()
    task.filename=str(path)
    task.destination_path=TEX
    task.automated=True
    task.replace_existing=True
    task.save=True
    tools.import_asset_tasks([task])
    tex=assets.load_asset(TEX+"/"+path.stem)
    if not isinstance(tex,ue.Texture2D):
        raise ValueError(f"Failed to import {path}")
    if linear:
        tex.set_editor_property("srgb",False)
        tex.set_editor_property("compression_settings",ue.TextureCompressionSettings.TC_MASKS)
    if ui:
        tex.set_editor_property("lod_group",ue.TextureGroup.TEXTUREGROUP_UI)
        tex.set_editor_property("compression_settings",ue.TextureCompressionSettings.TC_EDITOR_ICON)
    assets.save_loaded_asset(tex,False)
    return tex


def rgb_param(mat,name,value,x,y):
    return node(mat,ue.MaterialExpressionVectorParameter,x,y,parameter_name=name,default_value=ue.LinearColor(*value))


def ground_materials():
    texture(GROUND/"T_RetailChart.png",ui=True)
    cover=texture(GROUND/"T_RetailCover.png",linear=not CLASSIC)
    if CLASSIC and not cover.get_editor_property("srgb"):
        cover.set_editor_property("compression_settings",ue.TextureCompressionSettings.TC_DEFAULT)
        cover.set_editor_property("srgb",True)
        assets.save_loaded_asset(cover,False)
    detail={name:texture(GROUND/f"T_Retail{name}.png") for name in survey["layers"]}
    master=asset(MATS,"M_RetailGround",ue.Material,ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(master)
    world=node(master,ue.MaterialExpressionWorldPosition,-1200,-120)
    uv=custom(master,"North-up terrain cover","return float2(.5+P.y/409600.,.5-P.x/409600.);",
              ue.CustomMaterialOutputType.CMOT_FLOAT2,{"P":world},-930,-320)
    sampler=ue.MaterialSamplerType.SAMPLERTYPE_COLOR if CLASSIC else ue.MaterialSamplerType.SAMPLERTYPE_MASKS
    base=node(master,ue.MaterialExpressionTextureSample,-620,-350,texture=cover,sampler_type=sampler)
    wire(uv,base,"")
    scale=rgb_param(master,"Repeat",(.05,.05,0.,1.),-1200,85)
    uv_detail=custom(master,"Detail texture scale in metres","""float3 n=abs(cross(ddx(P),ddy(P)));
float3 q=P*.01+float3(2048.,2048.,180.);
float2 uv=n.z>=max(n.x,n.y)?q.yx:(n.x>=n.y?q.yz:q.xz);
return uv*S.xy;""",ue.CustomMaterialOutputType.CMOT_FLOAT2,{"P":world,"S":scale},-930,0)
    small=node(master,ue.MaterialExpressionTextureSampleParameter2D,-620,10,parameter_name="Detail",
               texture=detail["Layer00"],sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
    wire(uv_detail,small,"")
    average=rgb_param(master,"Mean",(.2,.2,.2,1.),-620,250)
    col=custom(master,"Retail cover with local surface grain",
               "return saturate(Base*clamp(pow(max(Detail,.0001)/max(Mean,.004),.54),.45,2.1));",
               ue.CustomMaterialOutputType.CMOT_FLOAT3,{"Base":base,"Detail":small,"Mean":average},-250,-140)
    prop(col,"BASE_COLOR")
    prop(node(master,ue.MaterialExpressionConstant,-150,140,r=.91),"ROUGHNESS")
    prop(node(master,ue.MaterialExpressionConstant,-150,235,r=.15),"SPECULAR")
    edit.recompile_material(master)
    assets.save_loaded_asset(master,False)
    for name,layer in survey["layers"].items():
        mi=asset(MATS,"MI_"+name,ue.MaterialInstanceConstant,ue.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(mi,master)
        edit.set_material_instance_texture_parameter_value(mi,"Detail",detail[name])
        edit.set_material_instance_vector_parameter_value(mi,"Repeat",ue.LinearColor(layer["u"],layer["v"],0,1))
        mean=[((c+.055)/1.055)**2.4 if c>.04045 else c/12.92 for c in layer["mean"]]
        edit.set_material_instance_vector_parameter_value(mi,"Mean",ue.LinearColor(*mean,1))
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi,False)


def glb_header(path):
    with path.open("rb") as f:
        magic,version,total,length,kind=struct.unpack("<4sIII4s",f.read(20))
        if magic!=b"glTF" or version!=2 or total!=path.stat().st_size or kind!=b"JSON":
            raise ValueError(f"Incomplete glTF: {path}")
        return json.loads(f.read(length))


def split_proxies(source):
    doc=glb_header(source)
    data=source.read_bytes()
    tail=data[20+struct.unpack_from("<I",data,12)[0]:]
    prepared=INPUT/"Prepared"
    prepared.mkdir(exist_ok=True)
    paths=[]
    for index,slot in enumerate(doc["materials"]):
        name=slot["name"]
        meshes=[]
        for original in doc["meshes"]:
            primitives=[p for p in original["primitives"] if p["material"]==index]
            if primitives:
                meshes.append({"name":original["name"].replace("_Collision_","_"+name+"_"),"primitives":primitives})
        if not meshes: continue
        nodes=[{"name":m["name"],"mesh":i} for i,m in enumerate(meshes)]
        child=dict(doc,meshes=meshes,nodes=nodes,scenes=[{"nodes":list(range(len(nodes)))}],scene=0)
        head=json.dumps(child,separators=(",",":")).encode()
        head+=b" "*(-len(head)%4)
        target=prepared/(name+".glb")
        target.write_bytes(struct.pack("<4sIII4s",b"glTF",2,20+len(head)+len(tail),len(head),b"JSON")+head+tail)
        paths.append(target)
    return paths


def meshes(path,materials,solid,destination=GEO):
    doc=glb_header(path)
    pipe=ue.InterchangeGenericAssetsPipeline()
    pipe.common_meshes_properties.bake_meshes=False
    pipe.mesh_pipeline.combine_static_meshes_behavior=ue.InterchangeCombineStaticMeshesBehavior.DO_NOT_COMBINE
    pipe.mesh_pipeline.import_skeletal_meshes=False
    pipe.mesh_pipeline.collision=False
    pipe.mesh_pipeline.build_nanite=False
    pipe.material_pipeline.import_materials=False
    pipe.use_source_name_for_asset=False
    manager=ue.InterchangeManager.get_interchange_manager_scripted()
    args=ue.ImportAssetParameters()
    args.is_automated=True
    args.replace_existing=True
    args.override_pipelines=[ue.SoftObjectPath(pipe.get_path_name())]
    if not manager.import_asset(destination,manager.create_source_data(str(path)),args):
        raise RuntimeError(f"Unreal failed to read {path.name}")
    for model in doc["meshes"]:
        name=model["name"]
        mesh=assets.load_asset(destination+"/"+name)
        if not isinstance(mesh,ue.StaticMesh) or mesh.get_num_triangles(0)<=0:
            raise RuntimeError("Missing imported mesh "+name)
        for i,slot in enumerate(mesh.static_materials):
            finish=materials[str(slot.material_slot_name)]
            if not finish: raise ValueError("Missing finish for "+str(slot.material_slot_name))
            mesh.set_material(i,finish)
        if solid:
            body=mesh.get_editor_property("body_setup")
            body.set_editor_property("collision_trace_flag",ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
            body.set_editor_property("double_sided_geometry",True)
        if name=="CN_Ground_0_0":
            for key,site in survey["sites"].items():
                socket=mesh.find_socket(key)
                if not socket:
                    socket=ue.StaticMeshSocket(outer=mesh)
                    socket.set_editor_property("socket_name",key)
                    mesh.add_socket(socket)
                socket.set_editor_property("relative_location",ue.Vector(*site["location"]))
                socket.set_editor_property("relative_rotation",ue.Rotator(yaw=site["yaw"]))
        assets.save_loaded_asset(mesh,False)
    ue.log(f"Retail port imported {path.name} | {len(doc['meshes'])} static meshes")


def scenery_materials():
    return {"Stone":assets.load_asset("/Game/Switchyard/Range/Materials/MI_YardCliff"),
            "Alloy":assets.load_asset("/Game/Switchyard/Canyon/M_CanyonAlloy"),
            "Proxy":assets.load_asset("/Engine/EngineMaterials/DefaultMaterial"),
            "Blocker":assets.load_asset("/Engine/EngineMaterials/DefaultMaterial")}


def textured_materials(folder, materials):
    defs=json.loads((folder/"Materials.json").read_text())["slots"]
    images={name:texture(folder/name) for name in sorted({spec["diffuse"] for spec in defs.values() if spec.get("diffuse")})}
    base_image=next(iter(images.values()))
    masters={}
    prefix="M_RetailMission" if folder.name=="MissionScenery" else "M_RetailBrush"
    kinds=["","Masked"]
    if CLASSIC and any(spec.get("backlight") for spec in defs.values()):
        kinds.append("Foliage")
    for kind in kinds:
        parent=asset(MATS,prefix+kind,ue.Material,ue.MaterialFactoryNew())
        edit.delete_all_material_expressions(parent)
        uv=node(parent,ue.MaterialExpressionTextureCoordinate,-1080,-140)
        scale=rgb_param(parent,"Repeat",(1,1,0,1),-1080,40)
        tiled=custom(parent,"Authored UV repeat","return UV*Scale.xy;",ue.CustomMaterialOutputType.CMOT_FLOAT2,
                     {"UV":uv,"Scale":scale},-830,-100)
        source=node(parent,ue.MaterialExpressionTextureSampleParameter2D,-620,-110,parameter_name="Image",texture=base_image,
                    sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
        wire(tiled,source,"")
        tint=rgb_param(parent,"Tint",(1,1,1,1),-540,90)
        color=custom(parent,"Diffuse tint","return Image*Tint;",ue.CustomMaterialOutputType.CMOT_FLOAT3,{"Image":source,"Tint":tint},-270,-140)
        prop(color,"BASE_COLOR")
        prop(node(parent,ue.MaterialExpressionScalarParameter,-260,70,parameter_name="Roughness",default_value=.83),"ROUGHNESS")
        if kind:
            parent.set_editor_property("blend_mode",ue.BlendMode.BLEND_MASKED)
            parent.set_editor_property("two_sided",True)
            if kind=="Foliage":
                parent.set_editor_property("shading_model",ue.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
                back=rgb_param(parent,"Backlight",(1,1,1,1),-540,365)
                transmitted=custom(parent,"Leaf backlight","return Image * Backlight.rgb;",ue.CustomMaterialOutputType.CMOT_FLOAT3,
                                   {"Image":source,"Backlight":back},-260,365)
                prop(transmitted,"SUBSURFACE_COLOR")
            cut=node(parent,ue.MaterialExpressionScalarParameter,-540,230,parameter_name="Cutoff",default_value=.5)
            alpha=custom(parent,"Authored cutout","return A>=Cutoff ? 1.0 : 0.0;",ue.CustomMaterialOutputType.CMOT_FLOAT1,
                         {"A":source,"Cutoff":cut},-270,220)
            wire(source,alpha,"A","A")
            prop(alpha,"OPACITY_MASK")
        edit.recompile_material(parent)
        assets.save_loaded_asset(parent,False)
        masters[kind]=parent
    for slot,spec in defs.items():
        if slot in materials: continue
        if not spec.get("diffuse"):
            materials[slot]=materials[spec.get("fallback","Stone")]
            continue
        masked=spec["alpha_test"]>0
        foliage=CLASSIC and masked and spec.get("backlight")
        mi=asset(MATS,"MI_"+slot,ue.MaterialInstanceConstant,ue.MaterialInstanceConstantFactoryNew())
        edit.set_material_instance_parent(mi,masters["Foliage" if foliage else ("Masked" if masked else "")])
        if foliage:
            edit.set_material_instance_vector_parameter_value(mi,"Backlight",ue.LinearColor(*spec["backlight"],1))
        edit.set_material_instance_texture_parameter_value(mi,"Image",images[spec["diffuse"]])
        edit.set_material_instance_vector_parameter_value(mi,"Tint",ue.LinearColor(*spec["tint"],1))
        edit.set_material_instance_vector_parameter_value(mi,"Repeat",ue.LinearColor(*spec["tile"],0,1))
        edit.set_material_instance_scalar_parameter_value(mi,"Roughness",.63 if "metal" in spec["surface"].lower() else .89)
        if masked:
            edit.set_material_instance_scalar_parameter_value(mi,"Cutoff",spec["alpha_test"]/max(.01,spec.get("opacity",1)))
        edit.update_material_instance(mi)
        assets.save_loaded_asset(mi,False)
        materials[slot]=mi


def import_extras():
    folder=INPUT/"MissionScenery"
    materials=scenery_materials()
    textured_materials(folder,materials)
    for group in ("Fence","Rock","FloraLite","GroundcoverLite","Collision"):
        meshes(folder/f"Mission_{group}.glb",materials,group=="Collision")
    import_water()


def import_water():
    from ImportRetailWater import author_water
    specs=json.loads((GROUND/"WaterMaterials.json").read_text()) if CLASSIC else {}
    materials=author_water(MATS,INPUT,texture,CLASSIC,specs)
    meshes(GROUND/"SurfaceWater.glb",materials,False)


def write_level():
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    opened=levels.load_level(LEVEL) if assets.does_asset_exist(LEVEL) else levels.new_level(LEVEL,False)
    if not opened: raise RuntimeError("Cannot open local test level")
    for old in actors.get_all_level_actors():
        if "RetailImport" in [str(t) for t in old.tags]:
            actors.destroy_actor(old)
    def actor(cls,label):
        a=actors.spawn_actor_from_class(cls,ue.Vector(),ue.Rotator())
        a.set_actor_label(label)
        a.set_editor_property("tags",["RetailImport"])
        return a
    title="Canyon Network 2017" if CLASSIC else "Canyon Network"
    arena=actor(ue.load_class(None,"/Script/MechPrototype.RangeArena"),title+" / Testing Grounds")
    arena.set_editor_property("tags",["RetailImport","CanyonGround"])
    arena.set_editor_property("relief_chart",assets.load_asset(TEX+"/T_RetailChart"))
    for part in arena.get_components_by_class(ue.StaticMeshComponent):
        if part.get_name()=="Bedrock":
            part.set_static_mesh(assets.load_asset(GEO+"/CN_Ground_0_0"))
        elif part.get_name() in ("Crossings","Outcrops","KappaRelay"):
            part.set_static_mesh(None)
    for edge in arena.get_components_by_class(ue.BoxComponent):
        edge.set_collision_profile_name("NoCollision")
    paths=assets.list_assets(GEO,recursive=False,include_folder=False)
    counts={"Ground":1,"Visual":0,"Collision":0}
    for p in sorted(paths):
        mesh=assets.load_asset(p)
        if not isinstance(mesh,ue.StaticMesh): continue
        name=mesh.get_name()
        if name=="CN_Ground_0_0": continue
        ground=name.startswith("CN_Ground_")
        proxy=name.startswith(("SM_RC_Proxy_","SM_RC_Blocker_","SM_RM_Collision_"))
        a=actor(ue.StaticMeshActor,name)
        part=a.static_mesh_component
        part.set_static_mesh(mesh)
        part.set_mobility(ue.ComponentMobility.STATIC)
        part.set_editor_property("generate_overlap_events",False)
        part.set_collision_profile_name("BlockAll" if ground or proxy else "NoCollision")
        if ground:
            a.set_editor_property("tags",["RetailImport","CanyonGround"])
        if proxy:
            a.set_editor_property("tags",["RetailImport","CanyonScenery"])
            part.set_visibility(False)
            part.set_hidden_in_game(True)
            part.set_cast_shadow(False)
            if name.startswith("SM_RC_Blocker_"):
                part.set_collision_response_to_channel(ue.CollisionChannel.ECC_VISIBILITY,ue.CollisionResponseType.ECR_IGNORE)
                part.set_collision_response_to_channel(ue.CollisionChannel.ECC_CAMERA,ue.CollisionResponseType.ECR_IGNORE)
        counts["Ground" if ground else ("Collision" if proxy else "Visual")]+=1
    start=actor(ue.PlayerStart,"Testing Grounds pilot")
    drop=survey["sites"]["TrainingStart"]
    x,y,z=drop["location"]
    start.set_actor_location_and_rotation(ue.Vector(x,y,z+400.),ue.Rotator(yaw=drop["yaw"]),False,True)
    if counts["Ground"]!=64 or min(counts.values())<=0: raise ValueError(f"Incomplete native scene {counts}")
    if not levels.save_current_level(): raise RuntimeError("Cannot save Canyon proof level")
    ue.log(f"Retail port level | {counts} | {len(survey['sites'])} survey sites")


for folder in (BASE,MATS,TEX,GEO):
    assets.make_directory(folder)
mode=re.search(r"-RetailPass=(\w+)",COMMAND_LINE)
stage=mode.group(1).lower() if mode else "all"
if stage in ("all","ground","materials","extras"):
    ground_materials()
if stage=="materials" and CLASSIC:
    for folder in (INPUT/"TexturedScenery",INPUT/"MissionScenery"):
        textured_materials(folder,scenery_materials())
if stage in ("all","ground"):
    materials={k:assets.load_asset(MATS+"/MI_"+k) for k in survey["layers"]}
    for path in sorted(GROUND.glob("Terrain*.glb")):
        meshes(path,materials,True)
if stage in ("all","scenery","finish"):
    materials=scenery_materials()
    visual=INPUT/"TexturedScenery"
    if (visual/"Materials.json").exists(): textured_materials(visual,materials)
    else: visual=INPUT/"Scenery"
    for proxy in split_proxies(INPUT/"Scenery"/"Scenery_Collision.glb"):
        meshes(proxy,materials,True)
    for path in sorted(visual.glob("Scenery_*.glb")):
        if path.stem!="Scenery_Collision": meshes(path,materials,False)
if stage in ("all","extras"):
    import_extras()
if CLASSIC and stage in ("all", "breakableflora", "breakablecollision"):
    target = "/Game/LocalPlaytests/CanyonBreakableFlora"
    assets.make_directory(target)
    if stage != "breakablecollision":
        path = INPUT / "MissionScenery/BreakableFlora.glb"
        slots = {m["name"]: assets.load_asset(MATS + "/MI_" + m["name"]) for m in glb_header(path)["materials"]}
        meshes(path, slots, False, target)
    meshes(INPUT / "MissionScenery/BreakableFloraCollision.glb", scenery_materials(), True, target)
if stage=="water":
    import_water()
if stage in ("lake", "ripples"):
    if not CLASSIC:
        raise ValueError("The ripple material pass requires -Canyon2017.")
    from ImportRetailWater import refresh_ripples
    refresh_ripples(MATS, texture, lake_only=stage == "lake")
if stage in ("all","level","finish","extras"):
    write_level()
    if CLASSIC:
        from ImportClassicEnvironment import main as apply_classic_environment
        apply_classic_environment()
# These passes update the existing instances in place after the geometry import assigns its slots.
if (CLASSIC and stage in ("all", "ground", "materials", "extras")
        and (GROUND / "Maps/Maps.json").is_file() and (GROUND / "SurfaceDetail/Surfaces.json").is_file()):
    from ImportClassicGroundLook import main as apply_ground_look
    apply_ground_look()
if (CLASSIC and stage in ("all", "scenery", "materials", "finish")
        and (INPUT / "TexturedScenery/Surfaces/Surfaces.json").is_file()):
    from ImportClassicSceneryLook import main as apply_scenery_look
    apply_scenery_look()
# The verified riverbank and western cliff scans live in their own tagged actors, which write_level leaves alone. This keeps them present,
# unduplicated and checked against the terrain (a ground reimport changes the terrain they sit on).
if CLASSIC and stage in ("all", "ground", "level", "finish", "extras") and (INPUT / "TerrainScans/TerrainScans.json").is_file():
    from ImportCanyonTerrainScans import main as apply_terrain_scans
    apply_terrain_scans()
ue.log(f"Retail Canyon pass {stage} complete")
