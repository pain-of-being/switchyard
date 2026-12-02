"""Prepare targeting cues. Supply the October 2017 Sounds.pak for the private cockpit audio.
Without an archive, generate the shared cockpit voice with eSpeak NG and synthesize the lock tones.
"""
import argparse
import subprocess
import tempfile
import wave
from pathlib import Path
from zipfile import ZipFile

import numpy as np

from bring_over_classic_audio import recording, save_wave
from classic_sound_bank import SoundBank
from mix_classic_lasers import RATE, SOURCE

CLASSIC = SOURCE.parents[1] / "Saved/ClassicTargeting2017"
VOICE = ("TargetAcquired", "NewTargetAcquired")
LOCK = ("MissileAcquiring", "MissileAcquired", "MissileLost")


def extract(path):
    with ZipFile(path) as archive:
        dialogue = SoundBank(archive, "Sounds/dialogue_eng/dialogue_eng_bank00.fsb")
        cockpit = SoundBank(archive, "Sounds/cockpit/cockpit_bank00.fsb")
        for name, take in zip(VOICE, ("target_acquired", "new_target_acquired")):
            save_wave({}, name, recording(dialogue, take), wave_dir=CLASSIC / "Waves")
        for name, take in zip(LOCK, ("missile_acquiring_lock2", "missile_acquired1", "missile_target_lost1")):
            pitch = .38 if name == "MissileAcquiring" else 0.
            save_wave({}, name, recording(cockpit, take, pitch, stereo=True), wave_dir=CLASSIC / "Waves")


def synthesize():
    with tempfile.TemporaryDirectory() as directory:
        for name, line in zip(VOICE, ("Target acquired.", "New target acquired.")):
            wav = Path(directory) / (name + ".wav")
            subprocess.run(["espeak-ng", "-v", "en-us+f3", "-s", "156", "-w", str(wav), line], check=True)
            with wave.open(str(wav)) as sound:
                raw = np.frombuffer(sound.readframes(sound.getnframes()), "<i2") / 32768.
                samples = np.interp(np.arange(round(len(raw)*RATE/sound.getframerate())) *
                                    sound.getframerate()/RATE, np.arange(len(raw)), raw)
            save_wave({}, name, samples, wave_dir=SOURCE)
    for name, start, stop, duration in zip(LOCK, (625, 790, 730), (735, 1050, 460), (.42, .27, .34)):
        t = np.arange(round(duration*RATE))/RATE
        phase = 2.*np.pi*(start*t + (stop-start)*t*t/(2.*duration))
        envelope = np.sin(np.pi*np.minimum(t/.15, 1.))**2 if name == "MissileAcquiring" else np.sin(np.pi*t/duration)**.65
        save_wave({}, name, .7*envelope*(np.sin(phase) + .15*np.sin(2.*phase)), wave_dir=SOURCE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?")
    source = parser.parse_args().archive
    if source:
        extract(source)
    else:
        synthesize()
