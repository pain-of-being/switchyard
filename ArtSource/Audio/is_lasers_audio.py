#!/usr/bin/env python3
"""Synthesize the stock Inner Sphere continuous lasers: small, medium and large, each with a right-hand twin.

Deterministic and standard library only, like generate.py, whose Clan ER beams these sit beside. Writes mono 48 kHz PCM16:

    python3 ArtSource/Audio/is_lasers_audio.py [--output-dir ArtSource/Audio]

Each wave lasts the live burn (0.75, 0.90 and 1.00 s in Switchyard) and then a short release, so a burn starts and stops
on the weapon's own switch: a designed onset with no click, and a power-down at the gate rather than a cut. The three are
built differently from each other and from the Clan beams (a transformer and drawing arcs; a bowed glassy edge):

    ISSmallBurn   a thin, bright needle: a buzzing high carrier over a fine sizzle, a tick on, a falling zip off
    ISMediumBurn  a searing buzz: an odd-harmonic 175 Hz drone ring-modulated into a cutting arc, a capacitor snap on
    ISLargeBurn   a heavy thrum: a rough 73 Hz pulse train, an arc tone, crackle and a rushing core, a contactor clunk on and a
                  power-down droop off

The right-hand twin of a paired mount is slightly detuned, takes other noise and mirrors the casing reflections, so two
burns together beat rather than double. Each is levelled by its loudest 400 ms (K-weighted, BS.1770 momentary) against the
Clan beam it sits beside (loudness.py): the medium and large 0.5 dB under ERMediumBurn and LaserBurn, the small 3 dB under
ERMediumBurn.
"""

import argparse
import math
from pathlib import Path

from generate import BandPass, HighPass, LowPass, Noise, RATE, TWO_PI, emitter_reflections, metal_strike
from loudness import level, reference
from presentation_weapons import Crackle, write_wav

DIRECTORY = Path(__file__).resolve().parent
BURNS = dict(Small=0.75, Medium=0.90, Large=1.00)     # live burn seconds: SmallLaser 1003, MediumLaser 1001, LargeLaser 1008
TARGETS = dict(Small=('ERMediumBurn', -3.0), Medium=('ERMediumBurn', -0.5), Large=('LaserBurn', -0.5))


def gates(t, gate, rise, fall):
    """On envelope: a smooth rise from the switch, held through the burn, a smooth fall from the gate."""
    on = 1.0 - math.exp(-t / rise)
    return on * (math.exp(-(t - gate) / fall) if t > gate else 1.0)


def small_burn(right_arm=False, tail=0.12):
    gate = BURNS['Small']
    tuning = 1.011 if right_arm else 1.0
    noise = Noise(0x51A11 if right_arm else 0x5A11E)
    sizzle, fizz, tick_air = BandPass(5600.0 * tuning, 1.3), BandPass(8200.0 * tuning, 1.6), BandPass(3900.0, 1.2)
    needle = under = flutter = 0.0
    out = []
    for i in range(round((gate + tail) * RATE)):
        t = i / RATE
        after = max(0.0, t - gate)
        white = noise()
        # The carrier chirps up into place, buzzes at 37 Hz, and zips down as it is switched off.
        climb = math.exp(-t / 0.020)
        drop = 1.0 - math.exp(-after / 0.030)
        flutter += TWO_PI * (37.0 + 3.0 * math.sin(TWO_PI * 1.7 * t)) / RATE
        needle += TWO_PI * tuning * (2620.0 - 1350.0 * climb - 720.0 * drop + 48.0 * math.sin(flutter)) / RATE
        under += TWO_PI * tuning * (331.0 - 90.0 * drop) / RATE
        buzz = 0.62 + 0.38 * math.sin(flutter) ** 2
        tone = math.sin(needle + 0.55 * math.sin(2.0 * under)) * buzz + 0.22 * math.sin(under) + 0.10 * math.sin(2.0 * needle)
        burn = (0.34 * tone + 0.42 * sizzle(white) * (0.7 + 0.3 * buzz) + 0.20 * fizz(white)) * gates(t, gate, 0.004, 0.026)
        tick = 0.0
        if t < 0.05:
            tick = 0.9 * tick_air(white) * (1.0 - math.exp(-t / 0.0006)) * math.exp(-t / 0.006)
        out.append(burn + tick)
    return emitter_reflections(out, ((0.0019 / tuning, -0.10), (0.0047 * tuning, 0.07)))


