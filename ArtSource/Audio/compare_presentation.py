"""Render the listening comparisons and the measurements for the presentation voices.

python compare_presentation.py [--output DIR]
Requires NumPy. Reads the authored WAVs beside this script, Saved/PresentationAudio2017/Previous (the voices before
presentation_weapons.py), Saved/ClassicWeapons2017 and Saved/ClassicAudio2017, so what it writes holds October 2017
recordings and stays in Saved/PresentationAudio2017/Compare:

  Steps_Cockpit.wav, Steps_Outside.wav   six strides each of ground (dirt), sand and rock, at a walking cadence
  Steps_TakeByTake.wav                    take 1..4 of ground, sand and rock in turn, cockpit and then outside
  Weapons_BeforeAfter.wav                 for each weapon: the mix it played, the new authored voice alone, the new mix
  Weapons_Authored.wav                    the authored voices alone, before and after (what a build without 2017 audio plays)
  Index.json, Index.txt                   what is where, in seconds
  ../Measurements.json                    levels, spectra, distinctions and the wubs' timing and pitch
"""
import argparse
import json
import math
import wave
from pathlib import Path

import numpy as np

from mix_classic_lasers import RATE, SOURCE

PROJECT = SOURCE.parents[1]
ROOT = PROJECT / "Saved/PresentationAudio2017"
CADENCE = .62  # Seconds between footfalls, and the gain a loaded step is played at (TimberWolfMeshComponent::Footfall).
STEP_GAIN = .62
WUBS = (.045, .285, .525)
# Mix key, the new authored voice it is built on, the authored voice it was built on, and what it is.
WEAPONS = (("ISPPCFire", "PPCFire", "PulseFire", "PPC, fired"), ("ISPPCArmor", "PPCArmor", "GaussArmor", "PPC, on armour"),
           ("ISPPCTerrain", "PPCTerrain", "GaussTerrain", "PPC, on terrain"),
           ("ISMediumPulseFire", "ISPulseFire", "PulseFire", "medium pulse laser, fired"),
           ("ISGaussFire", "GaussFire", "GaussFire", "Inner Sphere Gauss, fired"), ("ClanGaussFire", "GaussFire", "GaussFire", "Clan Gauss, fired"),
           ("ISGaussArmor", "GaussArmor", "GaussArmor", "Gauss, on armour"), ("ISGaussTerrain", "GaussTerrain", "GaussTerrain", "Gauss, on terrain"),
           ("ClanGaussArmor", "GaussArmor", "GaussArmor", "Clan Gauss, on armour"), ("ClanGaussTerrain", "GaussTerrain", "GaussTerrain", "Clan Gauss, on terrain"))
EDGES = [40. * 2. ** (k / 3.) for k in range(25)]
BANDS = ((0, 60), (60, 150), (150, 400), (400, 1000), (1000, 2500), (2500, 6000), (6000, 24000))


def read(path):
    with wave.open(str(path), "rb") as source:
        if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, RATE):
            raise ValueError(f"Unexpected format: {path}")
        return np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(float) / 32768.


def write(path, x):
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as output:
        output.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        output.writeframes(np.rint(np.clip(x, -1., 1.) * 32767.).astype("<i2").tobytes())


def decibels(x):
    return 20. * math.log10(max(float(x), 1e-12))


