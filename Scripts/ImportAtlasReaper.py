"""Bake or cold-check the local Atlas AS7-D refit built from the installed donor."""

from pathlib import Path
import json
import sys
import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ImportCataphract3D import (
    ROOT,
    Study,
    assets,
    import_hits,
    import_skin,
    paint,
    save,
    verify,
)
from ImportRangeLook import asset, edit, node, prop, tools

STUDY = Study(
    "/Game/LocalPlaytests/AtlasReaper",
    "AtlasReaper",
    "AS7",
    "ATLAS_REAPER_NATIVE_OK",
    "-AtlasReaperVisualOnly",
)
SOURCE = ROOT / "Saved/AtlasReaper"


def bind_atlases(finishes, textures):
    cache = {}
    folder = STUDY.folder + "/Materials"
    master = asset(folder, "M_AS7_PaintedSteel", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(master)
    for role, channel, mode, sampler in [
        ("color", "BASE_COLOR", "DEFAULT", "COLOR"),
        ("normal", "NORMAL", "NORMALMAP", "NORMAL"),
        ("rough", "ROUGHNESS", "MASKS", "MASKS"),
    ]:
        for name, record in textures.items():
            file = record[role]
            if file in cache:
                continue
            task = ue.AssetImportTask()
            task.filename = str(SOURCE / "Textures" / file)
            task.destination_path = STUDY.folder + "/Textures"
            task.automated = task.replace_existing = task.save = True
            tools.import_asset_tasks([task])
            tex = assets.load_asset(task.destination_path + "/" + Path(file).stem)
            if not isinstance(tex, ue.Texture2D):
                raise RuntimeError("Missing imported Atlas texture " + file)
            tex.set_editor_property(
                "compression_settings",
                getattr(ue.TextureCompressionSettings, "TC_" + mode),
            )
            tex.set_editor_property("srgb", role == "color")
            save(tex)
            cache[file] = tex
        sample = node(
            master,
            ue.MaterialExpressionTextureSampleParameter2D,
            -500,
            {"color": -240, "normal": 0, "rough": 240}[role],
            parameter_name=role,
            texture=cache[next(iter(textures.values()))[role]],
            sampler_type=getattr(ue.MaterialSamplerType, "SAMPLERTYPE_" + sampler),
        )
        prop(sample, channel, "R" if role == "rough" else "")
    prop(node(master, ue.MaterialExpressionConstant, -500, 440, r=0.38), "METALLIC")
    edit.set_base_material_usage(master, ue.MaterialUsage.MATUSAGE_SKELETAL_MESH, True)
    edit.recompile_material(master)
    save(master)
    for name, record in textures.items():
        mi = finishes[name]
        edit.set_material_instance_parent(mi, master)
        for role, file in record.items():
            edit.set_material_instance_texture_parameter_value(mi, role, cache[file])
        edit.update_material_instance(mi)
        save(mi)


def main():
    data = json.loads((SOURCE / "AtlasReaper.json").read_text())
    cmd = ue.SystemLibrary.get_command_line()
    cold = "-VerifyAtlasReaper" in cmd
    if not cold:
        # Recreate the study finish graph once; repeated imports should not accumulate nodes.
        previous = (
            assets.load_asset(STUDY.folder + "/Materials/M_AS7_Study")
            if assets.does_asset_exist(STUDY.folder + "/Materials/M_AS7_Study")
            else None
        )
        if previous:
            edit.delete_all_material_expressions(previous)
        finishes = paint(STUDY, data["finishes"])
        bind_atlases(finishes, data["textures"])
        import_skin(
            STUDY,
            finishes,
            visual_only=STUDY.visual_only_flag in cmd,
            source=SOURCE / (STUDY.skin + ".glb"),
        )
        if STUDY.visual_only_flag not in cmd:
            import_hits(STUDY, data)
    verify(STUDY, data, cold)


if __name__ == "__main__":
    main()
