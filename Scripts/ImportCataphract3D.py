"""Import and cold-check the isolated CTF-3D target; pass -VerifyCataphract3D for read-only verification."""
from dataclasses import dataclass
from pathlib import Path
import json
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, edit, node, prop, scalar, wire


ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
assets = ue.EditorAssetLibrary


@dataclass(frozen=True)
class Study:
    folder: str
    model: str
    prefix: str
    receipt: str
    visual_only_flag: str

    @property
    def skin(self):
        return "SK_" + self.model

    @property
    def hull(self):
        return "DA_" + self.model + "Hits"

    def finish_name(self, slot):
        return "MI_" + self.prefix + "_" + slot


CATAPHRACT = Study("/Game/LocalPlaytests/CataphractStudy", "Cataphract3D", "CTF",
                  "CTF_3D_NATIVE_OK", "-CataphractVisualOnly")


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError("Unable to save " + obj.get_path_name())


def paint(study, finishes):
    folder = study.folder + "/Materials"
    assets.make_directory(folder)
    master = asset(folder, "M_" + study.prefix + "_Study", ue.Material, ue.MaterialFactoryNew())
    base = node(master, ue.MaterialExpressionVectorParameter, -400, -180,
                parameter_name="Finish", default_value=ue.LinearColor(.22,.22,.22,1))
    prop(base, "BASE_COLOR")
    prop(scalar(master, "Metal", .48, -400, 10), "METALLIC")
    prop(scalar(master, "Rough", .52, -400, 190), "ROUGHNESS")
    glow = any(len(finish) == 4 for finish in finishes.values())
    if glow:
        strength = scalar(master, "Glow", 0., -400, 375)
        emission = node(master, ue.MaterialExpressionMultiply, -160, 375)
        wire(base, emission, "A")
        wire(strength, emission, "B")
        prop(emission, "EMISSIVE_COLOR")
    edit.set_base_material_usage(master, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH, True)
    edit.recompile_material(master)
    save(master)
    return paint_instances(study, finishes, master)


def paint_instances(study, finishes, master):
    glow = any(len(finish) == 4 for finish in finishes.values())
    folder = study.folder + "/Materials"
    assets.make_directory(folder)
    def linear(v):
        return v/12.92 if v <= .04045 else ((v+.055)/1.055)**2.4
    result = {}
    for name, finish in finishes.items():
        swatch, metal, rough = finish[:3]
        mi = asset(folder, study.finish_name(name), ue.MaterialInstanceConstant, ue.MaterialInstanceConstantFactoryNew())
        rgb = [linear(int(swatch[i:i+2],16)/255.) for i in (0,2,4)]
        edit.set_material_instance_parent(mi,master)
        edit.set_material_instance_vector_parameter_value(mi,"Finish",ue.LinearColor(*rgb,1))
        edit.set_material_instance_scalar_parameter_value(mi,"Metal",metal)
        edit.set_material_instance_scalar_parameter_value(mi,"Rough",rough)
        if glow:
            edit.set_material_instance_scalar_parameter_value(mi, "Glow", finish[3] if len(finish) == 4 else 0.)
        edit.update_material_instance(mi)
        save(mi)
        result[name] = mi
    return result


def import_skin(study, finishes, visual_only=False, source=None, shared_skeleton=None):
    prior = assets.load_asset(study.folder+"/"+study.skin) if assets.does_asset_exist(study.folder+"/"+study.skin) else None
    glb = source or ROOT / "ArtSource/Chassis" / study.model / (study.skin + ".glb")
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.reimport_strategy = ue.ReimportStrategyFlags.APPLY_PIPELINE_PROPERTIES
    pipeline.common_meshes_properties.bake_meshes = False
    pipeline.common_meshes_properties.recompute_normals = False
    pipeline.mesh_pipeline.import_static_meshes = False
    pipeline.mesh_pipeline.import_skeletal_meshes = True
    pipeline.mesh_pipeline.create_physics_asset = False
    pipeline.animation_pipeline.import_animations = False
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = True
    if shared_skeleton or prior:
        pipeline.common_skeletal_meshes_and_animations_properties.skeleton = shared_skeleton or prior.skeleton
        pipeline.mesh_pipeline.update_skeleton_reference_pose = not (visual_only or shared_skeleton)
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.is_automated = True
    args.replace_existing = True
    args.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    if not manager.import_asset(study.folder,manager.create_source_data(str(glb)),args):
        raise RuntimeError(f"{study.model} skeletal import failed")
    mesh = assets.load_asset(study.folder+"/"+study.skin) if assets.does_asset_exist(study.folder+"/"+study.skin) else None
    if not isinstance(mesh,ue.SkeletalMesh):
        candidates = [assets.load_asset(s) for s in assets.list_assets(study.folder,recursive=False)]
        meshes = [m for m in candidates if isinstance(m,ue.SkeletalMesh)]
        if len(meshes)!=1 or not assets.rename_loaded_asset(meshes[0],study.folder+"/"+study.skin):
            raise RuntimeError(f"Expected exactly one {study.model} skeletal mesh, got {meshes}")
        mesh = meshes[0]
    slots = list(mesh.materials)
    for slot in slots:
        slot.set_editor_property("material_interface",finishes[str(slot.material_slot_name)])
    mesh.set_editor_property("materials",slots)
    ue.get_editor_subsystem(ue.SkeletalMeshEditorSubsystem).set_allow_cpu_access(mesh,True)
    if not visual_only and not shared_skeleton:
        save(mesh.skeleton)
    save(mesh)


