"""Bake the local VTR-DS exterior, pilot interior, finishes and native combat hull.

From the project root, run ArtSource/Chassis/DragonSlayer/convert.py with the installed
client Game directory. Pass the same directory and Saved/DragonSlayer/Source/Hitboxes.json
to Scripts/DragonSlayerHitboxes.py. After building MechPrototypeEditor, run
UnrealEditor-Cmd.exe MechPrototype.uproject -run=pythonscript -script=Scripts/ImportDragonSlayer.py
with absolute project and script paths. Local cooks include the resulting assets.
"""
from pathlib import Path
import json
import unreal as ue
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportRangeLook import asset, custom, edit, node, prop, tools

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
SOURCE = ROOT / "Saved/DragonSlayer/Source"
DEST = "/Game/LocalPlaytests/DragonSlayer"
assets = ue.EditorAssetLibrary


def save(obj):
    if not assets.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save {obj.get_path_name()}")



def import_texture(relative, kind, cache):
    if not relative:
        return None
    if relative in cache:
        return cache[relative]
    path = SOURCE / relative
    folder = DEST + "/Textures"
    name = "T_" + path.stem
    task = ue.AssetImportTask()
    task.filename = str(path)
    task.destination_path = folder
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    obj = assets.load_asset(folder + "/" + name)
    if not isinstance(obj, ue.Texture2D):
        raise RuntimeError(f"Missing imported texture {relative}")
    modes = {"normal": ue.TextureCompressionSettings.TC_NORMALMAP,
             "mask": ue.TextureCompressionSettings.TC_MASKS, "color": ue.TextureCompressionSettings.TC_DEFAULT}
    obj.set_editor_property("compression_settings", modes[kind])
    obj.set_editor_property("srgb", kind == "color")
    save(obj)
    cache[relative] = obj
    return obj


