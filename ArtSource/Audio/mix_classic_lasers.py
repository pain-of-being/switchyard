"""Layer the October 2017 MWO Clan laser shots on the five authored Timber Wolf emitters.

python mix_classic_lasers.py <Game/Sounds.pak> [--legacy-db -4]
Requires NumPy. Writes mono 48 kHz waves to Saved/LaserMix2017/Waves.
"""
import argparse
import math
from pathlib import Path
import wave
from zipfile import ZipFile

import numpy as np

from classic_sound_bank import SoundBank


SOURCE = Path(__file__).resolve().parent
OUTPUT = SOURCE.parents[1] / "Saved/LaserMix2017/Waves"
RATE = 48000
BANK = "Sounds/weapons_clan/weapons_clan_bank01.fsb"
LAYERS = {
    "LARGELASER", "MEDIUMLASER2", "laser1_8", "laser_internal3", "clan pulse4",
}
SHOTS = (
    ("LaserBurn", "large", 0, 1.25), ("LaserBurnRight", "large", 1, 1.25),
    ("ERMediumBurn", "medium", 0, 1.05), ("ERMediumBurnRight", "medium", 1, 1.05),
    ("PulseFire", "pulse", None, .80),
)


def recordings(archive):
    with ZipFile(archive) as pak:
        bank = SoundBank(pak, BANK)
    result = {}
    for name in LAYERS:
        rate, samples = bank.pcm(name)
        if rate != 32000 or samples.shape[1] != 2:
            raise ValueError(f"Unexpected Clan laser format for {name}")
        result[name] = samples
    return result


def render(samples, name, channel, pitch):
    source = samples[name]
    source = source.mean(axis=1) if channel is None else source[:, channel]
    step = 32000 * 2.**pitch / RATE
    positions = np.arange(math.ceil(len(source) / step)) * step
    return np.interp(positions, np.arange(len(source)), source, right=0.)


def add(clip, source, offset=0, gain=1., release=.018):
    length = min(len(source), len(clip) - offset)
    part = source[:length].copy()
    tail = min(length, round(RATE * release))
    part[-tail:] *= .5 + .5 * np.cos(np.linspace(0., math.pi, tail))
    clip[offset:offset + length] += gain * part


def weighted_rms(clip):
    # BS.1770 K-weighting at 48 kHz. Pad before filtering to avoid circular wraparound at the attack.
    n = 1 << (len(clip) + RATE // 4 - 1).bit_length()
    z = np.exp(-2j * math.pi * np.fft.rfftfreq(n))
    shelf = (1.53512486 - 2.69169619*z + 1.19839281*z*z) / (1 - 1.69065929*z + .73248077*z*z)
    high_pass = (1 - 2*z + z*z) / (1 - 1.99004745*z + .99007225*z*z)
    filtered = np.fft.irfft(np.fft.rfft(clip, n) * shelf * high_pass, n)[:len(clip)]
    return np.sqrt(np.mean(filtered**2))


def original_layer(samples, weapon, channel, frames, burn):
    layer = np.zeros(frames)
    gate = round(burn * RATE)
    if weapon == "pulse":
        # The original file already contains the pulse train. Release it once at our beam-off time.
        add(layer[:gate], render(samples, "clan pulse4", None, .01), release=.020)
    else:
        pitch = -.224167 - .01  # Sound definition and first-person fire event, both in octaves.
        if weapon == "large":
            add(layer, render(samples, "LARGELASER", channel, pitch))
        else:
            add(layer, render(samples, "MEDIUMLASER2", channel, pitch), gain=.73)
            add(layer, render(samples, "laser1_8", channel, -.01), gain=.50)
        # Both ER weapons call the same post-fire event. Tuck it into the existing mechanical release.
        add(layer, render(samples, "laser_internal3", channel, 0.), gate, gain=.30, release=.065)
    layer[:48] *= np.linspace(0., 1., 48)
    return layer


def mix(name, weapon, channel, burn, samples, relative_db):
    with wave.open(str(SOURCE / (name + ".wav")), "rb") as source:
        if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, RATE):
            raise ValueError(f"Unexpected authored format for {name}")
        dry = np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(float) / 32768.
    layer = original_layer(samples, weapon, channel, len(dry), burn)
    reference = weighted_rms(dry)
    combined = dry + layer * (10.**(relative_db / 20.) * reference / weighted_rms(layer))
    combined *= reference / weighted_rms(combined)
    peak = np.max(np.abs(combined))
    if not np.isfinite(peak) or peak >= 1.:
        raise ValueError(f"{name} would clip at this mix setting")
    dest = OUTPUT / (name + ".wav")
    with wave.open(str(dest.with_suffix(".tmp")), "wb") as output:
        output.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        output.writeframes(np.rint(combined * 32767.).astype("<i2").tobytes())
    dest.with_suffix(".tmp").replace(dest)
    print(f"{name}: {len(dry)/RATE:.2f} s, peak {20 * math.log10(peak):.1f} dBFS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--legacy-db", type=float, default=-4., help="Level of the MWO layer relative to the authored shot")
    args = parser.parse_args()
    samples = recordings(args.archive)
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for shot in SHOTS:
        mix(*shot, samples, args.legacy_db)