def import_hits(study, data):
    factory = ue.DataAssetFactory()
    factory.set_editor_property("data_asset_class",ue.RangeNativeHitModel)
    model = asset(study.folder,study.hull,ue.RangeNativeHitModel,factory)
    parts = []
    for source in data["pieces"]:
        part = ue.RangeNativeHitPart()
        part.set_editor_property("bone", source["bone"])
        part.set_editor_property("region", source["region"])
        part.set_editor_property("rear", source["rear"])
        part.set_editor_property("points", [ue.Vector(*p) for p in source["vertices"]])
        part.set_editor_property("indices", source["indices"])
        parts.append(part)
    model.set_editor_property("parts",parts)
    model.set_editor_property("target_centers",[ue.Vector(*p) for p in data["targets"]])
    save(model)


def xyz(v):
    return v.x, v.y, v.z


def near(v, p, tolerance):
    return max(abs(a-b) for a,b in zip(xyz(v),p)) <= tolerance


def verify(study, data, cold, hit_model_path=None):
    mesh = assets.load_asset(study.folder+"/"+study.skin)
    hits = assets.load_asset(hit_model_path or study.folder+"/"+study.hull)
    if not isinstance(mesh,ue.SkeletalMesh) or not mesh.skeleton or not isinstance(hits,ue.RangeNativeHitModel):
        raise RuntimeError(f"Missing saved {study.model} assets")
    if {str(s.material_slot_name): s.material_interface.get_name() for s in mesh.materials} != {
            k: study.finish_name(k) for k in data["finishes"]}:
        raise RuntimeError("Skeletal finishes do not match authored GLB")
    if any(len(finish) == 4 for finish in data["finishes"].values()):
        for slot in mesh.materials:
            name = str(slot.material_slot_name)
            finish = data["finishes"][name]
            actual = edit.get_material_instance_scalar_parameter_value(slot.material_interface, "Glow")
            expected = finish[3] if len(finish) == 4 else 0.
            if abs(actual - expected) > 1.e-4:
                raise RuntimeError(f"Incorrect emissive strength on {name}: {actual} versus {expected}")
    if cold:
        tags = {str(k): str(v) for k,v in assets.get_tag_values(study.folder+"/"+study.skin).items()}
        if int(tags.get("Triangles", "-1")) != data["visual_triangles"] or tags.get("LODs") != "1":
            raise RuntimeError(f"Cook input does not contain the authored LOD0: {tags.get('Triangles')} triangles, {tags.get('LODs')} LODs")
    component = ue.SkeletalMeshComponent()
    component.set_skeletal_mesh_asset(mesh)
    bind = {}
    for i in range(component.get_num_bones()):
        label = str(component.get_bone_name(i))
        parent = str(component.get_parent_bone(label))
        local = component.get_ref_pose_transform(i)
        bind[label] = ue.MathLibrary.compose_transforms(local,bind[parent]) if parent in bind else local
    if set(bind)!=set(data["joints"]):
        raise RuntimeError(f"{study.model} rig does not contain exactly the posed joints and fitted muzzle helpers")
    for name, joint in data["joints"].items():
        if name not in bind or not near(bind[name].translation,joint["cm"],.075):
            actual = xyz(bind[name].translation) if name in bind else None
            raise RuntimeError(f"{study.model} pivot {name} is {actual}, source {joint['cm']}")
        if joint["parent"] and str(component.get_parent_bone(name)) != joint["parent"]:
            raise RuntimeError(f"Unexpected skeletal hierarchy at {name}")
    parts = hits.get_editor_property("parts")
    centers = hits.get_editor_property("target_centers")
    if len(parts)!=len(data["pieces"]) or len(centers)!=8 or any(not near(v,p,.001) for v,p in zip(centers,data["targets"])):
        raise RuntimeError(f"Native hit parts or target centers differ for {study.model}")
    for part, source in zip(parts,data["pieces"]):
        points = part.get_editor_property("points")
        if (str(part.get_editor_property("bone")) != source["bone"] or part.get_editor_property("region") != source["region"]
                or part.get_editor_property("rear") != source["rear"] or list(part.get_editor_property("indices")) != source["indices"]
                or len(points) != len(source["vertices"]) or any(not near(v,p,.001) for v,p in zip(points,source["vertices"]))):
            raise RuntimeError(f"Native collision mismatch at {source['source']} / {source['surface']}")
    shield = (f" with {data['counts']['shield_triangles']} shield triangles"
              if "shield_triangles" in data["counts"] else "")
    ue.log(f"{study.receipt} {data['visual_parts']} original castings; {data['visual_triangles']} source triangles; "
           f"{len(data['joints'])} verified pivots; {len(data['finishes'])} finishes; "
           f"{len(parts)} hit groups{shield}; 8 target centers")


def main(study=CATAPHRACT):
    folder = study.folder.rsplit("/", 1)[-1]
    data = json.loads((ROOT / "Saved" / folder / (study.model + ".json")).read_text())
    command = ue.SystemLibrary.get_command_line()
    cold = "-Verify" + study.model in command
    visual_only = study.visual_only_flag in command
    if visual_only and not cold:
        if not assets.does_asset_exist(study.folder + "/" + study.skin):
            raise RuntimeError(f"Visual-only reimport requires the previously verified {study.model} rig")
        finishes = {name: assets.load_asset(study.folder + "/Materials/" + study.finish_name(name))
                    for name in data["finishes"]}
        if not all(finishes.values()):
            raise RuntimeError(f"Visual-only reimport requires every existing {study.model} finish")
        import_skin(study, finishes, visual_only=True)
    elif not cold:
        assets.make_directory(study.folder)
        import_skin(study, paint(study, data["finishes"]))
        import_hits(study, data)
    verify(study, data, cold)


if __name__ == "__main__":
    main()
