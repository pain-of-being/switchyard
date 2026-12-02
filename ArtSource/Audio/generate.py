#!/usr/bin/env python3
"""Generate the weapons' original synthetic sounds.

Deterministic and standard library only. Writes mono 48 kHz PCM16 WAVs next to
this script and prints each file's duration and peak:

    python3 ArtSource/Audio/generate.py [--lasers-only]
"""

import argparse
import math
import os
import struct
import wave

RATE = 48000
TWO_PI = 2.0 * math.pi
OUT_DIR = os.path.dirname(os.path.abspath(__file__))


class Noise:
    """Xorshift32 white noise in [-1, 1), independent of the random module."""

    def __init__(self, seed):
        self.state = seed

    def __call__(self):
        x = self.state
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        self.state = x
        return x / 2147483648.0 - 1.0


class HighPass:
    """One-pole high-pass filter."""

    def __init__(self, cutoff):
        rc = 1.0 / (TWO_PI * cutoff)
        self.alpha = rc / (rc + 1.0 / RATE)
        self.prev_x = 0.0
        self.y = 0.0

    def __call__(self, x):
        self.y = self.alpha * (self.y + x - self.prev_x)
        self.prev_x = x
        return self.y


class LowPass:
    """One-pole low-pass filter."""

    def __init__(self, cutoff):
        self.alpha = 1.0 - math.exp(-TWO_PI * cutoff / RATE)
        self.y = 0.0

    def __call__(self, x):
        self.y += self.alpha * (x - self.y)
        return self.y


def finish(samples, fade_out, peak_dbfs):
    """DC-block, gently saturate, fade in 1 ms and out to silence, normalise the peak, quantise."""
    dc = HighPass(20.0)
    blocked = [dc(s) for s in samples]
    drive = 1.3 / max(abs(s) for s in blocked)
    shaped = [math.tanh(drive * s) for s in blocked]
    n = len(shaped)
    fade_in_n = int(0.001 * RATE)
    fade_out_n = int(fade_out * RATE)
    for i in range(fade_in_n):
        shaped[i] *= 0.5 - 0.5 * math.cos(math.pi * i / fade_in_n)
    for i in range(fade_out_n):
        shaped[n - 1 - i] *= 0.5 - 0.5 * math.cos(math.pi * i / fade_out_n)
    gain = 10.0 ** (peak_dbfs / 20.0) / max(abs(s) for s in shaped)
    return [int(round(32767.0 * s * gain)) for s in shaped]


class BandPass:
    """Resonant band-pass with unity gain at the center frequency."""

    def __init__(self, frequency, quality):
        angle = TWO_PI * frequency / RATE
        alpha = math.sin(angle) / (2.0 * quality)
        self.input_gain = alpha / (1.0 + alpha)
        self.feedback = 2.0 * math.cos(angle) / (1.0 + alpha)
        self.damping = (1.0 - alpha) / (1.0 + alpha)
        self.x1 = self.x2 = self.y1 = self.y2 = 0.0

    def __call__(self, x):
        y = self.input_gain * (x - self.x2) + self.feedback * self.y1 - self.damping * self.y2
        self.x2, self.x1 = self.x1, x
        self.y2, self.y1 = self.y1, y
        return y


def metal_strike(t, modes):
    return sum(level * math.sin(TWO_PI * hz * t) * math.exp(-t / decay)
               for hz, level, decay in modes)


def emitter_reflections(samples, taps):
    """Short reflections inside the emitter casing. World placement belongs to the game mixer."""
    out = samples.copy()
    for seconds, gain in taps:
        delay = round(seconds * RATE)
        for i in range(delay, len(samples)):
            out[i] += gain * samples[i - delay]
    return out


