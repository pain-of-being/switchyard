#!/usr/bin/env python3
"""A short stereo listening cut of the AC/10 and IS laser voices, for ears only: written under Saved, never imported.

    python3 ArtSource/Audio/listen_cut.py

The AC/5 shot first for reference, then the AC/10 shot, plate, ground and last round, then each IS laser pair burning together
as a paired mount fires them, the left-hand take to the left and the right-hand twin to the right.
"""
import os
import struct
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
OUTPUT = os.path.join(HERE, '..', '..', 'Saved', 'WeaponAudioListen', 'AC10_ISLasers_Listen.wav')
RATE = 48000
CENTRE, LEFT, RIGHT = (0.71, 0.71), (0.86, 0.34), (0.34, 0.86)
CUE = (
    (0.00, 'AC5Fire', CENTRE), (1.90, 'AC10Fire', CENTRE), (4.50, 'AC10Armor', CENTRE), (5.65, 'AC10Terrain', CENTRE),
    (6.95, 'AC10LastRound', CENTRE),
    (9.55, 'ISSmallBurn', LEFT), (9.58, 'ISSmallBurnRight', RIGHT),
    (10.85, 'ISMediumBurn', LEFT), (10.88, 'ISMediumBurnRight', RIGHT),
    (12.30, 'ISLargeBurn', LEFT), (12.33, 'ISLargeBurnRight', RIGHT),
)


def read(name):
    with wave.open(os.path.join(HERE, name + '.wav'), 'rb') as w:
        assert w.getnchannels() == 1 and w.getframerate() == RATE, name
        frames = w.readframes(w.getnframes())
    return [s / 32768.0 for s in struct.unpack('<%dh' % (len(frames) // 2), frames)]


def main():
    clips = [(round(at * RATE), read(name), pan, name) for at, name, pan in CUE]
    length = max(start + len(samples) for start, samples, _, _ in clips) + RATE // 4
    left, right = [0.0] * length, [0.0] * length
    for start, samples, (gl, gr), _ in clips:
        for i, s in enumerate(samples):
            left[start + i] += gl * s
            right[start + i] += gr * s
    peak = max(max(abs(v) for v in left), max(abs(v) for v in right))
    gain = min(1.0, 0.89 / peak)           # keep the summed pairs under -1 dBFS
    os.makedirs(os.path.dirname(OUTPUT), exist_ok=True)
    with wave.open(OUTPUT, 'wb') as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b''.join(struct.pack('<hh', round(l * gain * 32767), round(r * gain * 32767)) for l, r in zip(left, right)))
    with open(OUTPUT[:-4] + '.txt', 'w') as index:
        index.write(''.join(f'{start / RATE:6.2f} s  {name}\n' for start, _, _, name in clips))
    print(f'{os.path.normpath(OUTPUT)}: {length / RATE:.2f} s stereo, gain {gain:.2f}')


if __name__ == '__main__':
    main()
