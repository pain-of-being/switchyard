#!/usr/bin/env python3
"""Generate the Timber Wolf's original synthetic cockpit footfalls, one per foot.

Deterministic and standard library only, like generate.py beside it. Writes mono 48 kHz PCM16 WAVs:

    python3 ArtSource/Audio/footfall.py
"""

import math

from generate import HighPass, Noise, RATE, TWO_PI, finish, write_wav

# What differs between the feet: noise seed, thud pitch and the tuning of the frame's creak.
FEET = {
    "FootfallLeft.wav": (0xF007A, 92.0, 1.00),
    "FootfallRight.wav": (0xF007B, 98.0, 1.045),
}
# The leg frame taking the load (Hz, level, decay seconds). The modes are inharmonic, as a welded box is.
FRAME_MODES = ((212.0, 1.0, 0.085), (347.0, 0.6, 0.060), (506.0, 0.4, 0.045), (733.0, 0.22, 0.030))


def footfall(seed, thud_hz, tuning, duration=0.62):
    """Seventy-five tonnes arriving on one foot, heard through the hull: a ground thud falling in pitch, the
    knock of the pad, crushed gravel, the frame and actuator taking the load, and loose cockpit fittings."""
    noise = Noise(seed)
    rattle_filter = HighPass(2600.0)
    hiss_filter = HighPass(1500.0)
    thud_phase = knock_phase = sub_phase = 0.0
    gravel = grit = hiss = 0.0
    grain = 1.0
    out = []
    for i in range(int(duration * RATE)):
        t = i / RATE
        # The pad takes weight over several low-frequency cycles before the hull settles.
        attack = 1.0 - math.exp(-t / 0.016)

        thud_phase += TWO_PI * (46.0 + (thud_hz - 46.0) * math.exp(-t / 0.060)) / RATE
        sub_phase += TWO_PI * 34.0 / RATE
        thud = math.sin(thud_phase) * math.exp(-t / 0.14) + 0.18 * math.sin(sub_phase) * math.exp(-t / 0.16)
        knock_phase += TWO_PI * (128.0 + 90.0 * math.exp(-t / 0.014)) * tuning / RATE
        knock = math.sin(knock_phase) * math.exp(-t / 0.042)

        # Gravel is noise through a closing low-pass, broken into grains that thin out as the pad settles.
        x = noise()
        if i % 180 == 0:
            grain = 0.35 + 0.65 * abs(noise())
        cutoff = 300.0 + 850.0 * math.exp(-t / 0.05)
        gravel += (1.0 - math.exp(-TWO_PI * cutoff / RATE)) * (x - gravel)
        grit += (1.0 - math.exp(-TWO_PI * 900.0 / RATE)) * (x * grain - grit)
        crush = gravel * math.exp(-t / 0.060) + 0.5 * grit * math.exp(-t / 0.11)

        frame = sum(level * math.sin(TWO_PI * hz * tuning * t) * math.exp(-t / decay)
                    for hz, level, decay in FRAME_MODES)
        # The actuator's breath peaks a little after contact, once the knee has taken the weight.
        load = (t / 0.055) * math.exp(1.0 - t / 0.055)
        hiss += (1.0 - math.exp(-TWO_PI * 2400.0 / RATE)) * (hiss_filter(x) - hiss)
        rattle = rattle_filter(x) * math.exp(-t / 0.035) * (0.5 + 0.5 * math.sin(TWO_PI * 47.0 * tuning * t)) ** 6

        out.append(attack * (0.95 * thud + 0.38 * knock + 0.68 * crush + 0.27 * frame)
                   + load * (0.065 * hiss * math.exp(-t / 0.20) + 0.022 * rattle))
    return finish(out, fade_out=0.16, peak_dbfs=-6.5)


if __name__ == "__main__":
    for name, voice in FEET.items():
        write_wav(name, footfall(*voice))