def large_beam(right_arm=False):
    """A contactor throws, the current loads a heavy transformer, and two arcs draw together."""
    gate, tail = 1.25, 0.26
    tuning = 1.008 if right_arm else 1.0
    noise = Noise(0xA7D491 if right_arm else 0x8134E7)
    core_air = BandPass(645.0 * tuning, 0.85)
    arc_air = BandPass(1940.0 * tuning, 1.2)
    vent_air = BandPass(3450.0 * tuning, 0.72)
    contact_modes = ((177.0 * tuning, 0.68, 0.052), (448.0, 0.28, 0.029),
                     (1121.0 * tuning, 0.17, 0.016), (2763.0, 0.10, 0.008))
    release_modes = ((126.0 * tuning, 0.46, 0.048), (341.0, 0.23, 0.037),
                     (594.0 * tuning, 0.11, 0.021))
    flux = 0.23 if right_arm else 0.0
    upper_arc = lower_arc = contact = chopper = 0.0
    out = []
    for i in range(round((gate + tail) * RATE)):
        t = i / RATE
        after = max(0.0, t - gate)
        frac = min(t / gate, 1.0)
        white = noise()
        core_noise, arc_noise, vent_noise = core_air(white), arc_air(white), vent_air(white)

        # The two pitched bands meet as the discharge loads. The core keeps turning underneath.
        start = math.exp(-t / 0.13)
        flux += TWO_PI / RATE * tuning * (101.0 + 35.0 * start - 11.0 * frac
                                          + 1.9 * math.sin(TWO_PI * 1.36 * t))
        lower_arc += TWO_PI / RATE * tuning * (745.0 - 450.0 * start - 68.0 * frac)
        upper_arc += TWO_PI / RATE * tuning * (1085.0 + 1560.0 * start - 170.0 * frac
                                               + 41.0 * math.sin(TWO_PI * 1.83 * t))
        chopper += TWO_PI / RATE * (29.0 + 7.0 * start + 1.7 * math.sin(TWO_PI * 2.1 * t))
        magnet = math.sin(flux) + 0.47 * math.sin(2.0 * flux + 0.85) + 0.27 * math.sin(4.0 * flux)
        iron = math.tanh(1.48 * magnet) + 0.23 * math.sin(0.5 * flux)
        grit = math.sin(lower_arc + 1.8 * math.sin(3.0 * flux))
        edge = math.sin(upper_arc + (2.25 - 0.5 * frac) * math.sin(2.0 * flux + 0.4))
        chop = (0.5 + 0.5 * math.sin(chopper + 0.43 * math.sin(1.61 * chopper))) ** 2
        breath = 0.54 + 0.46 * chop
        beam = (0.55 * iron + 0.28 * grit + (0.22 + 0.19 * start) * edge
                + breath * (1.55 * core_noise + 0.95 * arc_noise))
        beam *= (1.0 - math.exp(-t / 0.017)) * (0.81 + 0.19 * chop) * math.exp(-after / 0.016)

        contact += TWO_PI / RATE * (51.0 + 99.0 * math.exp(-t / 0.028))
        throw = 0.96 * math.sin(contact) * math.exp(-t / 0.090)
        if t < 0.24:
            throw += metal_strike(t, contact_modes) + 0.95 * vent_noise * math.exp(-t / 0.014)
        release = 0.0
        if t >= gate:
            valve = (1.0 - math.exp(-after / 0.010)) * math.exp(-after / 0.051)
            release = metal_strike(after, release_modes) + valve * (1.25 * arc_noise + 0.65 * vent_noise)
        out.append(throw + beam + release)

    casing = emitter_reflections(out, ((0.0037 * tuning, 0.16), (0.0093 / tuning, -0.10)))
    return finish(casing, fade_out=0.034, peak_dbfs=-7.0)


def medium_beam(right_arm=False):
    """A fast glassy upsweep bites into a sustained, noisy cutting edge."""
    gate, tail = 1.05, 0.17
    tuning = 0.989 if right_arm else 1.0
    noise = Noise(0x3D74A1 if right_arm else 0x15ACE3)
    edge_air = BandPass(3070.0 * tuning, 1.03)
    wire_air = BandPass(1310.0 * tuning, 1.7)
    switch_air = BandPass(5080.0 * tuning, 1.15)
    switch_modes = ((324.0, 0.45, 0.017), (873.0 * tuning, 0.34, 0.014),
                    (2584.0 * tuning, 0.13, 0.008))
    wire = 0.52 if right_arm else 0.0
    edge = foil = rasp = 0.0
    out = []
    for i in range(round((gate + tail) * RATE)):
        t = i / RATE
        after = max(0.0, t - gate)
        white = noise()
        hiss, friction, switch = edge_air(white), wire_air(white), switch_air(white)
        grip = math.exp(-t / 0.068)
        frac = min(t / gate, 1.0)
        # A pair of bowed resonances pulls up to pitch; a little slip keeps the sustain alive.
        wire += TWO_PI / RATE * tuning * (446.0 - 183.0 * grip - 26.0 * frac)
        edge += TWO_PI / RATE * tuning * (1280.0 - 820.0 * grip - 82.0 * frac
                                          + 22.0 * math.sin(TWO_PI * 2.35 * t))
        foil += TWO_PI / RATE * tuning * (2390.0 - 1010.0 * grip - 240.0 * frac)
        rasp += TWO_PI / RATE * (69.0 + 11.0 * math.sin(TWO_PI * 2.6 * t))
        bow = math.sin(wire + 0.85 * math.sin(2.0 * wire + 0.2))
        edge_tone = math.sin(edge + 1.28 * math.sin(wire) + 0.47 * math.sin(rasp))
        upper = math.sin(foil + 1.95 * math.sin(wire + 0.62))
        slip = (0.5 + 0.5 * math.sin(rasp + 0.73 * math.sin(0.57 * rasp))) ** 2
        burn = (0.23 * bow + 0.37 * edge_tone + (0.15 + 0.17 * grip) * upper
                + (0.65 + 0.65 * slip) * hiss + (0.65 + 0.32 * grip) * friction)
        burn *= (1.0 - math.exp(-t / 0.006)) * math.exp(-after / 0.008)
        strike = 0.0
        if t < 0.13:
            strike = metal_strike(t, switch_modes) + (1.45 * switch + 0.85 * hiss) * math.exp(-t / 0.011)
        tail_sound = 0.0
        if t >= gate:
            release = (1.0 - math.exp(-after / 0.004)) * math.exp(-after / 0.034)
            tail_sound = release * (1.20 * friction + 0.85 * hiss + 0.13 * math.sin(wire))
        out.append(strike + burn + tail_sound)

    casing = emitter_reflections(out, ((0.0026 / tuning, -0.12), (0.0061 * tuning, 0.08)))
    return finish(casing, fade_out=0.028, peak_dbfs=-9.5)