def make_finishes(skin="hero_a", prefix="M_VTR_", paint_label="Dragon Slayer factory paint"):
    manifest = json.loads((SOURCE / "Materials.json").read_text())
    definitions = {n: manifest["skins"][skin]["slots"][n] for n in manifest["exterior_slot_order"]}
    definitions.update({n: manifest["cockpit"]["slots"][n] for n in manifest["cockpit_slot_order"]})
    textures = {}
    finishes = {}
    # PermanentID 5000 for MechID 87 in Libs/Items/PaintStats.xml. The material's generic
    # skin defaults are overridden by these three sRGB paint chips when the hero fit is selected.
    paint = manifest["skins"][skin]["paint_stats"]
    chips = [paint[channel + "_srgb"] for channel in ("primary", "secondary", "tertiary")]
    def linear(x):
        return x / 12.92 if x <= .04045 else ((x + .055) / 1.055) ** 2.4
    for slot, definition in definitions.items():
        mat = asset(DEST + "/Materials", prefix + slot, ue.Material, ue.MaterialFactoryNew())
        edit.delete_all_material_expressions(mat)
        maps = definition["maps"]
        def sample(role, kind, row, alpha=False):
            spec = maps.get(role, {})
            tex = import_texture(spec.get("alpha" if alpha else "file"), kind, textures)
            if tex is None:
                return None
            samplers = {"normal": "NORMAL", "mask": "MASKS", "color": "COLOR"}
            return node(mat, ue.MaterialExpressionTextureSample, -1150, row, texture=tex,
                        sampler_type=getattr(ue.MaterialSamplerType, "SAMPLERTYPE_" + samplers[kind]))
        def scalar(value, y):
            return node(mat, ue.MaterialExpressionConstant, -120, y, r=value)
        def vector(rgb, x, y):
            return node(mat, ue.MaterialExpressionConstant3Vector, x, y, constant=ue.LinearColor(*rgb, 1.))
        if slot == "glass":
            # CryEngine's Glass shader treats its almost-one opacity as glass coverage. Only grime
            # and a faint pane tint are visible through the forward pilot view.
            mat.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
            mat.set_editor_property("two_sided", True)
            mat.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
            dirt = sample("Diffuse", "mask", 0, alpha=True)
            prop(custom(mat, "Glass tint and grime", "return 0.017 + Grain.r * 0.2;",
                        ue.CustomMaterialOutputType.CMOT_FLOAT1, {"Grain": dirt}, -450, 0), "OPACITY")
            prop(vector((.037, .058, .052), -400, 140), "EMISSIVE_COLOR")
        else:
            diffuse = sample("Diffuse", "color", -600)
            if diffuse is None:
                # Stock monitor faces reference CryEngine runtime render targets.
                base = vector((.012, .025, .028), -420, -490)
                prop(vector((.014, .033, .035), -410, -240), "EMISSIVE_COLOR")
            elif definition["shader"].lower() == "mech" and maps.get("SubSurface", {}).get("file"):
                mask = sample("SubSurface", "mask", -350)
                pc = {}
                for i, (key, chip) in enumerate(zip("PST", chips)):
                    rgb = [linear(value) for value in chip]
                    pc[key] = vector(rgb, -940, -120 + 70 * i)
                base = custom(mat, paint_label, """
float coverage = saturate(dot(Mask.rgb, float3(1,1,1)));
float3 paint = (P*Mask.r + S*Mask.g + T*Mask.b)/max(dot(Mask.rgb,float3(1,1,1)),0.001);
float detail = clamp(pow(max(dot(Substrate.rgb,float3(.2126,.7152,.0722)),.0001)/.035,.65),.18,2.2);
return lerp(Substrate.rgb, paint * detail, coverage);
""", ue.CustomMaterialOutputType.CMOT_FLOAT3, {"Substrate": diffuse, "Mask": mask, **pc}, -490, -530)
            else:
                base = diffuse
                if slot == "cockpit_sharedpanels":
                    prop(custom(mat, "Panel backlighting", "return max(Image.rgb - .09, 0.) * 1.5;",
                                ue.CustomMaterialOutputType.CMOT_FLOAT3, {"Image": diffuse}, -470, -220), "EMISSIVE_COLOR")
            prop(base, "BASE_COLOR")
            normal = sample("Bumpmap", "normal", 170)
            if normal is not None:
                prop(normal, "NORMAL")
            gloss = sample("Specular", "mask", 430, alpha=True)
            if gloss is not None:
                rough = custom(mat, "Cry gloss to roughness", "return clamp(1.-Gloss.r,.12,.94);",
                               ue.CustomMaterialOutputType.CMOT_FLOAT1, {"Gloss": gloss}, -465, 415)
            else:
                rough = scalar(.48, 420)
            prop(rough, "ROUGHNESS")
            specular = sample("Specular", "color", 690)
            if specular is not None:
                prop(specular, "SPECULAR", "R")
            prop(scalar(.34 if slot in manifest["exterior_slot_order"] else .18, 600), "METALLIC")
            if slot in manifest["exterior_slot_order"]:
                edit.set_material_usage(mat, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH)
        edit.recompile_material(mat)
        save(mat)
        finishes[slot] = mat
    return finishes


