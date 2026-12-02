"""Bake the cosmetic Atlas study appearances. A fresh -VerifyAtlasVariants run checks the saved packages."""
import filecmp
import json
from pathlib import Path
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportAtlasReaper import SOURCE as REAPER_SOURCE, STUDY as REAPER
from ImportCataphract3D import ROOT, Study, assets, edit, import_skin, paint_instances, save, verify
from ImportRangeLook import asset, node, prop, scalar, tools

VARIANTS = ("Deathbringer", "Hellforged", "Harbinger")
TEXTURE_TYPES = {
    "color": ue.TextureCompressionSettings.TC_DEFAULT,
    "normal": ue.TextureCompressionSettings.TC_NORMALMAP,
    "rough": ue.TextureCompressionSettings.TC_MASKS,
}


def required(path, cls):
    obj = assets.load_asset(path)
    if not isinstance(obj, cls):
        raise RuntimeError("Missing required asset " + path)
    return obj


def variant_steel(verify_only):
    folder = REAPER.folder + "/Variants/Materials"
    name = "M_AtlasVariantPaintedSteel"
    if verify_only:
        return required(folder + "/" + name, ue.Material)
    assets.make_directory(folder)
    mat = asset(folder, name, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    for y, (role, suffix, sampler, dest) in enumerate((
        ("color", "C", ue.MaterialSamplerType.SAMPLERTYPE_COLOR, "BASE_COLOR"),
        ("normal", "N", ue.MaterialSamplerType.SAMPLERTYPE_NORMAL, "NORMAL"),
        ("rough", "R", ue.MaterialSamplerType.SAMPLERTYPE_MASKS, "ROUGHNESS"),
    )):
        tex = required(REAPER.folder + "/Textures/FactoryArmor_" + suffix, ue.Texture2D)
        sample = node(mat, ue.MaterialExpressionTextureSampleParameter2D, -400, y * 230,
                      parameter_name=role, texture=tex, sampler_type=sampler)
        prop(sample, dest, "R" if role == "rough" else "")
    prop(scalar(mat, "Metal", .38, -400, 690), "METALLIC")
    edit.set_base_material_usage(mat, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH, True)
    edit.recompile_material(mat)
    save(mat)
    return mat


def finish_materials(study, data, source, plain, steel):
    materials = paint_instances(study, data["finishes"], plain)
    loaded = {}
    for name, textures in data["textures"].items():
        mat = materials[name]
        edit.set_material_instance_parent(mat, steel)
        edit.clear_all_material_instance_parameters(mat)
        edit.set_material_instance_scalar_parameter_value(mat, "Metal", data["finishes"][name][1])
        for role, filename in textures.items():
            key = (role, filename)
            if key not in loaded:
                path = source / "Textures" / filename
                base = REAPER_SOURCE / "Textures" / filename
                stem = Path(filename).stem
                if base.is_file() and filecmp.cmp(path, base, shallow=False):
                    tex = required(REAPER.folder + "/Textures/" + stem, ue.Texture2D)
                else:
                    task = ue.AssetImportTask()
                    task.filename = str(path)
                    task.destination_path = study.folder + "/Textures"
                    task.automated = task.replace_existing = task.save = True
                    tools.import_asset_tasks([task])
                    tex = required(task.destination_path + "/" + stem, ue.Texture2D)
                    tex.set_editor_property("compression_settings", TEXTURE_TYPES[role])
                    tex.set_editor_property("srgb", role == "color")
                    save(tex)
                loaded[key] = tex
            edit.set_material_instance_texture_parameter_value(mat, role, loaded[key])
        edit.update_material_instance(mat)
        save(mat)
    return materials


def main():
    verify_only = "-VerifyAtlasVariants" in ue.SystemLibrary.get_command_line()
    base_mesh = required(REAPER.folder + "/" + REAPER.skin, ue.SkeletalMesh)
    steel = variant_steel(verify_only)
    plain = required(REAPER.folder + "/Materials/M_AS7_Study", ue.Material)
    for variant in VARIANTS:
        study = Study(REAPER.folder + "/Variants/" + variant, "Atlas" + variant, "AS7",
                      "ATLAS_VARIANT_NATIVE_OK", "")
        source = ROOT / "Saved/AtlasVariants" / variant
        data = json.loads((source / (study.model + ".json")).read_text())
        if not verify_only:
            mats = finish_materials(study, data, source, plain, steel)
            import_skin(study, mats, source=source / (study.skin + ".glb"), shared_skeleton=base_mesh.skeleton)
        mesh = required(study.folder + "/" + study.skin, ue.SkeletalMesh)
        if mesh.skeleton != base_mesh.skeleton:
            raise RuntimeError("Unexpected skeleton on " + study.model)
        for slot in mesh.materials:
            name = str(slot.material_slot_name)
            mi = slot.material_interface
            maps = data["textures"].get(name)
            if mi.get_editor_property("parent") != (steel if maps else plain):
                raise RuntimeError("Incorrect material parent for " + name)
            actual = edit.get_material_instance_scalar_parameter_value(mi, "Metal")
            if abs(actual - data["finishes"][name][1]) > .0001:
                raise RuntimeError(f"{name} metallic {actual} differs from manifest")
            for role, filename in (maps or {}).items():
                tex = edit.get_material_instance_texture_parameter_value(mi, role)
                if not tex or tex.get_name() != Path(filename).stem:
                    raise RuntimeError(f"{name} is missing its {role} map {filename}")
        verify(study, data, verify_only, REAPER.folder + "/" + REAPER.hull)
        ue.log("ATLAS_VARIANT_READY " + variant)


if __name__ == "__main__":
    main()
