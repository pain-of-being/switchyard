#!/usr/bin/env python3
"""Generate the Timber Wolf's original synthetic cockpit engine loops.

Deterministic and standard library only, like generate.py beside it. Writes seamless mono 48 kHz PCM16 loops:

    python3 ArtSource/Audio/drive_audio.py

ReactorIdle.wav is the bed that is always there. DriveLoad.wav is the drivetrain, to be faded in over it with
speed in either direction. Neither carries footfalls: every modulation in them is slower than a breath or faster
than a step.
"""

import math

from generate import HighPass, LowPass, Noise, RATE, TWO_PI, write_wav


def looped_noise(seed, count, *filters):
    """White noise through a chain of filters. Each filter runs over the loop twice and the second pass is kept,
    so it starts the loop in the state it ends it and the noise closes without a seam."""
    noise = Noise(seed)
    out = [noise() for _ in range(count)]
    for step in filters:
        for _ in range(2):
            passed = [step(x) for x in out]
        out = passed
    return out


def finish_loop(samples, peak_dbfs):
    """Gently saturate, remove DC, normalise the peak, quantise. Nothing here has memory, so the loop stays closed."""
    drive = 1.1 / max(abs(s) for s in samples)
    shaped = [math.tanh(drive * s) for s in samples]
    mean = sum(shaped) / len(shaped)
    shaped = [s - mean for s in shaped]
    gain = 10.0 ** (peak_dbfs / 20.0) / max(abs(s) for s in shaped)
    pcm = [int(round(32767.0 * s * gain)) for s in shaped]
    # Rotate the complete period to a quiet zero crossing. Starting or stopping
    # the stream there also avoids a step relative to digital silence.
    crossing = min((i for i in range(len(pcm)) if pcm[i-1] <= 0 < pcm[i]),
                   key=lambda i: max(-pcm[i-1], pcm[i]))
    return pcm[crossing:] + pcm[:crossing]


# The reactor's hum as (harmonic, level, breaths per loop, breath phase). The fundamental is felt more than heard;
# the second to sixth carry it on a small speaker.
REACTOR_HZ = 44.0
REACTOR = (
    (1, 0.50, 1, 0.0),
    (2, 1.00, 2, 1.9),
    (3, 0.80, 1, 3.1),
    (4, 0.62, 3, 0.7),
    (5, 0.56, 2, 4.4),
    (6, 0.46, 1, 5.2),
    (7, 0.32, 3, 2.6),
    (8, 0.24, 2, 1.1),
    (10, 0.13, 1, 3.9),
    (12, 0.07, 3, 0.4),
)


def reactor_idle(seconds=6.0):
    """A reactor at rest: a low hum whose harmonics breathe out of step, a transformer beating slowly against
    it, coolant moving in the pipes and a fan somewhere behind the seat."""
    count = int(round(seconds * RATE))
    coolant = looped_noise(0x1D7E0, count, HighPass(240.0), LowPass(900.0), LowPass(900.0))
    air = looped_noise(0x1D7E1, count, HighPass(1800.0), LowPass(4500.0), LowPass(4500.0))
    out = []
    for i in range(count):
        t = i / RATE
        turn = TWO_PI * t / seconds  # Once round the loop: anything at a whole multiple of this closes.
        wander = 0.8 * math.sin(turn)
        hum = 0.0
        for harmonic, level, breaths, phase in REACTOR:
            breath = 1.0 + 0.16 * math.sin(breaths * turn + phase)
            hum += level * breath * math.sin(harmonic * (TWO_PI * REACTOR_HZ * t + wander) + phase)
        # Half a hertz off the third harmonic, so the two swell together once every two seconds.
        transformer = 0.22 * math.sin(TWO_PI * (3.0 * REACTOR_HZ + 0.5) * t)

        flow = coolant[i] * (1.0 + 0.20 * math.sin(turn + 1.0) + 0.10 * math.sin(4.0 * turn))
        fan = math.sin(TWO_PI * 612.0 * t + 1.2 * math.sin(5.0 * turn))
        fan += 0.4 * math.sin(TWO_PI * 918.0 * t + 1.8 * math.sin(5.0 * turn) + 0.9)

        out.append(hum + transformer + 2.6 * flow + 0.035 * fan + 0.35 * air[i])
    return finish_loop(out, peak_dbfs=-12.0)


# The drivetrain's two gear trains as (mesh Hz, shaft Hz, level, harmonic levels). They are not in tune with each
# other or with the reactor, which is what makes it a gearbox and not a chord.
GEARS = (
    (97.0, 24.25, 1.0, (0.55, 1.00, 0.85, 0.60, 0.50, 0.34, 0.26, 0.16, 0.12)),
    (163.0, 23.25, 0.55, (0.80, 1.00, 0.55, 0.35, 0.20)),
)


def drive_load(seconds=4.0):
    """The legs' drivetrain under load: two gear trains meshing with their shafts' roughness on them, a hydraulic
    pump's whine, bearings grinding in step with the shaft, and the hull rumbling under it all."""
    count = int(round(seconds * RATE))
    grind = looped_noise(0xD21FE, count, HighPass(300.0), LowPass(1600.0), LowPass(1600.0))
    rumble = looped_noise(0xD21FF, count, HighPass(35.0), LowPass(110.0), LowPass(110.0))
    hiss = looped_noise(0xD2200, count, HighPass(2200.0), LowPass(5000.0), LowPass(5000.0))
    out = []
    for i in range(count):
        t = i / RATE
        turn = TWO_PI * t / seconds
        gears = 0.0
        for mesh_hz, shaft_hz, level, harmonics in GEARS:
            shaft = TWO_PI * shaft_hz * t
            rough = 1.0 + 0.30 * math.sin(shaft) + 0.15 * math.sin(2.0 * shaft + 1.0)
            mesh = TWO_PI * mesh_hz * t + 0.5 * math.sin(shaft)
            gears += level * rough * sum(h * math.sin((k + 1) * mesh + 1.7 * k) for k, h in enumerate(harmonics))

        shaft = TWO_PI * GEARS[0][1] * t
        pump = math.sin(TWO_PI * 742.0 * t + 0.7 * math.sin(shaft) + 0.5 * math.sin(3.0 * turn))
        pump += 0.45 * math.sin(TWO_PI * 1113.0 * t + 1.05 * math.sin(shaft) + 0.75 * math.sin(3.0 * turn) + 2.0)
        bearing = grind[i] * (0.6 + 0.4 * math.sin(shaft + 0.8) ** 2)
        hull = rumble[i] + 0.04 * math.sin(2.0 * shaft)

        load = 1.0 + 0.05 * math.sin(turn) + 0.03 * math.sin(2.0 * turn + 2.0)
        out.append(load * (gears + 0.22 * pump + 5.0 * bearing) + 7.0 * hull + 0.7 * hiss[i])
    return finish_loop(out, peak_dbfs=-9.0)


if __name__ == "__main__":
    write_wav("ReactorIdle.wav", reactor_idle())
    write_wav("DriveLoad.wav", drive_load())
