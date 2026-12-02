#!/usr/bin/env python3
"""Generate the Gauss rifle's original synthetic cockpit sounds.

Deterministic and standard library only, like generate.py beside it. Writes mono 48 kHz PCM16 WAVs:

    python3 ArtSource/Audio/gauss_audio.py

GaussCharge.wav lasts the rifle's 0.75 s charge and arrives on the pitch that GaussHold.wav, a seamless loop,
carries for as long as the charge is held. GaussFizzle.wav is a charge lost unfired. The shot, GaussFire.wav, is
presentation_weapons.py's now; gauss_fire() here is the rifle's earlier, lighter one and is no longer written.
"""

import math

from drive_audio import finish_loop, looped_noise
from generate import BandPass, HighPass, LowPass, Noise, RATE, TWO_PI, finish, write_wav

CHARGE_SECONDS = 0.75
# The capacitors' whine at full charge. Every pitch in the hold is a whole number of hertz, so a one-second
# loop closes on all of them.
HOLD_HZ = 1320.0
BEAT_HZ = 1329.0
# The whine as (harmonic, level): thin and glassy, with a growl two octaves beneath it.
WHINE = ((1, 1.00), (2, 0.50), (3, 0.28))
GROWL_LEVEL = 0.30
HUM_HZ = 72.0
# The rail after the shot (Hz, level, decay seconds). The modes are inharmonic, as a long clamped bar's are.
RAIL_MODES = ((523.0, 0.50, 0.28), (1318.0, 0.32, 0.16), (2147.0, 0.22, 0.09), (3410.0, 0.12, 0.05))


def whine(phase, beat_phase):
    """The capacitor bank at one instant: its harmonics, a second bank beating against it, and the growl."""
    tone = sum(level * math.sin(harmonic * phase) for harmonic, level in WHINE)
    return tone + 0.30 * math.sin(beat_phase) + GROWL_LEVEL * math.sin(0.25 * phase)


def gauss_charge(seconds=CHARGE_SECONDS):
    """A relay closes and the capacitors climb from a hum to a whine, quickly at first and levelling off as they
    fill. The transformer feeding them hums harder all the way."""
    noise = Noise(0x6A055)
    click = BandPass(2200.0, 3.0)
    hiss = BandPass(3100.0, 1.2)
    phase = beat_phase = hum_phase = 0.0
    out = []
    for i in range(int(round(seconds * RATE))):
        t = i / RATE
        u = t / seconds
        filled = 1.0 - (1.0 - u) ** 2
        hz = 140.0 * (HOLD_HZ / 140.0) ** filled
        phase += TWO_PI * hz / RATE
        beat_phase += TWO_PI * hz * (BEAT_HZ / HOLD_HZ) / RATE
        hum_phase += TWO_PI * (55.0 + (HUM_HZ - 55.0) * u) / RATE
        x = noise()
        relay = 2.2 * click(x) * math.exp(-t / 0.006) + 0.9 * math.sin(TWO_PI * 180.0 * t) * math.exp(-t / 0.018)
        swell = 0.12 + 0.88 * u ** 1.6
        hum = (math.sin(hum_phase) + 0.45 * math.sin(2.0 * hum_phase)) * (0.25 + 0.75 * u)
        out.append(relay + swell * (whine(phase, beat_phase) + 0.55 * hum + 0.22 * hiss(x) * u))
    return finish(out, fade_out=0.004, peak_dbfs=-13.0)


def gauss_hold(seconds=1.0):
    """The bank at full charge: the same whine held steady and shimmering a little as the coils fight to keep it."""
    count = int(round(seconds * RATE))
    air = looped_noise(0x6A056, count, HighPass(2400.0), LowPass(4200.0), LowPass(4200.0))
    out = []
    for i in range(count):
        t = i / RATE
        shimmer = 1.0 + 0.08 * math.sin(TWO_PI * 7.0 * t) + 0.04 * math.sin(TWO_PI * 11.0 * t + 1.3)
        hum = math.sin(TWO_PI * HUM_HZ * t) + 0.45 * math.sin(TWO_PI * 2.0 * HUM_HZ * t)
        out.append(shimmer * whine(TWO_PI * HOLD_HZ * t, TWO_PI * BEAT_HZ * t) + 0.55 * hum + 0.9 * air[i])
    return finish_loop(out, peak_dbfs=-13.0)


def gauss_fire(seconds=0.95):
    """The shot: the bank dumps with a falling zip, the slug cracks away, the mount takes the kick as a thump,
    and the rail rings on over the air the slug displaced."""
    noise = Noise(0x6A057)
    crack = HighPass(1800.0)
    slap = HighPass(1200.0)
    body = LowPass(2400.0)
    rush = HighPass(300.0)
    zip_phase = thump_phase = 0.0
    out = []
    for i in range(int(round(seconds * RATE))):
        t = i / RATE
        x = noise()
        # The crack, and its return off the canopy a hundredth of a second later.
        late = max(0.0, t - 0.011)
        report = crack(x) * math.exp(-t / 0.006) + (0.35 * slap(x) * math.exp(-late / 0.010) if t >= 0.011 else 0.0)

        zip_phase += TWO_PI * (180.0 + (HOLD_HZ - 180.0) * math.exp(-t / 0.035)) / RATE
        dump = (math.sin(zip_phase) + 0.4 * math.sin(2.0 * zip_phase)) * math.exp(-t / 0.070)

        thump_phase += TWO_PI * (42.0 + 90.0 * math.exp(-t / 0.030)) / RATE
        kick = math.sin(thump_phase) * math.exp(-t / 0.130) + 0.35 * math.sin(TWO_PI * 31.0 * t) * math.exp(-t / 0.200)

        attack = 1.0 - math.exp(-t / 0.002)
        ring = attack * sum(level * math.sin(TWO_PI * hz * t) * math.exp(-t / decay) for hz, level, decay in RAIL_MODES)

        # Air closes behind the slug: it swells for a fiftieth of a second, then trails away.
        swell = (t / 0.020) * math.exp(1.0 - t / 0.020) if t < 0.020 else math.exp(-(t - 0.020) / 0.220)
        wake = rush(body(x)) * swell

        out.append(1.6 * report + 0.55 * dump + 1.25 * kick + 0.42 * ring + 0.75 * wake)
    return finish(out, fade_out=0.12, peak_dbfs=-5.0)


def gauss_fizzle(seconds=0.55):
    """A charge held too long: the whine sags away as the bank bleeds off, spitting as it goes."""
    noise = Noise(0x6A058)
    spit = HighPass(2600.0)
    phase = beat_phase = 0.0
    pop = 0.0
    out = []
    for i in range(int(round(seconds * RATE))):
        t = i / RATE
        u = t / seconds
        hz = 110.0 * (HOLD_HZ / 110.0) ** ((1.0 - u) ** 1.3)
        phase += TWO_PI * hz / RATE
        beat_phase += TWO_PI * hz * (BEAT_HZ / HOLD_HZ) / RATE
        x = noise()
        # A fresh spit about thirty times a second, thinning as the charge goes.
        if i % 1600 == 0 and abs(x) > 0.25 * u:
            pop = 1.0
        pop *= math.exp(-1.0 / (0.004 * RATE))
        out.append((1.0 - u) ** 1.2 * whine(phase, beat_phase) + 0.9 * spit(x) * pop * (1.0 - u))
    return finish(out, fade_out=0.08, peak_dbfs=-14.0)


if __name__ == "__main__":
    write_wav("GaussCharge.wav", gauss_charge())
    write_wav("GaussHold.wav", gauss_hold())
    write_wav("GaussFizzle.wav", gauss_fizzle())
