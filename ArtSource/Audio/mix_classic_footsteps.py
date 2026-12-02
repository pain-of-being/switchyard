"""Make the sand and rock footsteps from the softened ground contacts of bring_over_classic_audio.py.

python mix_classic_footsteps.py [--source DIR] [--output DIR]
Requires NumPy. Reads Saved/ClassicAudio2017/Waves/Step{Ground,GroundOutside}1..4.wav, which hold October 2017 recordings, so
the results stay in Saved/PresentationAudio2017 and are never committed. Writes StepSand, StepSandOutside, StepRock and
StepRockOutside 1..4 (mono 48 kHz PCM16) and Voices.json there. The ground contacts, and FootfallLeft and FootfallRight, are
only read.

The ground contact is dirt. Each take keeps its own softened strike and weight, and gains a surface: sand is loose grain, a
fine hiss that sifts out from under the foot after the contact and dies away with it; rock is hard ground, a few damped stone
resonances the strike itself excites, a tighter tail and a scatter of loose pebbles after it. Neither adds anything audible to
the first 12 ms of the strike, so the soft attack stays; each is levelled to the ground take it came from over the strike and
its peak held within 1.5 dB of the take's. What each take measures against its ground take goes into Voices.json, and the
run fails if a surface is not clearly its own, if the attack is any sharper, or if a level is off.
"""
import argparse
import hashlib
import json
import math
import sys
import wave
from pathlib import Path

import numpy as np

from mix_classic_lasers import RATE, SOURCE, weighted_rms

PROJECT = SOURCE.parents[1]
INPUT = PROJECT / "Saved/ClassicAudio2017/Waves"
OUTPUT = PROJECT / "Saved/PresentationAudio2017"
SURFACES = ("Sand", "Rock")
PERSPECTIVES = ("", "Outside")
TAKES = (1, 2, 3, 4)

# Sand: grain hiss between SAND_BAND, entering SAND_RISE seconds after the strike begins and sifting out for SAND_SIFT more,
# at SAND_DB under the ground contact (K-weighted), its grains varying by SAND_SPREAD (log-normal sigma).
SAND_BAND, SAND_RISE, SAND_SIFT, SAND_DB, SAND_GRAIN, SAND_SPREAD = (1100., 5200.), .045, .085, -11., .0016, .5
# Rock: the strike holds its low rumble for ROCK_HOLD seconds and lets it go over ROCK_TAIL, and rings stone modes (Hz range, decay
# seconds, level) from soft strike pulses of STONE_PULSE seconds, peaking STONE_DB under the contact's peak; PEBBLES are loose stones
# the foot shifts, the loudest PEBBLE_DB under it.
ROCK_HOLD, ROCK_TAIL = .16, .30
STONE = (((150., 230.), .070, .65), ((260., 380.), .090, .55), ((400., 520.), .075, .35), ((600., 760.), .050, .08))
STONE_DB, STONE_PULSE = -5., .010
PEAK_DB = 1.5  # How far above the ground take's peak a new surface's may rise, in dB.
LEVEL_SPAN = .30  # Seconds from the start over which a new surface is levelled to the ground take.
PEBBLES = (18, 30)  # How many, per take.
PEBBLE_START, PEBBLE_END, PEBBLE_DB = .060, .62, -7.5


def decibels(x):
    return 20. * math.log10(max(x, 1e-12))


class Random:
    """SHA-256 in counter mode, so the same names give the same numbers on every machine and NumPy."""

    def __init__(self, name):
        self.name, self.count = name, 0

    def uniform(self, size):
        blocks = -(-size * 4 // 32)
        data = b"".join(hashlib.sha256(f"{self.name}:{self.count + i}".encode()).digest() for i in range(blocks))
        self.count += blocks
        return np.frombuffer(data, "<u4")[:size] / 4294967296.

    def normal(self, size):
        u = self.uniform(2 * size)
        return np.sqrt(-2. * np.log(u[:size] + 1e-12)) * np.cos(2. * math.pi * u[size:])


def read(path):
    with wave.open(str(path), "rb") as source:
        if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, RATE):
            raise ValueError(f"Unexpected format: {path}")
        return np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(float) / 32768.