def k_weighted(x):
    n = 1 << (len(x) + RATE // 4 - 1).bit_length()
    z = np.exp(-2j * math.pi * np.fft.rfftfreq(n))
    shelf = (1.53512486 - 2.69169619 * z + 1.19839281 * z * z) / (1 - 1.69065929 * z + .73248077 * z * z)
    high_pass = (1 - 2 * z + z * z) / (1 - 1.99004745 * z + .99007225 * z * z)
    return np.fft.irfft(np.fft.rfft(x, n) * shelf * high_pass, n)[:len(x)]


def loudness(x):
    """K-weighted level of the whole file, of its loudest 400 ms (BS.1770 momentary) and of its loudest 100 ms, in dB."""
    y = k_weighted(np.pad(x, (0, RATE // 2)))
    window = lambda s, hop: max(decibels(np.sqrt(np.mean(y[i:i + s] ** 2))) for i in range(0, max(1, len(x) - s // 4), hop))
    return {"k_file_db": round(decibels(np.sqrt(np.mean(k_weighted(x) ** 2))), 1), "momentary_400ms_db": round(window(round(.4 * RATE), round(.1 * RATE)), 1),
            "short_100ms_db": round(window(round(.1 * RATE), round(.05 * RATE)), 1), "peak_dbfs": round(decibels(np.abs(x).max()), 1)}


def third_octave(x):
    n = 1 << (len(x) - 1).bit_length()
    power = np.abs(np.fft.rfft(x * np.hanning(len(x)), n)) ** 2
    f = np.fft.rfftfreq(n, 1. / RATE)
    level = np.array([power[(f >= a) & (f < b)].sum() for a, b in zip(EDGES[:-1], EDGES[1:])])
    return 10. * np.log10(level / level.sum() + 1e-12)


def distance(a, b):
    return round(float(np.sqrt(np.mean((third_octave(a) - third_octave(b)) ** 2))), 1)


def shape(x):
    n = 1 << (len(x) - 1).bit_length()
    power = np.abs(np.fft.rfft(x * np.hanning(len(x)), n)) ** 2
    f = np.fft.rfftfreq(n, 1. / RATE)
    share = [power[(f >= a) & (f < b)].sum() / power.sum() * 100. for a, b in BANDS]
    envelope = np.sqrt(np.convolve(x ** 2, np.ones(RATE // 200) / (RATE // 200), "same"))[::RATE // 200]
    d = 20. * np.log10(envelope / envelope.max() + 1e-9)
    return {"seconds": round(len(x) / RATE, 3), "centroid_hz": round(float((power * f).sum() / power.sum())),
            "band_share_percent": dict(zip(("<60", "60-150", "150-400", "400-1k", "1-2.5k", "2.5-6k", ">6k"), (round(s, 1) for s in share))),
            "to_minus_40_db_s": round((np.nonzero(d > -40)[0][-1] + 1) * .005, 3), "peak_ms": round(float(np.argmax(envelope)) * 5.)}


def wubs(x):
    """Where the three wubs swell and what they are tuned to: the strongest periodicity in the 30 ms after each swell."""
    smooth = np.sqrt(np.convolve(x ** 2, np.ones(RATE // 100) / (RATE // 100), "same"))
    found = []
    for onset in WUBS:
        i0 = round(onset * RATE)
        top = i0 + int(np.argmax(smooth[i0:i0 + round(.08 * RATE)]))
        # Pitch at the swell's end, once the pitch has settled from its opening zip, by autocorrelation.
        s = x[top + round(.01 * RATE):top + round(.04 * RATE)] * np.hanning(round(.03 * RATE))
        ac = np.fft.irfft(np.abs(np.fft.rfft(s, 8192)) ** 2, 8192)
        lo, hi = round(RATE / 400.), round(RATE / 90.)
        lag = lo + int(np.argmax(ac[lo:hi]))
        found.append({"onset_s": onset, "swells_at_s": round(top / RATE, 3), "f0_hz": round(RATE / lag, 1), "periodicity": round(float(ac[lag] / ac[0]), 2)})
    gaps = [round(decibels(smooth[round((b - .012) * RATE)]) - decibels(smooth[round(a * RATE) + int(np.argmax(smooth[round(a * RATE):round((a + .08) * RATE)]))]), 1)
            for a, b in zip(WUBS, WUBS[1:])]
    return {"wubs": found, "level_just_before_next_wub_db": gaps}


def sequence(items, gap=.5, tail=1.):
    """Lay clips one after another, each at its stated start (seconds), and return the sum and the index of where each went."""
    index, clip, start = [], np.zeros(0), 0.
    for label, x in items:
        at = round(start * RATE)
        clip = np.pad(clip, (0, max(0, at + len(x) - len(clip))))
        clip[at:at + len(x)] += x
        index.append({"label": label, "start_s": round(start, 3), "seconds": round(len(x) / RATE, 3)})
        start += len(x) / RATE + gap
    return np.pad(clip, (0, round(tail * RATE))), index


def strides(clips, count=6):
    """`count` footfalls at a walking cadence, takes 1, 2, 3, 4, 1, 2 (left foot 1 and 3, right foot 2 and 4), overlapping as they do in play."""
    length = round(((count - 1) * CADENCE) * RATE) + max(len(c) for c in clips)
    clip = np.zeros(length)
    for i in range(count):
        take = clips[i % len(clips)] * STEP_GAIN
        clip[round(i * CADENCE * RATE):round(i * CADENCE * RATE) + len(take)] += take
    return clip


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--authored", type=Path, default=SOURCE, help="Directory of the authored WAVs")
    parser.add_argument("--previous", type=Path, default=ROOT / "Previous", help="Directory with Authored/ and ClassicWeapons2017/Waves/ from before")
    parser.add_argument("--weapons", type=Path, default=PROJECT / "Saved/ClassicWeapons2017/Waves", help="The new weapon mixes")
    parser.add_argument("--ground", type=Path, default=PROJECT / "Saved/ClassicAudio2017/Waves", help="The ground contacts")
    parser.add_argument("--steps", type=Path, default=ROOT / "Waves", help="The sand and rock steps")
    parser.add_argument("--output", type=Path, default=ROOT, help="Directory for Compare/ and Measurements.json")
    args = parser.parse_args()
    compare, index, measured = args.output / "Compare", {}, {}

    # Steps: material by material in a stride, and take by take.
    for perspective, name in (("", "Cockpit"), ("Outside", "Outside")):
        sources = {"Ground (dirt)": [read(args.ground / f"StepGround{perspective}{t}.wav") for t in range(1, 5)],
                   "Sand": [read(args.steps / f"StepSand{perspective}{t}.wav") for t in range(1, 5)],
                   "Rock": [read(args.steps / f"StepRock{perspective}{t}.wav") for t in range(1, 5)]}
        clip, index[f"Steps_{name}.wav"] = sequence([(f"{label}, six strides at {CADENCE} s", strides(takes)) for label, takes in sources.items()], gap=.6)
        write(compare / f"Steps_{name}.wav", clip)
    items = []
    for perspective in ("", "Outside"):
        for t in range(1, 5):
            for label, prefix in (("Ground", "StepGround"), ("Sand", "StepSand"), ("Rock", "StepRock")):
                folder = args.ground if label == "Ground" else args.steps
                items.append((f"{prefix}{perspective}{t}", read(folder / f"{prefix}{perspective}{t}.wav") * STEP_GAIN))
    clip, index["Steps_TakeByTake.wav"] = sequence(items, gap=.45)
    write(compare / "Steps_TakeByTake.wav", clip)

    # Weapons: what played, the new authored voice, and what plays now.
    before, authored_pairs, rows = [], [], {}
    for key, new, old, what in WEAPONS:
        was = read(args.previous / "ClassicWeapons2017/Waves" / f"{key}.wav")
        plain, now = read(args.authored / f"{new}.wav"), read(args.weapons / f"{key}.wav")
        before += [(f"{key} before: the mix that played ({what})", was), (f"{key} new authored voice {new}.wav alone", plain), (f"{key} after: the new mix", now)]
        before.append(("", np.zeros(round(.7 * RATE))))
        rows[key] = {"what": what, "new_authored": new + ".wav", "built_on_before": old + ".wav", "authored_now": loudness(plain), "authored_before": loudness(read(args.previous / "Authored" / f"{old}.wav")),
                     "mix_before": loudness(was), "mix_after": loudness(now), "mix_shape_before": shape(was), "mix_shape_after": shape(now),
                     "mix_spectral_distance_before_to_after_db": distance(was, now)}
    clip, index["Weapons_BeforeAfter.wav"] = sequence(before, gap=.55)
    write(compare / "Weapons_BeforeAfter.wav", clip)
    seen, items = set(), []
    for key, new, old, what in WEAPONS:
        if new not in seen:
            seen.add(new)
            items += [(f"{old}.wav as it was ({what})", read(args.previous / "Authored" / f"{old}.wav")), (f"{new}.wav now", read(args.authored / f"{new}.wav")), ("", np.zeros(round(.7 * RATE)))]
    clip, index["Weapons_Authored.wav"] = sequence(items, gap=.55)
    write(compare / "Weapons_Authored.wav", clip)

    # Measurements.
    voices = {n: read(args.authored / f"{n}.wav") for n in ("PPCFire", "PPCArmor", "PPCTerrain", "ISPulseFire", "GaussFire", "GaussArmor", "GaussTerrain", "PulseFire")}
    old = {n: read(args.previous / "Authored" / f"{n}.wav") for n in ("PulseFire", "GaussFire", "GaussArmor", "GaussTerrain")}
    fires = {"PulseFire (Clan pulse, unchanged)": voices["PulseFire"], "PPCFire": voices["PPCFire"], "ISPulseFire": voices["ISPulseFire"], "GaussFire": voices["GaussFire"], "GaussFire before": old["GaussFire"]}
    hits = {"PPCArmor": voices["PPCArmor"], "GaussArmor": voices["GaussArmor"], "GaussArmor before": old["GaussArmor"], "PPCTerrain": voices["PPCTerrain"], "GaussTerrain": voices["GaussTerrain"],
            "GaussTerrain before": old["GaussTerrain"]}
    measured["authored"] = {n: dict(loudness(x), **shape(x)) for n, x in voices.items()}
    measured["authored_before"] = {n: dict(loudness(x), **shape(x)) for n, x in old.items()}
    measured["ISPulseFire_wubs"] = wubs(voices["ISPulseFire"])
    measured["spectral_distance_db_fires"] = {a: {b: distance(x, y) for b, y in fires.items()} for a, x in fires.items()}
    measured["spectral_distance_db_contacts"] = {a: {b: distance(x, y) for b, y in hits.items()} for a, x in hits.items()}
    measured["mixes"] = rows
    steps = json.loads((args.steps.parent / "Voices.json").read_text())
    measured["steps"] = {n: v["measured"] for n, v in steps.items()}
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "Measurements.json").write_text(json.dumps(measured, indent=1) + "\n")
    (compare / "Index.json").write_text(json.dumps(index, indent=1) + "\n")
    lines = []
    for name, segments in index.items():
        lines.append(name)
        lines += [f"  {s['start_s']:7.2f} s  {s['label']}" for s in segments if s["label"]]
    (compare / "Index.txt").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
