"""Import authored weapon voices as spatial mono 48 kHz SoundWaves in /Game/Switchyard/Audio.

For the original voices, generate them first (ArtSource/Audio/ac10_audio.py and is_lasers_audio.py).
After building MechPrototypeEditor:

    UnrealEditor-Cmd.exe <abs>/MechPrototype.uproject -run=pythonscript -script=<abs>/Scripts/ImportWeaponAudio.py
        [-WeaponAudio=AC10Fire,ISSmallBurn] -EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities -unattended -nullrhi -nosound

With no filter this imports the original voices. Pass -WeaponAudio=ApprovedLasers for the eight approved
laser masters, or pass a comma-separated list of individual asset names. The approved stereo masters stay
unchanged in ArtSource/Audio/ApprovedLasers. IS ER large uses the identical standard large master.
"""
from pathlib import Path
import re
import struct
import wave

import unreal as ue

ART = Path(__file__).resolve().parents[1] / 'ArtSource' / 'Audio'
DEST = '/Game/Switchyard/Audio'
VOICES = ('AC10Fire', 'AC10LastRound', 'AC10Armor', 'AC10Terrain',
          'ISSmallBurn', 'ISSmallBurnRight', 'ISMediumBurn', 'ISMediumBurnRight', 'ISLargeBurn', 'ISLargeBurnRight')
APPROVED = ('IS_Standard_Laser_Small', 'IS_Standard_Laser_Medium', 'IS_Standard_Laser_Large',
            'IS_ER_Laser_Small', 'IS_ER_Laser_Medium',
            'Clan_ER_Laser_Small', 'Clan_ER_Laser_Medium', 'Clan_ER_Laser_Large')
assets = ue.get_editor_subsystem(ue.EditorAssetSubsystem)


def import_source(name):
    if name not in APPROVED:
        return ART / f'{name}.wav'
    master = ART / 'ApprovedLasers' / f'{name}.wav'
    with wave.open(str(master), 'rb') as stereo:
        if (stereo.getnchannels(), stereo.getsampwidth(), stereo.getframerate()) != (2, 3, 48000):
            raise ValueError(f'{master} must be 48 kHz stereo 24-bit PCM')
        frames = stereo.readframes(stereo.getnframes())
    # Average the signed 24-bit channels and quantize once to Unreal's 16-bit inline PCM.
    mono = bytearray(len(frames) // 3)
    for offset in range(0, len(frames), 6):
        left = int.from_bytes(frames[offset:offset + 3], 'little', signed=True)
        right = int.from_bytes(frames[offset + 3:offset + 6], 'little', signed=True)
        sample = min(32767, (left + right + 256) // 512)
        struct.pack_into('<h', mono, offset // 3, sample)
    target = ART.parents[1] / 'Saved' / 'WeaponAudio' / 'ApprovedLasers' / master.name
    target.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(target), 'wb') as spatial:
        spatial.setparams((1, 2, 48000, 0, 'NONE', 'not compressed'))
        spatial.writeframes(mono)
    return target


def main():
    chosen = re.search(r'-WeaponAudio=([\w,]+)', ue.SystemLibrary.get_command_line())
    names = chosen.group(1).split(',') if chosen else list(VOICES)
    if names == ['ApprovedLasers']:
        names = APPROVED
    unknown = [n for n in names if n not in VOICES + APPROVED]
    if unknown:
        raise RuntimeError(f'{unknown} are not voices this importer owns')
    tasks = []
    for name in names:
        task = ue.AssetImportTask()
        task.filename = str(import_source(name))
        task.destination_path = DEST
        task.automated = True
        task.replace_existing = True
        task.save = False
        tasks.append(task)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for name, task in zip(names, tasks):
        with wave.open(task.filename, 'rb') as source:
            channels, rate, duration = source.getnchannels(), source.getframerate(), source.getnframes() / source.getframerate()
        sound = assets.load_asset(f'{DEST}/{name}')
        if not isinstance(sound, ue.SoundWave) or channels != 1 or rate != 48000 or sound.get_editor_property('num_channels') != 1 \
                or sound.get_editor_property('imported_sample_rate') != rate or abs(sound.duration - duration) > .002:
            raise RuntimeError(f'{name}: the SoundWave does not match {task.filename} as spatial mono 48 kHz')
        sound.set_editor_property('looping', False)
        sound.set_editor_property('loading_behavior', ue.SoundWaveLoadingBehavior.FORCE_INLINE)
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        if not assets.save_loaded_asset(sound, False):
            raise RuntimeError(f'Could not save {sound.get_path_name()}')
        ue.log(f'{name} imported, {sound.duration:.3f} s')
    ue.log(f'WEAPON AUDIO IMPORT COMPLETE: {len(names)} voices in {DEST}')


if __name__ == '__main__':
    main()