def import_mesh(name, skeletal, finishes):
    file = (SOURCE / "MechLab" if skeletal else SOURCE) / (name + ".glb")
    if not file.is_file():
        raise FileNotFoundError(file)
    pipeline = ue.InterchangeGenericAssetsPipeline()
    pipeline.reimport_strategy = ue.ReimportStrategyFlags.APPLY_PIPELINE_PROPERTIES
    pipeline.common_meshes_properties.bake_meshes = not skeletal
    pipeline.common_meshes_properties.recompute_normals = False
    pipeline.mesh_pipeline.collision = False
    # The pilot glass and detailed instrument panels must retain their authored triangles on D3D11.
    pipeline.mesh_pipeline.build_nanite = False
    pipeline.mesh_pipeline.import_static_meshes = not skeletal
    pipeline.mesh_pipeline.import_skeletal_meshes = skeletal
    pipeline.mesh_pipeline.create_physics_asset = False
    pipeline.animation_pipeline.import_animations = False
    pipeline.material_pipeline.import_materials = False
    pipeline.use_source_name_for_asset = True
    prior = assets.load_asset(DEST + "/" + name) if assets.does_asset_exist(DEST + "/" + name) else None
    if skeletal and prior:
        pipeline.common_skeletal_meshes_and_animations_properties.skeleton = prior.skeleton
        pipeline.mesh_pipeline.update_skeleton_reference_pose = True
    manager = ue.InterchangeManager.get_interchange_manager_scripted()
    args = ue.ImportAssetParameters()
    args.is_automated = True
    args.replace_existing = True
    args.override_pipelines = [ue.SoftObjectPath(pipeline.get_path_name())]
    if not manager.import_asset(DEST, manager.create_source_data(str(file)), args):
        raise RuntimeError(f"Interchange failed on {file}")
    cls = ue.SkeletalMesh if skeletal else ue.StaticMesh
    mesh = assets.load_asset(DEST + "/" + name) if assets.does_asset_exist(DEST + "/" + name) else None
    if not isinstance(mesh, cls):
        candidates = [assets.load_asset(p) for p in assets.list_assets(DEST, recursive=True)]
        candidates = [m for m in candidates if isinstance(m, cls)]
        if len(candidates) != 1 or not assets.rename_loaded_asset(candidates[0], DEST + "/" + name):
            raise RuntimeError(f"Expected exactly one {cls.__name__} for {name}: {candidates}")
        mesh = candidates[0]
    if skeletal:
        ue.get_editor_subsystem(ue.SkeletalMeshEditorSubsystem).set_allow_cpu_access(mesh, True)
        save(mesh.skeleton)
    prop_name = "materials" if skeletal else "static_materials"
    slots = list(mesh.get_editor_property(prop_name))
    for slot in slots:
        slot.set_editor_property("material_interface", finishes[str(slot.material_slot_name)])
    mesh.set_editor_property(prop_name, slots)
    if not slots or any(slot.material_interface is None for slot in mesh.get_editor_property(prop_name)):
        raise RuntimeError(f"{name} has missing material slots")
    save(mesh)
    if not skeletal:
        expected = json.loads((SOURCE / "DragonSlayer.json").read_text())["triangles"]["cockpit"]
        actual = mesh.get_num_triangles(0)
        if actual != expected:
            raise RuntimeError(f"{name} LOD 0 has {actual} triangles, expected the client's {expected}")
        ue.log(f"VTR-DS verified {actual} native cockpit triangles for D3D11")
    ue.log(f"VTR-DS imported {mesh.get_path_name()} with {len(slots)} material slots")
    return mesh


def import_hit_model(name="DA_VictorHitModel"):
    data = json.loads((SOURCE / "Hitboxes.json").read_text())
    cls = ue.RangeNativeHitModel
    path = DEST + "/" + name
    if assets.does_asset_exist(path):
        model = assets.load_asset(path)
    else:
        factory = ue.DataAssetFactory()
        factory.set_editor_property("data_asset_class", cls)
        model = ue.AssetToolsHelpers.get_asset_tools().create_asset(name, DEST, cls, factory)
    parts = []
    for piece in data["pieces"]:
        part = ue.RangeNativeHitPart()
        part.set_editor_property("bone", piece["bone"])
        part.set_editor_property("region", piece["region"])
        part.set_editor_property("rear", piece["rear"])
        part.set_editor_property("points", [ue.Vector(*p) for p in piece["vertices"]])
        part.set_editor_property("indices", piece["indices"])
        parts.append(part)
    model.set_editor_property("parts", parts)
    model.set_editor_property("target_centers", [ue.Vector(*p) for p in data["targets"]])
    save(model)
    ue.log(f'{name} saved {data["proxy_count"]} client hit volumes with {data["triangles"]} labeled triangles')


def main():
    assets.make_directory(DEST)
    if "-VictorLabRigOnly" in ue.SystemLibrary.get_command_line():
        manifest = json.loads((SOURCE / "Materials.json").read_text())
        finishes = {slot: assets.load_asset(DEST + "/Materials/M_VTR_" + slot) for slot in manifest["exterior_slot_order"]}
        if not all(finishes.values()):
            raise RuntimeError("Import the Dragon Slayer materials before updating its rig")
        import_mesh("SK_VictorDragonSlayer", True, finishes)
        ue.log("VTR-DS LAB RIG IMPORT COMPLETE")
        return
    finishes = make_finishes()
    import_mesh("SK_VictorDragonSlayer", True, finishes)
    import_mesh("SM_DragonSlayerCockpit", False, finishes)
    import_hit_model()
    if not assets.save_directory(DEST, only_if_is_dirty=False, recursive=True):
        raise RuntimeError("Could not save the complete Dragon Slayer package")
    ue.log("VTR-DS NATIVE IMPORT COMPLETE")


if __name__ == "__main__":
    main()
