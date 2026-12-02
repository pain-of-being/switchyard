"""Level an authored voice by its loudest 400 ms against a reference voice: K-weighted (ITU-R BS.1770) momentary loudness.

Standard library only, for the deterministic generators. Mono 48 kHz floats or PCM16 integers.
"""
import math
import os
import struct
import wave

RATE = 48000
TWO_PI = 2.0 * math.pi
DIRECTORY = os.path.dirname(os.path.abspath(__file__))

# BS.1770-4 K-weighting at 48 kHz: the head's high shelf, then the revised low-frequency B-curve high-pass.
SHELF = ((1.53512485958697, -2.69169618940638, 1.19839281085285), (-1.69065929318241, 0.73248077421585))
HIGH_PASS = ((1.0, -2.0, 1.0), (-1.99004745483398, 0.99007225036621))


def _biquad(samples, coefficients):
    (b0, b1, b2), (a1, a2) = coefficients
    x1 = x2 = y1 = y2 = 0.0
    out = []
    for x in samples:
        y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, x, y1, y
        out.append(y)
    return out


def momentary_max(samples, full_scale=1.0):
    """The loudest 400 ms window, LUFS, stepped every 10 ms. Samples are scaled so that full_scale is 0 dBFS."""
    weighted = _biquad(_biquad([s / full_scale for s in samples], SHELF), HIGH_PASS)
    window, hop = round(0.4 * RATE), round(0.01 * RATE)
    running = [0.0]
    for y in weighted:
        running.append(running[-1] + y * y)
    if len(weighted) <= window:
        mean_square = running[-1] / window
    else:
        mean_square = max(running[i + window] - running[i] for i in range(0, len(weighted) - window + 1, hop)) / window
    return -0.691 + 10.0 * math.log10(max(mean_square, 1e-20))


def reference(name):
    """Momentary-max loudness of a shipped voice in this folder."""
    with wave.open(os.path.join(DIRECTORY, name + '.wav'), 'rb') as wav:
        assert wav.getnchannels() == 1 and wav.getframerate() == RATE and wav.getsampwidth() == 2, name
        frames = wav.readframes(wav.getnframes())
    return momentary_max(struct.unpack('<%dh' % (len(frames) // 2), frames), 32768.0)


def level(samples, target_lufs, ceiling_dbfs=-1.0, fade_in=0.001, fade_out=0.03):
    """Scale float samples to a momentary-max loudness. A sum that would pass the ceiling is soft-limited on its peaks only,
    then re-levelled, so dense transients keep their loudness without clipping. Returns PCM16 with short edge fades."""
    # DC-block at 20 Hz first, as generate.finish does.
    alpha, previous_x, previous_y, work = 1.0 / (1.0 + TWO_PI * 20.0 / RATE), 0.0, 0.0, []
    for x in samples:
        previous_y = alpha * (previous_y + x - previous_x)
        previous_x = x
        work.append(previous_y)
    ceiling = 10.0 ** (ceiling_dbfs / 20.0)
    for _ in range(6):
        gain = 10.0 ** ((target_lufs - momentary_max(work)) / 20.0)
        work = [s * gain for s in work]
        peak = max(abs(s) for s in work)
        if peak <= ceiling:
            break
        knee = 0.7 * ceiling
        work = [s if abs(s) <= knee else math.copysign(knee + (ceiling - knee) * math.tanh((abs(s) - knee) / (ceiling - knee)), s)
                for s in work]
    n = len(work)
    fade_in_n, fade_out_n = max(1, round(fade_in * RATE)), max(1, round(fade_out * RATE))
    out = []
    for i, s in enumerate(work):
        g = min(1.0, i / fade_in_n)
        if i >= n - fade_out_n:
            g *= 0.5 - 0.5 * math.cos(math.pi * (n - 1 - i) / fade_out_n)
        out.append(max(-32767, min(32767, round(s * g * 32767.0))))
    return out
