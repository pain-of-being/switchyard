"""Import only the cockpit computer and thermal one-shots produced by cockpit_alerts.py."""
import wave
from pathlib import Path

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
names = ("HeatCritical", "OverrideEngaged", "SystemsOffline", "ReactorOnline", "HeatWarning", "OverheatVent",
         "GaussAmmoLow", "GaussAmmoEmpty")
for folder, destination in ((project / "ArtSource/Audio", "/Game/Switchyard/Audio"),
                            (project / "Saved/ClassicCockpit2017/Waves", "/Game/LocalPlaytests/ClassicCockpit2017")):
    if not folder.exists():
        continue
    tasks = []
    for name in names:
        task = ue.AssetImportTask()
        task.filename = str(folder / (name + ".wav"))
        task.destination_path = destination
        task.automated = True
        task.replace_existing = True
        task.save = True
        tasks.append(task)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for name in names:
        path = destination + "/" + name
        sound = ue.EditorAssetLibrary.load_asset(path)
        with wave.open(str(folder / (name + ".wav")), "rb") as src:
            if (not isinstance(sound, ue.SoundWave) or src.getframerate() != 48000
                    or sound.get_editor_property("num_channels") != src.getnchannels()
                    or abs(sound.duration - src.getnframes()/src.getframerate()) > .002):
                raise RuntimeError("Unverified SoundWave " + path)
        sound.set_editor_property("looping", False)
        sound.set_editor_property("loading_behavior", ue.SoundWaveLoadingBehavior.FORCE_INLINE)
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        if not ue.EditorAssetLibrary.save_loaded_asset(sound):
            raise RuntimeError("Could not save " + path)
        ue.log("Verified cockpit SoundWave " + path)