def pulse_fire():
    """Four main discharges, with a softer return from the second winding between them."""
    gate, tail = 0.80, 0.17
    noise = Noise(0xC7412B)
    bed_air = BandPass(870.0, 1.2)
    samples = []
    for i in range(round((gate + tail) * RATE)):
        t = i / RATE
        bed = 0.038 * math.sin(TWO_PI * 174.0 * t) + 0.22 * bed_air(noise())
        samples.append(bed * (1.0 - math.exp(-t / 0.018)) * math.exp(-max(0.0, t - gate) / 0.027))

    for n, onset in enumerate((0.0, 0.262, 0.524, 0.786)):
        for offset, level in ((0.0, 1.0), (0.112, 0.53)):
            start = onset + offset
            if start >= gate:
                continue
            first = round(start * RATE)
            bright = BandPass(2350.0 + 70.0 * n, 0.90)
            body = BandPass(590.0, 1.40)
            voice = (1.11 if offset else 1.0) * (1.0 - 0.009 * n)
            # Integrated exponential sweeps keep phase continuous through each rapid pitch drop.
            for j in range(min(round(0.15 * RATE), len(samples) - first)):
                age = j / RATE
                excite = 1.0 - math.exp(-age / 0.0017)
                piston = TWO_PI * (83.0 * age + 2.6 * (1.0 - math.exp(-age / 0.022)))
                coil = TWO_PI * voice * (257.0 * age + 7.1 * (1.0 - math.exp(-age / 0.024)))
                arc = TWO_PI * voice * (727.0 * age + 13.1 * (1.0 - math.exp(-age / 0.011)))
                white = noise()
                punch = 0.66 * math.sin(piston) * math.exp(-age / 0.032)
                coil_body = 0.55 * math.tanh(1.7 * math.sin(coil + 0.84 * math.sin(2.0 * coil + 0.5)))
                bite = math.sin(arc + 1.95 * math.sin(coil)) + 1.8 * bright(white)
                discharge = (punch + coil_body * math.exp(-age / 0.038)
                             + 0.51 * bite * math.exp(-age / 0.021)
                             + 0.95 * body(white) * math.exp(-age / 0.046))
                samples[first + j] += level * excite * discharge
    casing = emitter_reflections(samples, ((0.0044, 0.14), (0.0108, -0.075)))
    return finish(casing, fade_out=0.032, peak_dbfs=-6.0)


# Inharmonic plate modes (Hz, level, decay seconds); the near pair at 2.7 kHz beats.
ARMOR_MODES = (
    (830.0, 0.7, 0.05),
    (1985.0, 1.0, 0.045),
    (2705.0, 0.75, 0.04),
    (2731.0, 0.5, 0.038),
    (4120.0, 0.6, 0.028),
    (5860.0, 0.4, 0.018),
)


def armor_hit(duration=0.20):
    """Compact metal return: plate ring, short thunk, impact crack and a gated energy sizzle."""
    noise = Noise(0xA77E7)
    crack_filter = HighPass(3000.0)
    sizzle_filter = HighPass(6000.0)
    thunk_phase = 0.0
    out = []
    for i in range(int(duration * RATE)):
        t = i / RATE
        ring = sum(level * math.sin(TWO_PI * freq * t) * math.exp(-t / decay) for freq, level, decay in ARMOR_MODES)

        thunk_phase += TWO_PI * (190.0 + 90.0 * math.exp(-t / 0.006)) / RATE
        thunk = math.sin(thunk_phase) * math.exp(-t / 0.016)

        x = noise()
        crack = crack_filter(x) * math.exp(-t / 0.0025)
        gate = 0.55 + 0.45 * math.sin(TWO_PI * 92.0 * t)
        sizzle = sizzle_filter(x) * gate * math.exp(-t / 0.03)

        out.append(0.4 * ring + 0.35 * thunk + 0.8 * crack + 0.35 * sizzle)
    return finish(out, fade_out=0.045, peak_dbfs=-3.0)


