"""Generate cockpit computer voices and thermal alerts, or prepare the private 2017 sound sources."""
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

# October 2017 Objects.pak, Objects/mechs/{BitchinBetty-en,shared-sounds}.xml.
# The overheat effect's FMOD project resolves its damage/overheat sounddef to steam1.
SOURCES = {
    "GaussAmmoLow": ("dialogue_eng", "gauss_ammo_25%", "Gauss ammo at twenty-five percent."),
    "GaussAmmoEmpty": ("dialogue_eng", "gauss_ammo_depleted", "Gauss ammo depleted."),
    "HeatCritical": ("dialogue_eng", "heatlevel_critical", "Heat level critical."),
    "OverrideEngaged": ("dialogue_eng", "override_engaged", "Override engaged."),
    "SystemsOffline": ("dialogue_eng", "system_offline", "Systems offline."),
    "ReactorOnline": ("dialogue_eng", "reactor_online", "Reactor online."),
    "HeatWarning": ("cockpit", "warning_overheating", None),
    "OverheatVent": ("cockpit", "steam1", None),
}


def synthesize(name, phrase):
    if phrase:
        with tempfile.TemporaryDirectory() as directory:
            filename = Path(directory) / "voice.wav"
            subprocess.run(["espeak-ng", "-v", "en-us+f3", "-s", "156", "-w", str(filename), phrase], check=True)
            with wave.open(str(filename)) as voice:
                rate = voice.getframerate()
                data = np.frombuffer(voice.readframes(voice.getnframes()), "<i2") / 32768.
            return np.interp(np.arange(round(len(data)*RATE/rate))*rate/RATE, np.arange(len(data)), data)
    if name == "HeatWarning":
        t = np.arange(round(.56*RATE)) / RATE
        pulse = (np.sin(np.pi*np.minimum((t % .28) / .19, 1.))**2)
        return .48*pulse*(np.sin(2*np.pi*635*t) + .21*np.sin(2*np.pi*944*t))
    t = np.arange(round(.88*RATE)) / RATE
    noise = np.random.default_rng(173).normal(0., .25, len(t))
    hiss = noise - np.convolve(noise, np.ones(13)/13, mode="same")
    return hiss * np.minimum(t/.025, 1.) * np.exp(-4*t) * np.minimum((.88-t)/.07, 1.)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?")
    args = parser.parse_args()
    if not args.archive:
        for name, (_, _, phrase) in SOURCES.items():
            save_wave({}, name, synthesize(name, phrase), wave_dir=SOURCE)
        return
    out = SOURCE.parents[1] / "Saved/ClassicCockpit2017/Waves"
    with ZipFile(args.archive) as archive:
        banks = {group: SoundBank(archive, f"Sounds/{group}/{group}_bank00.fsb") for group in ("dialogue_eng", "cockpit")}
        for name, (group, sample, _) in SOURCES.items():
            audio = recording(banks[group], sample, -.05 if name == "OverheatVent" else 0., stereo=group == "cockpit")
            save_wave({}, name, audio, wave_dir=out)


if __name__ == "__main__":
    main()
