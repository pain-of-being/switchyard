"""Bake the Timber Wolf's two authored footfall WAVs to native sound waves."""
from pathlib import Path

import unreal as ue

SOURCE = Path(__file__).resolve().parents[1] / "ArtSource" / "Audio"
DEST = "/Game/Switchyard/Audio"
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)

for name in ("FootfallLeft", "FootfallRight"):
    task = ue.AssetImportTask()
    task.filename = str(SOURCE / (name + ".wav"))
    task.destination_path = DEST
    task.automated = True
    task.replace_existing = True
    task.save = True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    sound = assets.load_asset(DEST + "/" + name)
    if not isinstance(sound, ue.SoundWave) or sound.get_editor_property("num_channels") != 1 or not .5 < sound.duration < .8:
        raise RuntimeError(f"Missing or unexpected SoundWave from {task.filename}")
    ue.log(f"{name}: {sound.duration:.3f} s mono sound wave saved")
ue.log("Timber Wolf footfall import passed.")
