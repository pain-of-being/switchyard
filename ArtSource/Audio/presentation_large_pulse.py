#!/usr/bin/env python3
"""Generate the authored fallback voices of the Inner Sphere and Clan large pulse lasers.

Deterministic and standard library only, like generate.py beside it. Writes mono 48 kHz PCM16 WAVs:

    python3 presentation_large_pulse.py [--output DIRECTORY] [ISLargePulseFire ClanLargePulseFire]

ISLargePulseFire is 0.670 s, the Inner Sphere large pulse laser's burn: four heavy thumps on an even 0.16 s beat, each a low
drop with a glassy snap on top and a soft rebound behind it, over a charge hum that the thumps duck. ClanLargePulseFire is
1.090 s, the Clan large pulse laser's burn: six hits that spool up (the gaps close from 0.22 s to 0.13 s), darker and
heavier, each a flam (a grace note, then the hit), a metallic clang and a gritty growl, over a rising spool of filtered air. Both
open on their strongest hit, so the first pulse reads, and end on a ringing tail cut at the burn. Neither carries a tone that
could be taken for a confirmation beep: what pitch there is sits in thumps and growls with their harmonics and noise.

Both are levelled by the loudest 400 ms (K-weighted, BS.1770 momentary) to -19.0 dB, 1.5 dB over the medium pulse voices, and
peak at -5.9 dBFS (IS) and -7.6 dBFS (Clan). The -AuthoredAudio option selects these voices.
"""

import argparse
import math
import os
import struct
import wave

from generate import BandPass, HighPass, LowPass, Noise, RATE, TWO_PI, emitter_reflections, finish, metal_strike

OUT_DIR = os.path.dirname(os.path.abspath(__file__))

IS_BURN_SECONDS = 0.67  # LargePulseLaser (1010) burn in WeaponCatalog2017.inl.
CLAN_BURN_SECONDS = 1.09  # ClanLargePulseLaser (1216).
IS_ONSETS = tuple(0.030 + 0.16 * k for k in range(4))
IS_LEVELS = (1.00, 0.80, 0.84, 0.98)
IS_BARK_HZ = (392.0, 349.0, 311.0, 262.0)  # The glassy snap steps down with the beat.
CLAN_ONSETS = (0.050, 0.270, 0.460, 0.630, 0.780, 0.910)  # Gaps of .22, .19, .17, .15, .13 s.
CLAN_LEVELS = (1.00, 0.70, 0.76, 0.83, 0.90, 1.00)
CLAN_FLAM = 0.028  # The grace note ahead of each hit, in seconds.


