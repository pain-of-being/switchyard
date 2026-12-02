"""Import the 122 individually generated Ella cues; originals remain available as fallback."""
import json
import wave
from pathlib import Path
import unreal as ue
root = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
manifest = json.loads((root / 'ArtSource/Audio/Betty/Ella.json').read_text())
source = root / 'ArtSource/Audio/Betty/Waves'
destination = '/Game/LocalPlaytests/BettyElla'
# -EllaCockpit imports the cabin-speaker renders of ArtSource/Audio/ella_cockpit.py beside the originals.
if '-EllaCockpit' in ue.SystemLibrary.get_command_line().split():
    source = root / 'Saved/EllaCockpit/Waves'
    destination = '/Game/LocalPlaytests/BettyEllaCockpit'
# Validate the requested set before changing any Unreal assets.
active_only = '-BettyActiveCuesOnly' in ue.SystemLibrary.get_command_line().split()
lines = [line for line in manifest['lines'] if not active_only or line['runtime_alias']]
expected = {}
for line in lines:
    filename = source / line['filename']
    with wave.open(str(filename)) as sound:
        if sound.getframerate() != 48000 or sound.getnchannels() != 1 or sound.getsampwidth() != 2:
            raise RuntimeError('Expected 48 kHz mono PCM16: ' + str(filename))
        duration = sound.getnframes() / sound.getframerate()
        if not .15 < duration < 15:
            raise RuntimeError('Unexpected cue duration: ' + str(filename))
        expected[line['event_id']] = duration
count = 8 if active_only else 122
if len(expected) != count:
    raise RuntimeError(f'Expected {count} unique Betty events')
ue.EditorAssetLibrary.make_directory(destination)
for event, duration in expected.items():
    task = ue.AssetImportTask()
    task.filename = str(source / (event + '.wav'))
    task.destination_path = destination
    task.destination_name = event
    task.automated = True
    task.replace_existing = True
    task.save = True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    sound = ue.EditorAssetLibrary.load_asset(destination + '/' + event)
    if not isinstance(sound, ue.SoundWave) or abs(sound.duration - duration) > .002 or sound.get_editor_property('num_channels') != 1:
        raise RuntimeError('Imported cue mismatch: ' + event)
    sound.set_editor_property('looping', False)
    sound.set_editor_property('loading_behavior', ue.SoundWaveLoadingBehavior.FORCE_INLINE)
    sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
    if not ue.EditorAssetLibrary.save_loaded_asset(sound):
        raise RuntimeError('Could not save ' + event)
ue.log(f'ELLA BETTY IMPORT COMPLETE: {count} verified voice cues')
