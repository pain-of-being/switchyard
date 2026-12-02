"""Import the studio renders as Mech Lab textures. Optional arguments are fitted mesh names."""

import struct
import sys
from pathlib import Path

import unreal as ue


SOURCE = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())) / "ArtSource/Weapons/Portraits"
DESTINATION = "/Game/Switchyard/Weapons/Portraits"


def import_portraits():
    paths = [SOURCE / f"T_{name}.png" for name in sys.argv[1:]] or sorted(SOURCE.glob("T_SM_*.png"))
    if not paths:
        raise RuntimeError(f"No weapon portraits in {SOURCE}")
    ue.EditorAssetLibrary.make_directory(DESTINATION)
    tasks = []
    for path in paths:
        with path.open("rb") as source:
            header = source.read(26)
        if (header[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">II", header[16:24]) != (1024, 512)
                or header[25] != 6):
            raise ValueError(f"Expected a 1024 × 512 RGBA PNG at {path}")
        task = ue.AssetImportTask()
        task.filename = str(path)
        task.destination_path = DESTINATION
        task.automated = True
        task.replace_existing = True
        tasks.append(task)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for path in paths:
        texture = ue.EditorAssetLibrary.load_asset(f"{DESTINATION}/{path.stem}")
        if not isinstance(texture, ue.Texture2D):
            raise RuntimeError(f"Failed to import {path}")
        texture.set_editor_property("lod_group", ue.TextureGroup.TEXTUREGROUP_UI)
        texture.set_editor_property("compression_settings", ue.TextureCompressionSettings.TC_EDITOR_ICON)
        texture.set_editor_property("compression_no_alpha", False)
        texture.set_editor_property("srgb", True)
        texture.set_editor_property("address_x", ue.TextureAddress.TA_CLAMP)
        texture.set_editor_property("address_y", ue.TextureAddress.TA_CLAMP)
        texture.set_editor_property("mip_gen_settings", ue.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
        texture.set_editor_property("never_stream", True)
        if not ue.EditorAssetLibrary.save_loaded_asset(texture, False):
            raise RuntimeError(f"Failed to save {texture.get_path_name()}")
        ue.log(f"Weapon portrait saved {texture.get_path_name()}")


import_portraits()