def write_wav(directory, name, samples):
    path = os.path.join(directory, name)
    with wave.open(path, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(RATE)
        wav.writeframes(struct.pack("<%dh" % len(samples), *samples))
    peak = max(abs(s) for s in samples)
    print("%s: %.3f s, %d samples, peak %d (%.2f dBFS)"
          % (name, len(samples) / RATE, len(samples), peak, 20.0 * math.log10(peak / 32768.0)))


def add(out, part, start, gain=1.0):
    """Mix `part` into `out` from sample `start`, as far as it fits."""
    for j in range(min(len(part), len(out) - start)):
        out[start + j] += gain * part[j]


def duck_curve(length, onsets, depth, recovery):
    """What a bed is left at after each hit: it drops by `depth` on the hit and comes back over `recovery` seconds."""
    curve = [1.0] * length
    for onset in onsets:
        first = round(onset * RATE)
        for j in range(min(round(4.0 * recovery * RATE), length - first)):
            curve[first + j] *= 1.0 - depth * math.exp(-j / RATE / recovery)
    return curve


def is_strike(noise, bark_hz, seconds=0.30):
    """One Inner Sphere hit: a low drop, a glassy snap (noise, not a tone) with a short pitched bark in it, and the body of the air."""
    snap, glass, body_air = BandPass(3100.0, 1.2), BandPass(1750.0, 1.0), BandPass(420.0, 0.9)
    thump = bark = bark_mod = 0.0
    out = []
    for j in range(round(seconds * RATE)):
        age = j / RATE
        attack = 1.0 - math.exp(-age / 0.0035)
        thump += TWO_PI * (58.0 + 100.0 * math.exp(-age / 0.030)) / RATE
        low = (math.sin(thump) + 0.35 * math.sin(2.0 * thump) * math.exp(-age / 0.04)) * math.exp(-age / 0.075)
        bark += TWO_PI * bark_hz * (1.0 + 0.45 * math.exp(-age / 0.012)) / RATE
        bark_mod += TWO_PI * bark_hz * 1.51 / RATE
        voice = math.sin(bark + 1.9 * math.exp(-age / 0.03) * math.sin(bark_mod)) * math.exp(-age / 0.034)
        x = noise()
        crack = (1.0 * snap(x) + 0.8 * glass(x)) * math.exp(-age / 0.014)
        out.append(attack * (0.62 * low + 0.75 * voice + 1.90 * crack + 0.95 * body_air(x) * math.exp(-age / 0.06)))
    return out


def is_large_pulse():
    """Four thumps on an even beat, each answered by a soft rebound, over a charge hum the thumps duck; the last rings out."""
    noise = Noise(0x1A5B01)
    n = round(IS_BURN_SECONDS * RATE)
    out = [0.0] * n
    for onset, level, bark_hz in zip(IS_ONSETS, IS_LEVELS, IS_BARK_HZ):
        hit = is_strike(noise, bark_hz)
        add(out, hit, round(onset * RATE), level)
        # The rebound: the same drop lower and softer, 70 ms behind, as a transformer relaxes.
        add(out, [0.28 * math.sin(TWO_PI * (47.0 + 22.0 * math.exp(-j / RATE / 0.05)) * j / RATE) * math.exp(-j / RATE / 0.06)
                  for j in range(round(0.16 * RATE))], round((onset + 0.07) * RATE), level)
    duck = duck_curve(n, IS_ONSETS, 0.62, 0.05)
    hum_phase = 0.0
    release = LowPass(1800.0)
    air = Noise(0x1A5B02)
    for i in range(n):
        t = i / RATE
        hum_phase += TWO_PI * (78.0 + 16.0 * t / IS_BURN_SECONDS) / RATE
        bed = (math.sin(hum_phase) + 0.5 * math.sin(2.0 * hum_phase + 0.7)) * (1.0 - math.exp(-t / 0.03)) * 0.12
        out[i] += bed * duck[i]
        # The tail: the last hit leaves the emitter ringing and the discharge breathes out.
        late = t - IS_ONSETS[-1]
        if late > 0.0:
            out[i] += 0.55 * metal_strike(late, ((131.0, 0.45, 0.11), (287.0, 0.30, 0.08), (553.0, 0.16, 0.06))) * (1.0 - math.exp(-late / 0.004))
            out[i] += 0.55 * release(air()) * math.exp(-late / 0.07) * (1.0 - math.exp(-late / 0.01))
    casing = emitter_reflections(out, ((0.0034, 0.12), (0.0089, -0.07)))
    return finish(casing, fade_out=0.045, peak_dbfs=-5.9)


def clan_strike(noise, seconds=0.34):
    """One Clan hit: a deep drop, a gritty growl in the bass, a dark arc, and the clang of the casing."""
    arc, rasp = BandPass(1380.0, 1.1), BandPass(560.0, 1.3)
    drop = growl = 0.0
    out = []
    clang = ((221.0, 0.50, 0.16), (463.0, 0.30, 0.10), (1021.0, 0.07, 0.035))
    for j in range(round(seconds * RATE)):
        age = j / RATE
        attack = 1.0 - math.exp(-age / 0.0045)
        drop += TWO_PI * (44.0 + 70.0 * math.exp(-age / 0.050)) / RATE
        low = (math.sin(drop) + 0.4 * math.sin(2.0 * drop)) * math.exp(-age / 0.12)
        growl += TWO_PI * (86.0 - 18.0 * min(age / 0.2, 1.0)) / RATE
        gritty = math.tanh(3.4 * math.sin(growl) + 1.4 * math.sin(2.01 * growl)) * math.exp(-age / 0.085)
        x = noise()
        spark = (0.9 * arc(x) + 0.6 * rasp(x)) * math.exp(-age / 0.022)
        out.append(attack * (0.50 * low + 1.25 * gritty + 3.20 * spark + 1.70 * metal_strike(age, clang)))
    return out


def clan_large_pulse():
    """Six hits that spool up, each a flam and a hit, over a sub hum and a rising wash of air; the last rings out."""
    noise = Noise(0x2C1A07)
    n = round(CLAN_BURN_SECONDS * RATE)
    out = [0.0] * n
    for onset, level in zip(CLAN_ONSETS, CLAN_LEVELS):
        hit = clan_strike(noise)
        add(out, hit, round(onset * RATE), level)
        add(out, hit[:round(0.09 * RATE)], round((onset - CLAN_FLAM) * RATE), 0.30 * level)
    duck = duck_curve(n, CLAN_ONSETS, 0.55, 0.06)
    hum_phase = 0.0
    air = Noise(0x2C1A08)
    spool_a, spool_b = BandPass(300.0, 2.2), BandPass(1500.0, 2.2)
    release = LowPass(1500.0)
    for i in range(n):
        t = i / RATE
        u = t / CLAN_BURN_SECONDS
        hum_phase += TWO_PI * 52.0 / RATE
        bed = (math.sin(hum_phase) + 0.6 * math.sin(2.0 * hum_phase + 0.4) + 0.3 * math.sin(3.0 * hum_phase)) * (1.0 - math.exp(-t / 0.04)) * 0.16
        x = air()
        # The spool: filtered air that rises from a rumble to a hiss as the hits close up.
        wash = ((1.0 - u) * spool_a(x) + u * spool_b(x)) * (0.12 + 0.38 * u ** 1.3)
        out[i] += (bed + wash) * duck[i]
        late = t - CLAN_ONSETS[-1]
        if late > 0.0:
            out[i] += 0.50 * metal_strike(late, ((98.0, 0.50, 0.14), (221.0, 0.40, 0.11), (547.0, 0.20, 0.08))) * (1.0 - math.exp(-late / 0.004))
            out[i] += 0.60 * release(air()) * math.exp(-late / 0.08) * (1.0 - math.exp(-late / 0.01))
    casing = emitter_reflections(out, ((0.0041, 0.14), (0.0097, -0.08), (0.0189, 0.05)))
    return finish(casing, fade_out=0.06, peak_dbfs=-7.6)


VOICES = (("ISLargePulseFire.wav", is_large_pulse), ("ClanLargePulseFire.wav", clan_large_pulse))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Render the Switchyard large pulse laser fallback voices.")
    parser.add_argument("--output", default=OUT_DIR, help="directory for the WAVs (default: beside this script)")
    parser.add_argument("only", nargs="*", help="voice names to render (default: both)")
    args = parser.parse_args()
    for name, make in VOICES:
        if not args.only or name[:-4] in args.only:
            write_wav(args.output, name, make())
