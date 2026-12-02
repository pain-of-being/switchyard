"""Import the alternate track's manifest into /Game/Switchyard/Audio/Trump as PCM SoundWaves."""
import json
import wave
from collections import defaultdict
from pathlib import Path

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
pack_root = project / "Saved" / "TrumpSoundPack"
october_only = "-TrumpOctoberOnly" in ue.SystemLibrary.get_command_line().split()
manifest_path = pack_root / ("OctoberVoices.json" if october_only else "Manifest.json")
waves_root = pack_root / "Waves"

if not manifest_path.exists():
    raise RuntimeError(f"Missing Trump Sound Pack manifest: {manifest_path}")

manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
by_folder = defaultdict(list)
for rel_key, meta in sorted(manifest.items()):
    by_folder[meta["folder"]].append(meta)

verified_count = 0
for folder, items in sorted(by_folder.items()):
    destination = f"/Game/Switchyard/Audio/Trump/{folder}"
    tasks = []
    for meta in items:
        wav_path = waves_root / folder / f"{meta['name']}.wav"
        if not wav_path.exists():
            raise RuntimeError(f"Missing WAV file: {wav_path}")
        task = ue.AssetImportTask()
        task.filename = str(wav_path)
        task.destination_path = destination
        task.automated = True
        task.replace_existing = True
        task.save = True
        tasks.append(task)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)

    for meta in items:
        name = meta["name"]
        asset_path = f"{destination}/{name}"
        wav_path = waves_root / folder / f"{name}.wav"
        sound = ue.EditorAssetLibrary.load_asset(asset_path)
        with wave.open(str(wav_path), "rb") as src:
            expected_dur = src.getnframes() / src.getframerate()
            if (
                not isinstance(sound, ue.SoundWave)
                or src.getframerate() != 48000
                or sound.get_editor_property("num_channels") != src.getnchannels()
                or abs(sound.duration - expected_dur) > 0.005
            ):
                raise RuntimeError(f"Unverified SoundWave {asset_path}")
        if folder == "OctoberWeapons":
            # Prevent synchronized pellets and linked racks from stacking identical voices.
            settings = ue.SoundConcurrencySettings()
            settings.set_editor_property("max_count", 2 if name in ("ArmorTap", "GroundTap") else 1)
            settings.set_editor_property("limit_to_owner", True)
            settings.set_editor_property("resolution_rule", ue.MaxConcurrentResolutionRule.PREVENT_NEW)
            sound.set_editor_property("override_concurrency", True)
            sound.set_editor_property("concurrency_overrides", settings)
        sound.set_editor_property("looping", bool(meta.get("loop", False)))
        sound.set_editor_property("loading_behavior", ue.SoundWaveLoadingBehavior.FORCE_INLINE)
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        if not ue.EditorAssetLibrary.save_loaded_asset(sound):
            raise RuntimeError(f"Could not save {asset_path}")
        verified_count += 1
        ue.log(f"Verified Trump SoundWave {asset_path} (loop={meta.get('loop', False)})")

ue.log(f"Trump Sound Pack import complete: {verified_count} SoundWaves verified under /Game/Switchyard/Audio/Trump.")