def medium_burn(right_arm=False, tail=0.15):
    gate = BURNS['Medium']
    tuning = 0.988 if right_arm else 1.0
    noise = Noise(0x3ED1F if right_arm else 0x3E0D1)
    arc_air, shimmer_air, zap_air = BandPass(1620.0 * tuning, 1.1), BandPass(3200.0 * tuning, 1.4), HighPass(1800.0)
    snap_modes = ((412.0 * tuning, 0.50, 0.020), (1253.0, 0.36, 0.012), (3108.0 * tuning, 0.18, 0.006))
    relay_modes = ((233.0, 0.30, 0.018), (940.0 * tuning, 0.18, 0.010))
    drone = carrier = zap = flutter = 0.0
    out = []
    for i in range(round((gate + tail) * RATE)):
        t = i / RATE
        after = max(0.0, t - gate)
        white = noise()
        sag = 1.0 - 0.06 * (1.0 - math.exp(-after / 0.05))
        drone += TWO_PI * tuning * 174.61 * sag / RATE
        carrier += TWO_PI * tuning * (1105.0 + 40.0 * math.sin(TWO_PI * 3.1 * t)) * sag / RATE
        flutter += TWO_PI * 23.0 / RATE
        # Odd harmonics over a light fundamental give the drone a searing buzz; ring modulation folds it into the arc band.
        square = 0.45 * math.sin(drone) + sum(math.sin(k * drone) / k for k in (3, 5, 7, 9))
        ring = math.sin(carrier) * math.tanh(1.6 * square)
        flicker = 0.55 + 0.45 * math.sin(flutter) ** 2
        burn = (0.30 * math.tanh(1.3 * square) + 0.30 * ring + 0.55 * arc_air(white) * flicker
                + 0.28 * shimmer_air(white) * (1.0 - flicker * 0.5)) * gates(t, gate, 0.003, 0.040)
        onset = 0.0
        if t < 0.08:
            zap += TWO_PI * (4100.0 - 2950.0 * (1.0 - math.exp(-t / 0.012))) / RATE
            onset = 0.55 * (metal_strike(t, snap_modes) + 0.45 * math.sin(zap) * math.exp(-t / 0.018)
                            + 0.6 * zap_air(white) * math.exp(-t / 0.005)) * (1.0 - math.exp(-t / 0.0008))
        release = 0.0
        if t >= gate:
            release = 0.6 * metal_strike(after - 0.006, relay_modes) if after >= 0.006 else 0.0
        out.append(burn + onset + release)
    return emitter_reflections(out, ((0.0031 * tuning, 0.11), (0.0072 / tuning, -0.08)))


def large_burn(right_arm=False, tail=0.22):
    gate = BURNS['Large']
    tuning = 1.009 if right_arm else 1.0
    noise, crackle_noise = Noise(0x1A4C3 if right_arm else 0x1A3C4), Noise(0xC4AC1 if right_arm else 0xC4AC2)
    core_air, rush = BandPass(820.0 * tuning, 0.75), LowPass(3000.0)
    crackle, crackle_air = Crackle(crackle_noise, 62.0, 0.0022), BandPass(2400.0 * tuning, 1.2)
    clunk_modes = ((139.0 * tuning, 0.70, 0.055), (388.0, 0.42, 0.032), (981.0 * tuning, 0.22, 0.016), (2240.0, 0.10, 0.008))
    release_modes = ((112.0 * tuning, 0.48, 0.060), (301.0, 0.26, 0.040), (702.0 * tuning, 0.12, 0.022))
    thrum = arc = growl = 0.0
    out = []
    for i in range(round((gate + tail) * RATE)):
        t = i / RATE
        after = max(0.0, t - gate)
        white = noise()
        spin = 1.0 - math.exp(-t / 0.045)
        droop = 1.0 - 0.08 * (1.0 - math.exp(-after / 0.06))
        thrum += TWO_PI * tuning * (61.0 + 12.0 * spin) * droop / RATE
        growl += TWO_PI * tuning * 36.5 * droop / RATE
        arc += TWO_PI * tuning * (521.0 + 18.0 * math.sin(TWO_PI * 1.4 * t)) * droop / RATE
        # A rough pulse train with a sub-octave growl, an FM arc tone riding it, crackle and a rushing core.
        pulse = math.tanh(2.4 * (math.sin(thrum) + 0.55 * math.sin(2.0 * thrum + 0.6) + 0.30 * math.sin(3.0 * thrum + 1.1)))
        pulse *= 0.80 + 0.20 * math.sin(growl)
        arc_tone = math.sin(arc + 1.35 * math.sin(thrum) + 0.4 * math.sin(growl))
        crack = crackle_air(crackle(1.0 + 0.6 * spin)) * 3.2
        burn = (0.36 * pulse + 0.24 * arc_tone + 0.62 * core_air(white) + 0.28 * rush(white) + 0.32 * crack)
        burn *= gates(t, gate, 0.010, 0.060) * (0.86 + 0.14 * spin)
        clunk = metal_strike(t, clunk_modes) * (1.0 - math.exp(-t / 0.0008)) if t < 0.30 else 0.0
        release = 0.0
        if t >= gate:
            release = metal_strike(after, release_modes) * (1.0 - math.exp(-after / 0.0015)) * 0.8
        out.append(burn + clunk + release)
    return emitter_reflections(out, ((0.0042 * tuning, 0.15), (0.0101 / tuning, -0.10)))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output-dir', type=Path, default=DIRECTORY)
    args = parser.parse_args()
    builders = dict(Small=small_burn, Medium=medium_burn, Large=large_burn)
    for size, build in builders.items():
        name, offset = TARGETS[size]
        target = reference(name) + offset
        for right in (False, True):
            wave_name = f'IS{size}Burn' + ('Right' if right else '')
            write_wav(str(args.output_dir), wave_name + '.wav', level(build(right), target, fade_out=0.03))


if __name__ == '__main__':
    main()
