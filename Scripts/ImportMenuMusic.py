"""Import the public menu score, or locally prepared songs with -CuratedMenuMusic."""
import json
import re
import wave
from pathlib import Path

import unreal


project = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()


def import_song(source, destination, looping):
    with wave.open(str(source), 'rb') as master:
        if (master.getnchannels(), master.getframerate(), master.getsampwidth()) != (2, 48000, 2):
            raise ValueError(f'{source} requires a 48 kHz stereo PCM16 master')
        duration = master.getnframes() / master.getframerate()
    if duration <= 0:
        raise ValueError(f'Empty track {source}')
    task = unreal.AssetImportTask()
    task.filename = str(source)
    task.destination_path = destination
    task.automated = True
    task.replace_existing = True
    asset_tools.import_asset_tasks([task])
    sound = assets.load_asset(f'{destination}/{source.stem}')
    if not task.imported_object_paths or not isinstance(sound, unreal.SoundWave):
        raise RuntimeError(f'Could not import {source}')
    if sound.get_editor_property('num_channels') != 2 or abs(sound.duration - duration) > 0.01:
        raise RuntimeError(f'The imported sound differs from the stereo master {source}')
    sound.set_editor_property('looping', looping)
    sound.set_editor_property('sound_group', unreal.SoundGroup.SOUNDGROUP_MUSIC)
    sound.set_editor_property('loading_behavior', unreal.SoundWaveLoadingBehavior.PRIME_ON_LOAD)
    sound.set_sound_asset_compression_type(unreal.SoundAssetCompressionType.BINK_AUDIO)
    sound.set_editor_property('compression_quality', 80)
    if not assets.save_loaded_asset(sound, only_if_is_dirty=False):
        raise RuntimeError(f'Could not save {sound.get_path_name()}')
    unreal.log(f'Menu music import passed | {sound.get_path_name()} | {duration:.3f} s stereo')


def import_playlist():
    destination = '/Game/LocalPlaytests/MenuMusic'
    manifest = json.loads((project / 'ArtSource/MenuMusic/CuratedPlaylist.json').read_text(encoding='utf-8'))
    ids = [track['id'] for track in manifest['tracks']]
    if not ids or len(set(ids)) != len(ids) or not all(re.fullmatch(r'Menu_[A-Za-z0-9_]+', key) for key in ids):
        raise ValueError('Playlist entries need unique Menu_ asset IDs')
    playlist_type = unreal.load_class(None, '/Script/MechPrototype.RangeMenuPlaylist')
    if not playlist_type:
        raise RuntimeError('Build the editor with RangeMenuPlaylist before importing')
    sources = [project / 'Saved/MenuMusic/Curated/Waves' / (key + '.wav') for key in ids]
    for source in sources:
        if not source.is_file():
            raise FileNotFoundError(source)
    for source in sources:
        import_song(source, destination, False)
        unreal.SystemLibrary.collect_garbage()
    name = 'DA_MenuPlaylist'
    if assets.does_asset_exist(f'{destination}/{name}'):
        playlist = assets.load_asset(f'{destination}/{name}')
    else:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class', playlist_type)
        playlist = asset_tools.create_asset(name, destination, playlist_type, factory)
    songs = [assets.load_asset(f'{destination}/{key}') for key in ids]
    playlist.set_editor_property('tracks', songs)
    if list(playlist.get_editor_property('tracks')) != songs or not assets.save_loaded_asset(playlist, only_if_is_dirty=False):
        raise RuntimeError('Could not save the complete menu playlist')
    unreal.log(f'Curated menu playlist saved | {len(ids)} songs | {sum(song.duration for song in songs):.3f} s')


if '-CuratedMenuMusic' in unreal.SystemLibrary.get_command_line():
    import_playlist()
else:
    import_song(project / 'Saved/MenuMusic/Render/HangarScore.wav', '/Game/Switchyard/Audio/Music', True)