def spectrum_shape(x, shape):
    """Zero-phase filter by a magnitude response, shape(frequencies in Hz)."""
    n = 1 << (len(x) + RATE // 10).bit_length()
    return np.fft.irfft(np.fft.rfft(x, n) * shape(np.fft.rfftfreq(n, 1. / RATE)), n)[:len(x)]


def band(x, low, high, slope=2):
    return spectrum_shape(x, lambda f: 1. / (1. + (low / np.maximum(f, 1e-9)) ** (2 * slope)) ** .5 / (1. + (f / high) ** (2 * slope)) ** .5)


def lowpass(x, cutoff, slope=2):
    return spectrum_shape(x, lambda f: 1. / (1. + (f / cutoff) ** (2 * slope)) ** .5)


def smoothed(x, seconds):
    k = max(1, round(seconds * RATE))
    return np.convolve(x, np.ones(k) / k, "same")


def strike_envelope(contact):
    """The ground contact's own loudness over time, 10 ms RMS."""
    return np.sqrt(smoothed(contact ** 2, .010))


def sand(contact, rng):
    n = len(contact)
    t = np.arange(n) / RATE
    envelope = strike_envelope(lowpass(contact, 900.))
    # Grain hiss: noise in the band, cut into grains that each have their own level, so it is a texture and not a hiss.
    noise = band(rng.normal(n), *SAND_BAND)
    grains = np.exp(SAND_SPREAD * rng.normal(n // 80 + 2))
    grains = np.interp(np.arange(n), np.arange(len(grains)) * (SAND_GRAIN * RATE), grains)
    grains = smoothed(grains, SAND_GRAIN)
    # Sifting: the strike's envelope spread forward in time, entering gradually.
    kernel = np.exp(-np.arange(round(.5 * RATE)) / (SAND_SIFT * RATE))
    sift = np.convolve(envelope, kernel / kernel.sum())[:n]
    sift *= 1. - np.exp(-t / SAND_RISE)
    layer = noise * grains * sift
    layer *= 10. ** (SAND_DB / 20.) * weighted_rms(contact) / weighted_rms(layer)
    return contact + layer, {"band_hz": SAND_BAND, "rise_s": SAND_RISE, "sift_s": SAND_SIFT, "level_db": SAND_DB}


def strike_pulses(contact):
    """Where the foot loads: the peaks of the strike's envelope in its first quarter second, up to three."""
    envelope = strike_envelope(band(contact, 80., 6000.))
    window = round(.25 * RATE)
    places, levels = [], []
    for i in np.argsort(-envelope[:window]):
        if all(abs(i - j) > .035 * RATE for j in places) and envelope[i] > .25 * envelope[:window].max() and len(places) < 3:
            places.append(int(i))
            levels.append(envelope[i])
    return places, levels


def rock(contact, rng):
    n = len(contact)
    t = np.arange(n) / RATE
    # Hard ground holds no long rumble: the strike's tail is drawn in after ROCK_HOLD.
    body = contact * np.where(t < ROCK_HOLD, 1., np.exp(-(t - ROCK_HOLD) / ROCK_TAIL))
    pulse = np.zeros(n)
    places, levels = strike_pulses(contact)
    width = round(STONE_PULSE * RATE)
    for place, level in zip(places, levels):
        start = max(0, place - width // 2)
        end = min(n, start + width)
        pulse[start:end] += level * np.hanning(width)[:end - start]
    ring, modes = np.zeros(n), []
    k = np.arange(round(.4 * RATE)) / RATE
    for (low, high), decay, level in STONE:
        hz = low * (high / low) ** rng.uniform(1)[0]
        modes.append(round(hz, 1))
        ring += level * np.convolve(pulse, np.exp(-k / decay) * np.sin(2. * math.pi * hz * k))[:n]
    ring *= 10. ** (STONE_DB / 20.) * np.abs(contact).max() / np.abs(ring).max()
    # Pebbles shifted by the foot: sparse, each its own small knock, thickest while the strike is loudest.
    envelope = strike_envelope(contact)
    starts = round(PEBBLE_START * RATE)
    stop = min(n, round(PEBBLE_END * RATE))
    weight = envelope[starts:stop] + 1e-9
    count = PEBBLES[0] + int(rng.uniform(1)[0] * (PEBBLES[1] - PEBBLES[0] + 1))
    draw = np.searchsorted(np.cumsum(weight) / weight.sum(), rng.uniform(count))
    pebbles = np.zeros(n)
    ticks = []
    for position, centre, size, sign in zip(draw, 700. * (3500. / 700.) ** rng.uniform(count), rng.uniform(count), rng.uniform(count)):
        start = starts + int(position)
        length = round((.004 + .006 * size) * RATE)
        grain = np.sin(2. * math.pi * centre * np.arange(length) / RATE + 6.28 * size) * np.hanning(2 * length)[length:]
        rise = np.minimum(1., np.arange(length) / max(1, round(.0012 * RATE)))
        amplitude = 10. ** (-12. * size / 20.)
        end = min(n, start + length)
        pebbles[start:end] += (1. if sign > .5 else -1.) * amplitude * (grain * rise)[:end - start]
        ticks.append(round(start / RATE, 3))
    pebbles *= 10. ** (PEBBLE_DB / 20.) * np.abs(contact).max() / np.abs(pebbles).max()
    return body + ring + pebbles, {"strike_pulses_s": [round(p / RATE, 4) for p in places], "stone_modes_hz": modes, "stone_level_db": STONE_DB,
                                   "pebbles": count, "pebble_times_s": ticks, "pebble_level_db": PEBBLE_DB,
                                   "tail": {"hold_s": ROCK_HOLD, "decay_s": ROCK_TAIL}}


def fade(x, head, tail):
    """A soft start and a clean end; the ground contacts' own ends are not quite silent."""
    x = x.copy()
    h, t = round(head * RATE), round(tail * RATE)
    x[:h] *= .5 - .5 * np.cos(np.linspace(0., math.pi, h))
    x[len(x) - t:] *= .5 + .5 * np.cos(np.linspace(0., math.pi, t))
    return x


def limited(x, ceiling, knee=.8):
    """Bend only the peaks that rise above `ceiling`, so that a surface's added texture cannot add to the strike's peak."""
    start = knee * ceiling
    over = np.abs(x) > start
    y = x.copy()
    y[over] = np.sign(x[over]) * (start + (ceiling - start) * np.tanh((np.abs(x[over]) - start) / (ceiling - start)))
    return y


def build(material, contact, name):
    rng = Random(f"{name}")
    mixed, recipe = (sand if material == "Sand" else rock)(contact, rng)
    # Level over the strike, where the foot is loudest, so the new surface changes the texture and not the weight.
    strike = round(LEVEL_SPAN * RATE)
    mixed = mixed * (weighted_rms(contact[:strike]) / weighted_rms(mixed[:strike]))
    return fade(limited(mixed, np.abs(contact).max() * 10. ** (PEAK_DB / 20.)), .002, .012), recipe


# --- What was made, measured against the ground take it came from ---------------------------------------------------

EDGES = [40. * 2. ** (k / 3.) for k in range(25)]  # Third-octave bands, 40 Hz to 10 kHz.


def third_octave(x):
    n = 1 << (len(x) - 1).bit_length()
    power = np.abs(np.fft.rfft(x * np.hanning(len(x)), n)) ** 2
    f = np.fft.rfftfreq(n, 1. / RATE)
    level = np.array([power[(f >= a) & (f < b)].sum() for a, b in zip(EDGES[:-1], EDGES[1:])])
    return 10. * np.log10(level / level.sum() + 1e-12)


def distance(a, b):
    """RMS difference of the third-octave spectra, each at the same total level, in dB."""
    return float(np.sqrt(np.mean((third_octave(a) - third_octave(b)) ** 2)))


def high_passed(x, cutoff):
    return spectrum_shape(x, lambda f: 1. / (1. + (cutoff / np.maximum(f, 1e-9)) ** 4))


def attack(x, reference):
    """The first 40 ms, the strike that was a snare in the first Timber Wolf footfalls: the loudest part above 500 Hz (dB under
    the take's own peak) and the share of that window's energy above 1.5 kHz, and what the surface adds in the first 12 ms."""
    n = round(.040 * RATE)

    def loud(v):
        return decibels(np.abs(high_passed(v, 500.)[:n]).max()) - decibels(np.abs(v).max())

    def share(v):
        p = np.abs(np.fft.rfft(v[:n] * np.hanning(n), 4096)) ** 2
        f = np.fft.rfftfreq(4096, 1. / RATE)
        return 10. * math.log10(p[f > 1500.].sum() / p.sum())

    m = round(.012 * RATE)
    return {"hp500_peak_vs_ground_db": round(loud(x) - loud(reference), 2), "share_above_1500hz_vs_ground_db": round(share(x) - share(reference), 2),
            "first_12ms_added_energy_db_re_ground": round(decibels(np.sqrt(np.mean((x[:m] - reference[:m]) ** 2))) - decibels(np.sqrt(np.mean(reference[:m] ** 2))), 1)}


def measure(made):
    """Each voice's distances to its ground take and to the other surface, its level against the ground take, its attack."""
    report = {}
    for name, (x, ground, surface, take) in made.items():
        other = made[name.replace(surface, "Rock" if surface == "Sand" else "Sand")][0]
        strike = round(LEVEL_SPAN * RATE)
        report[name] = {"spectral_distance_db": {"to_ground": round(distance(x, ground), 1), "to_other_surface": round(distance(x, other), 1)},
                        "level_vs_ground_db": {"strike_k": round(decibels(weighted_rms(x[:strike])) - decibels(weighted_rms(ground[:strike])), 2),
                                               "file_k": round(decibels(weighted_rms(x)) - decibels(weighted_rms(ground)), 2),
                                               "peak": round(decibels(np.abs(x).max()) - decibels(np.abs(ground).max()), 2)},
                        "attack": attack(x, ground)}
    return report


def check(report, condition, text):
    report.append((bool(condition), text))


def verify(made, measured):
    report = []
    for name, (x, ground, surface, take) in made.items():
        m = measured[name]
        check(report, np.all(np.isfinite(x)) and np.abs(x).max() < .5 and abs(x[0]) < 1e-4 and abs(x[-1]) < 1e-4,
              f"{name}: finite, peak {decibels(np.abs(x).max()):.1f} dBFS, silent at both ends")
        check(report, m["spectral_distance_db"]["to_ground"] >= (8. if surface == "Sand" else 6.),
              f"{name}: {m['spectral_distance_db']['to_ground']} dB from {take}'s ground contact in third-octave spectrum")
        check(report, m["spectral_distance_db"]["to_other_surface"] >= 7., f"{name}: {m['spectral_distance_db']['to_other_surface']} dB from the other surface")
        check(report, abs(m["level_vs_ground_db"]["strike_k"]) < .3 and abs(m["level_vs_ground_db"]["file_k"]) < 1.6 and m["level_vs_ground_db"]["peak"] < 2.,
              f"{name}: level against its ground take {m['level_vs_ground_db']}")
        a = m["attack"]
        check(report, a["hp500_peak_vs_ground_db"] <= 1.5 and a["share_above_1500hz_vs_ground_db"] <= 2. and a["first_12ms_added_energy_db_re_ground"] <= -15.,
              f"{name}: soft attack kept, {a}")
    for surface in SURFACES:
        for perspective in PERSPECTIVES:
            takes = [made[f"Step{surface}{perspective}{k}"][0] for k in TAKES]
            gaps = [distance(a, b) for i, a in enumerate(takes) for b in takes[i + 1:]]
            check(report, min(len(set(np.round(t[:2000], 6).tolist())) for t in takes) > 100 and all(not np.array_equal(takes[0][:2000], t[:2000]) for t in takes[1:]),
                  f"Step{surface}{perspective}1..4: four different takes (third-octave gaps {min(gaps):.1f}-{max(gaps):.1f} dB)")
    return report


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write(path, x):
    with wave.open(str(path.with_suffix(".tmp")), "wb") as output:
        output.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        output.writeframes(np.rint(np.clip(x, -1., 1.) * 32767.).astype("<i2").tobytes())
    path.with_suffix(".tmp").replace(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", type=Path, default=INPUT, help="Directory of the ground contacts (Waves)")
    parser.add_argument("--output", type=Path, default=OUTPUT, help="Directory for Waves/, Voices.json and Manifest.json")
    parser.add_argument("--footfalls", type=Path, default=SOURCE, help="Directory of FootfallLeft.wav and FootfallRight.wav")
    args = parser.parse_args()
    untouched = {p.name: digest(p) for p in sorted(args.source.glob("Step[GW]*.wav"))}
    untouched.update({p.name: digest(p) for p in sorted(args.footfalls.glob("Footfall*.wav"))})
    grounds = {f"StepGround{p}{k}": read(args.source / f"StepGround{p}{k}.wav") for p in PERSPECTIVES for k in TAKES}
    made = {}
    recipes = {}
    for surface in SURFACES:
        for perspective in PERSPECTIVES:
            for take in TAKES:
                source = f"StepGround{perspective}{take}"
                name = f"Step{surface}{perspective}{take}"
                made[name], recipes[name] = build(surface, grounds[source], name)
                made[name] = (made[name], grounds[source], surface, source)
    measured = measure(made)
    (args.output / "Waves").mkdir(parents=True, exist_ok=True)
    voices = {}
    for name, (x, ground, surface, source) in made.items():
        dest = args.output / "Waves" / (name + ".wav")
        write(dest, x)
        back = read(dest)
        voices[name] = {"loop": False, "file": name + ".wav", "surface": surface.lower(), "derived_from": source + ".wav",
                        "source_sha256": untouched[source + ".wav"], "seconds": round(len(back) / RATE, 4),
                        "peak_dbfs": round(decibels(np.abs(back).max()), 2), "k_weighted_rms_db": round(decibels(weighted_rms(back)), 2),
                        "sha256": digest(dest), "recipe": recipes[name], "measured": measured[name]}
        print(f"{name}: {voices[name]['seconds']:.3f} s, peak {voices[name]['peak_dbfs']:.1f} dBFS, K-RMS {voices[name]['k_weighted_rms_db']:.1f} dB, "
              f"{measured[name]['spectral_distance_db']['to_ground']:.1f} dB from ground")
    (args.output / "Voices.json").write_text(json.dumps(voices, indent=2) + "\n")
    report = verify({n: (np.asarray(read(args.output / "Waves" / (n + ".wav"))), g, s, t) for n, (x, g, s, t) in made.items()}, measured)
    after = {p.name: digest(p) for p in sorted(args.source.glob("Step[GW]*.wav"))}
    after.update({p.name: digest(p) for p in sorted(args.footfalls.glob("Footfall*.wav"))})
    check(report, after == untouched, f"the {len(untouched)} ground, water and footfall waves read are byte-identical after the run")
    (args.output / "Manifest.json").write_text(json.dumps({"script": Path(__file__).name, "numpy": np.__version__, "python": sys.version.split()[0],
                                                           "read_only_inputs_sha256": untouched, "voices": sorted(voices),
                                                           "checks_passed": all(ok for ok, _ in report)}, indent=2) + "\n")
    for ok, text in report:
        print(("  ok    " if ok else "  FAIL  ") + text)
    failed = [text for ok, text in report if not ok]
    print("ALL CHECKS PASSED" if not failed else f"{len(failed)} CHECKS FAILED")
    raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
