"""Prepare the 2017 Timber Wolf machinery and Canyon soundscape from Game/Sounds.pak."""
import argparse
import json
import math
import hashlib
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
import wave
from zipfile import ZipFile

import numpy as np

import classic_canyon_audio as canyon
from classic_sound_bank import SoundBank
from mix_classic_lasers import RATE, SOURCE, weighted_rms


PROJECT = SOURCE.parents[1]
OUTPUT = PROJECT / "Saved/ClassicAudio2017"
HULL = "Sounds/mech_clan_timberwolf/mech_clan_timberwolf.fsb"
MECH = "Sounds/mech/mech.fsb"
FOOTSTEP_HULL_DB = -16.


def recording(bank, name, octaves=0., *, loop=False, stereo=False):
    rate, audio = bank.pcm(name, looped=loop)
    if not stereo:
        audio = audio.mean(axis=1)
    step = rate * 2.**octaves / RATE
    times = np.arange(max(1, round(len(audio) / step))) * step
    x = np.arange(len(audio))
    if audio.ndim == 2:
        audio = np.column_stack([np.interp(times, x, channel) for channel in audio.T])
    else:
        audio = np.interp(times, x, audio)
    if loop:
        # Join the tail to the head over 35 ms, keeping a continuous cyclic waveform.
        overlap = min(round(.035 * RATE), len(audio) // 8)
        if overlap:
            ramp = .5 - .5 * np.cos(np.linspace(0., math.pi, overlap))
            if audio.ndim == 2:
                ramp = ramp[:, None]
            audio = np.concatenate((audio[-overlap:] * (1.-ramp) + audio[:overlap] * ramp,
                                    audio[overlap:-overlap]))
    return audio


def repeat_to(audio, size):
    # Preserve the original key, even when two loops have incommensurate periods.
    overlap = min(round(.14 * RATE), size // 6)
    render = np.resize(audio, size + overlap)
    ramp = .5 - .5 * np.cos(np.linspace(0., math.pi, overlap))
    render[:overlap] = render[size:] * (1.-ramp) + render[:overlap] * ramp
    return render[:size]


def dry_voice(name):
    with wave.open(str(SOURCE / (name + ".wav")), "rb") as source:
        if (source.getframerate(), source.getsampwidth(), source.getnchannels()) != (RATE, 2, 1):
            raise ValueError(f"Unexpected authored format: {name}")
        return np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(float) / 32768.


def layer(dry, old):
    size = max(len(dry), len(old))
    original = np.pad(dry, (0, size-len(dry)))
    old = np.pad(old, (0, size-len(old)))
    level = weighted_rms(original)
    # Let the vintage machinery lead slightly while retaining the existing mechanical attack.
    mixed = original + old * (1.26 * level / weighted_rms(old))
    return mixed * (level / weighted_rms(mixed))


def rms_envelope(source):
    hop = RATE // 100
    padded = np.pad(source, (0, -len(source) % hop))
    rms = np.sqrt(np.mean(padded.reshape(-1, hop)**2, axis=1))
    return np.interp(np.arange(len(source)), (np.arange(len(rms)) + .5)*hop, rms)


def accent(source, dry, db=-9.):
    """Follow the transient's envelope so a prototype motor bed adds no extra attack or tail."""
    shaped = repeat_to(dry, len(source)) * rms_envelope(source)
    return source + shaped * (weighted_rms(source) / weighted_rms(shaped)) * 10.**(db/20.)


def save_wave(voices, name, audio, loop=False, *, output=OUTPUT, wave_dir=None):
    peak = np.max(np.abs(audio))
    if not np.isfinite(peak) or peak < .0001:
        raise ValueError(f"Empty or invalid recording: {name}")
    audio = audio * min(1., .93 / peak)
    dest = (wave_dir or output / "Waves") / (name + ".wav")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(dest.with_suffix(".tmp")), "wb") as w:
        w.setparams((audio.shape[1] if audio.ndim == 2 else 1, 2, RATE, 0, "NONE", "not compressed"))
        w.writeframes(np.rint(audio * 32767.).astype("<i2").tobytes())
    dest.with_suffix(".tmp").replace(dest)
    voices[name] = {"loop": loop}
    print(f"{name}: {len(audio)/RATE:.2f} s")


def machinery(pak, voices):
    hull = SoundBank(pak, HULL)
    idle = dry_voice("ReactorIdle")
    save_wave(voices, "ReactorIdle", layer(idle, repeat_to(recording(hull, "timber_engine2", loop=True), len(idle))), True)
    drive = dry_voice("DriveLoad")
    load = repeat_to(recording(hull, "engine_2", loop=True), len(drive))
    move = repeat_to(recording(hull, "move_1", loop=True), len(drive))
    # The two moving layers have full-speed gains of 0.220 and 0.151 in timberwolf_engine.
    save_wave(voices, "DriveLoad", layer(drive, .220 * load + .151 * move), True)
    computer = recording(hull, "computerhum11", loop=True)
    electronics = recording(hull, "computerhum3", loop=True)
    size = len(computer)
    hum = .586 * .445 * computer + .327 * .759 * repeat_to(electronics, size)
    save_wave(voices, "CockpitHum", hum, True)
    for name, take, pitch, loop in (("TorsoYaw", "twist_5_FX", -.12, True), ("TorsoPitch", "twist_4", -.70, True),
                                   ("PowerUp", "timber_powerup", -.20, False), ("PowerDown", "timber_powerdown", -.10, False)):
        source = recording(hull, take, pitch, loop=loop)
        save_wave(voices, name, accent(source, drive if loop else idle), loop)
        voices[name].update(authored="DriveLoad" if loop else "ReactorIdle",
                            sources=[dict(bank=HULL, take=take, octaves=pitch)])

    footsteps(pak, voices)


def mix_footstep(contact, dry):
    # Each client take supplies its own pad strike or splash. The hull answers once as the foot loads.
    support = np.zeros_like(contact)
    count = min(len(contact), len(dry))
    support[:count] = dry[:count] * rms_envelope(contact)[:count]
    mixed = contact + support * (weighted_rms(contact) / weighted_rms(support)) * 10.**(FOOTSTEP_HULL_DB/20.)
    # Some bank edits start above zero. Ease the sample boundaries without moving the impact.
    attack, release = round(.002 * RATE), round(.005 * RATE)
    mixed[:attack] *= .5 - .5 * np.cos(np.linspace(0., math.pi, attack))
    mixed[-release:] *= .5 + .5 * np.cos(np.linspace(0., math.pi, release))
    # Match energy per landing across takes of different lengths, including the long cockpit tails.
    level = weighted_rms(dry) * math.sqrt(len(dry) / len(contact))
    return mixed * (level / weighted_rms(mixed))


def footsteps(pak, voices, *, exterior_only=False, output=OUTPUT):
    mech = SoundBank(pak, MECH)
    perspectives = (("Outside", "_TP"),) if exterior_only else (("", ""), ("Outside", "_TP"))
    for index in range(1, 5):
        dry = dry_voice("FootfallLeft" if index % 2 else "FootfallRight")
        for surface, prefix, pitch in (("Ground", "Footstep_update", -.39 + .07), ("Water", "footstep_water", -.39 + .36)):
            for perspective, suffix in perspectives:
                take = prefix + suffix + str(index)
                name = f"Step{surface}{perspective}{index}"
                save_wave(voices, name, mix_footstep(recording(mech, take, pitch), dry), output=output)
                voices[name].update(authored="FootfallLeft" if index % 2 else "FootfallRight",
                                    authored_db_relative_to_contact=FOOTSTEP_HULL_DB,
                                    sources=[dict(bank=MECH, take=take, octaves=pitch)])


def soundscape(pak, level_path, voices):
    if not level_path.is_file():
        print("Canyon level.pak was not alongside Sounds.pak; prepared the Timber Wolf sounds only.")
        (OUTPUT / "Canyon.json").write_text("null\n")
        return
    if hashlib.sha1(level_path.read_bytes()).hexdigest() != canyon.LEVEL_SHA1:
        raise ValueError("The adjacent Canyon level is not the October 2017 version")
    sys.path.insert(0, str(PROJECT / "ArtSource/Canyon"))
    from retail_terrain import sectors, export_water
    with ZipFile(level_path) as level:
        data = level.read("terrain/terrain.dat")
        _, scene = sectors(data)
        mission = ET.fromstring(level.read("mission_mission0.xml"))
        triangles = (100. * export_water(data, scene, mission, None)).reshape(-1, 3).round(2).tolist()
    areas, sites, takes = canyon.placements(mission, pak)
    bank = SoundBank(pak, canyon.BANK)
    beds = []
    for area in areas:
        name = area["name"]
        wave_data = recording(bank, area["waves"][0], area["pitch"], loop=True, stereo=True)
        save_wave(voices, name, wave_data, True)
        beds.append({"sound": name, "gain": area["gain"], "radius": area["radius"], "polygon": area["polygon"]})
    gusts = []
    for i, take in enumerate(takes, 1):
        name = f"CanyonGust{i}"
        save_wave(voices, name, recording(bank, take))
        gusts.append(name)
    payload = {"beds": beds, "gusts": gusts, "sites": sites, "water": triangles}
    (OUTPUT / "Canyon.json").write_text(json.dumps(payload, separators=(",", ":")) + "\n")
    print(f"Canyon: {len(beds)} water beds, {len(payload['sites'])} whirlwind sites, {len(triangles)//3} water triangles")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    voices = {}
    with ZipFile(args.archive) as pak:
        machinery(pak, voices)
        soundscape(pak, args.archive.parent / canyon.LEVEL, voices)
    (OUTPUT / "Voices.json").write_text(json.dumps(voices, indent=2) + "\n")
