"""Render Ella's cockpit computer as heard through the mech's cabin speaker.

python ArtSource/Audio/ella_cockpit.py [--boost-db 3] [--wet 0.2] [--rt60 0.55]

Reads the 122 source cues in ArtSource/Audio/Betty/Waves and writes processed 48 kHz mono PCM16 copies to
Saved/EllaCockpit/Waves. The sources are untouched. Per cue:
  - a comms-speaker band (high-pass 220 Hz, gentle low-pass 7.5 kHz) with a -3 dB cut at 400 Hz, where
    the voice already gathers, and a +3 dB presence lift at 2.6 kHz;
  - gentle tanh saturation of the speaker;
  - a small metal cabin: early reflections at 3-24 ms and a damped tail above 600 Hz (RT60 0.55 s by default),
    kept out of the low-mids so it does not muddy the voice;
  - the loudest 400 ms raised by --boost-db over the source (BS.1770 momentary), peaks held under -1 dBFS.
Deterministic: the reverb tail uses a fixed seed. Import with ImportBettyElla.py -EllaCockpit.
"""
import argparse
import json
import math
import sys
import wave
from pathlib import Path

import numpy as np
from scipy import signal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import loudness  # noqa: E402

RATE = 48000
SOURCE = HERE / 'Betty' / 'Waves'
MANIFEST = HERE / 'Betty' / 'Ella.json'
OUTPUT = HERE.parents[1] / 'Saved' / 'EllaCockpit' / 'Waves'
PEAK = 10 ** (-1. / 20.)


def read(path):
    with wave.open(str(path), 'rb') as clip:
        if (clip.getframerate(), clip.getnchannels(), clip.getsampwidth()) != (RATE, 1, 2):
            raise ValueError(f'{path.name} must be 48 kHz mono PCM16')
        return np.frombuffer(clip.readframes(clip.getnframes()), '<i2').astype(np.float64) / 32768.


def write(path, samples):
    path.parent.mkdir(parents=True, exist_ok=True)
    pcm = np.clip(np.round(samples * 32767.), -32768, 32767).astype('<i2')
    with wave.open(str(path), 'wb') as clip:
        clip.setnchannels(1)
        clip.setsampwidth(2)
        clip.setframerate(RATE)
        clip.writeframes(pcm.tobytes())


def peaking(frequency, gain_db, q):
    """RBJ peaking EQ as second-order sections."""
    a = 10 ** (gain_db / 40.)
    w = 2. * math.pi * frequency / RATE
    alpha = math.sin(w) / (2. * q)
    b = np.array([1. + alpha * a, -2. * math.cos(w), 1. - alpha * a])
    den = np.array([1. + alpha / a, -2. * math.cos(w), 1. - alpha / a])
    return np.concatenate([b / den[0], den / den[0]])[None, :]


SPEAKER = np.concatenate([
    signal.butter(2, 220., 'highpass', fs=RATE, output='sos'),
    signal.butter(2, 7500., 'lowpass', fs=RATE, output='sos'),
    peaking(400., -3., 1.),
    peaking(2600., 3., 1.2),
])


def cabin_impulse(rt60):
    """Early reflections off nearby panels, then a damped, band-limited tail."""
    length = int(RATE * min(2.5, rt60 * 1.5))
    t = np.arange(length) / RATE
    ir = np.zeros(length)
    ir[0] = 1.
    for delay_ms, gain in ((3.1, .62), (5.7, -.48), (8.3, .41), (11.9, -.33), (14.6, .29), (19.2, -.22), (23.8, .18)):
        ir[int(RATE * delay_ms / 1000.)] += gain
    noise = np.random.default_rng(20171019).standard_normal(length)
    tail = noise * np.exp(-6.907755 * t / rt60) * (t > .012)
    tail = signal.sosfilt(np.concatenate([signal.butter(2, 600., 'highpass', fs=RATE, output='sos'),
                                          signal.butter(2, 4000., 'lowpass', fs=RATE, output='sos')]), tail)
    early = np.sqrt(np.sum(ir[1:] ** 2))
    ir[1:] += tail[1:] * early * 2.2 / max(np.sqrt(np.sum(tail ** 2)), 1e-12)
    return ir


def limit(samples, ceiling=PEAK):
    """Envelope limiter: 1 ms attack, 60 ms release, so peaks stay under the ceiling without clipping."""
    attack, release = math.exp(-1. / (RATE * .001)), math.exp(-1. / (RATE * .060))
    env, out = 0., np.empty_like(samples)
    for i, x in enumerate(np.abs(samples)):
        env = x if x > env else release * env + (1. - release) * x
        env = max(env, attack * env + (1. - attack) * x)
        out[i] = min(1., ceiling / env) if env > 0. else 1.
    smoothed = signal.sosfilt(signal.butter(1, 200., 'lowpass', fs=RATE, output='sos'), out)
    return samples * np.minimum(out, smoothed)


def process(dry, impulse, wet_level, boost_db):
    speaker = signal.sosfilt(SPEAKER, dry)
    peak = max(np.max(np.abs(speaker)), 1e-9)
    speaker = np.tanh(1.8 * speaker / peak * .9) / math.tanh(1.8) * peak
    padded = np.concatenate([speaker, np.zeros(len(impulse))])
    wet = signal.fftconvolve(padded, impulse)[:len(padded)]
    wet *= wet_level * np.sqrt(np.mean(speaker ** 2)) / max(np.sqrt(np.mean(wet ** 2)), 1e-12)
    mixed = padded + wet
    # Trim the inaudible end of the tail, then fade the last 50 ms.
    audible = np.nonzero(np.abs(mixed) > 10 ** (-72. / 20.))[0]
    mixed = mixed[:max(len(dry), audible[-1] + 1 if len(audible) else len(dry))]
    fade = min(len(mixed), int(RATE * .05))
    mixed[-fade:] *= np.linspace(1., 0., fade)
    # Match the source's loudest 400 ms, plus the boost, then hold the peaks.
    target = loudness.momentary_max(dry.tolist()) + boost_db
    mixed *= 10 ** ((target - loudness.momentary_max(mixed.tolist())) / 20.)
    return limit(mixed), target


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--boost-db', type=float, default=3., help='Loudness raise over each source cue')
    parser.add_argument('--wet', type=float, default=.2, help='Cabin reverb level relative to the speaker')
    parser.add_argument('--rt60', type=float, default=.55, help='Cabin decay time in seconds')
    parser.add_argument('--only', nargs='*', help='Event IDs to render, e.g. BB_Mech_Reactor_Online')
    args = parser.parse_args()
    lines = json.loads(MANIFEST.read_text())['lines']
    impulse = cabin_impulse(args.rt60)
    for line in lines:
        event = line['event_id']
        if args.only and event not in args.only:
            continue
        dry = read(SOURCE / line['filename'])
        wet, target = process(dry, impulse, args.wet, args.boost_db)
        write(OUTPUT / (event + '.wav'), wet)
        print(f'{event}: {len(dry) / RATE:.2f} s -> {len(wet) / RATE:.2f} s, loudest 400 ms {target:.1f} LUFS, '
              f'peak {20 * math.log10(max(np.max(np.abs(wet)), 1e-9)):.1f} dBFS')
    print(f'Wrote {OUTPUT}')


if __name__ == '__main__':
    main()