def write_wav(name, samples):
    path = os.path.join(OUT_DIR, name)
    with wave.open(path, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(RATE)
        wav.writeframes(struct.pack("<%dh" % len(samples), *samples))
    peak = max(abs(s) for s in samples)
    print("%s: %.3f s, %d samples, peak %d (%.2f dBFS)"
          % (name, len(samples) / RATE, len(samples), peak, 20.0 * math.log10(peak / 32768.0)))


def machine_gun():
    """Three transients per cycle: the gas pulse, the cycling bolt and the quieter belt pawl."""
    noise = Noise(0x226113)
    report, action = BandPass(1680, .85), BandPass(3920, 1.4)
    out = []
    for i in range(round(.089 * RATE)):
        t = i / RATE
        x = noise()
        p = TWO_PI * (95*t + 2.1*(1-math.exp(-t/.009)))
        bolt = max(0., t-.026)
        pawl = max(0., t-.047)
        y = .78*math.sin(p)*math.exp(-t/.017) + 2.4*report(x)*math.exp(-t/.012)
        y += (t >= .026)*math.exp(-bolt/.005)*(.55*math.sin(TWO_PI*723*bolt)+1.3*action(x))
        y += (t >= .047)*math.exp(-pawl/.003)*.47*math.sin(TWO_PI*1890*pawl)
        out.append(y)
    return finish(out, .012, -10.)


def rack_launch():
    """A single tube uncaps, gives a short pneumatic cough, then ignites outside the rack."""
    noise = Noise(0xB802A)
    air, edge = BandPass(780, .65), BandPass(3180, 1.0)
    out = []
    for i in range(round(.145 * RATE)):
        t = i / RATE
        x = noise()
        ignition = max(0., t-.011)
        thrust = (1-math.exp(-ignition/.009))*math.exp(-ignition/.036)
        pressure = math.sin(TWO_PI*(86*t + 1.5*(1-math.exp(-t/.009))))
        cap = metal_strike(t, ((1170,.42,.009),(2430,.16,.006)))
        out.append(cap + .84*pressure*math.exp(-t/.020) + thrust*(2.3*air(x) + 1.35*edge(x)))
    return finish(out, .022, -12.)


def ordnance_impact(armor, gauss):
    """Plate flex and sheared fasteners on armor; a low strike followed by loose grit on stone."""
    noise = Noise(0x67A2 + 117*armor + 301*gauss)
    gravel, splinters = BandPass(530, .9), BandPass(2520, 1.1)
    length = (.54 if gauss else .26) if armor else (.48 if gauss else .30)
    modes = ((213,.67,.115),(647,.5,.077),(1523,.39,.046),(3170,.22,.031))
    out = []
    for i in range(round(length*RATE)):
        t = i/RATE
        x = noise()
        body = math.sin(TWO_PI*(46*t + 2.9*(1-math.exp(-t/.022))))
        grit, chip = gravel(x), splinters(x)
        if armor:
            ring = metal_strike(t*(1. if gauss else 1.43), modes)
            y = ring + .86*body*math.exp(-t/.055) + 2.2*chip*math.exp(-t/.011)
        else:
            slide = (1-math.exp(-t/.017))*math.exp(-t/(.103 if gauss else .065))
            y = .96*body*math.exp(-t/.067) + 2.7*grit*math.exp(-t/.047)
            y += slide*(.85+.28*math.cos(TWO_PI*32*t))*chip*2.2
        if gauss:
            y += .53*math.sin(TWO_PI*(37*t + 1.2*(1-math.exp(-t/.038))))*math.exp(-t/.13)
        out.append(y)
    return finish(out, .037, -8. if gauss else -13.)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Render the original Switchyard weapon sounds.")
    choices = parser.add_mutually_exclusive_group()
    choices.add_argument("--lasers-only", action="store_true")
    choices.add_argument("--ordnance-only", action="store_true")
    args = parser.parse_args()
    if not args.ordnance_only:
        write_wav("LaserBurn.wav", large_beam())
        write_wav("LaserBurnRight.wav", large_beam(right_arm=True))
        write_wav("ERMediumBurn.wav", medium_beam())
        write_wav("ERMediumBurnRight.wav", medium_beam(right_arm=True))
        write_wav("PulseFire.wav", pulse_fire())
    if not args.lasers_only:
        if not args.ordnance_only:
            write_wav("PulseArmorHit.wav", armor_hit())
        write_wav("MGTick.wav", machine_gun())
        write_wav("RackLaunch.wav", rack_launch())
        # The Gauss rifle's strikes are presentation_weapons.py's now.
        for surface, armor in (("Armor", True), ("Terrain", False)):
            write_wav("LRM" + surface + ".wav", ordnance_impact(armor, False))
