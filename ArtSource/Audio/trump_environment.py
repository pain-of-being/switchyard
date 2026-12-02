"""Build walking, machinery and Canyon sounds exclusively out of recorded speech."""
from functools import lru_cache
from math import ceil

import numpy as np


# Seconds in decoded recordings. A foot or motor can reuse a phoneme without carrying
# the adjacent word, crowd tail, or any prototype sound into its spatial emitter.
MOUTHS = {
    "oo": ("ts_ooh.mp3", .034, .349),
    "oh": ("ts_wrong.mp3", .106, .387),
    "low": ("ts_low_energy.mp3", .284, .529),
    "huge": ("ts_yuge.mp3", .110, .505),
    "uh": ("ts_ugh_ya_ye.mp3", .029, .232),
    "big": ("ts_big_league.mp3", .155, .313),
    "bing": ("ts_bing_bong.mp3", .209, .533),
    "bong": ("ts_bing_bong.mp3", .801, 1.073),
    "bomb": ("ts_bomb_them.mp3", .203, .480),
    "b": ("cs_bigchina.mp3", .110, .295),
    "tr": ("cs_trumpx3.mp3", .035, .194),
    "tr2": ("cs_trumpx3.mp3", .316, .484),
    "no": ("cs_nope.wav", .074, .252),
    "ch": ("ts_chyna.mp3", .071, .248),
    "ch2": ("ts_chyyna.mp3", .084, .287),
    "so": ("lib_so_amazing.mp3", .014, .257),
    "from": ("quote_water_entry.wav", .034, .244),
    "st": ("quote_water_entry.wav", .370, .578),
    "point": ("quote_water_entry.wav", .651, .979),
    "water": ("quote_water_entry.wav", 1.522, 1.984),
    "wa": ("quote_water_entry.wav", 1.517, 1.736),
    "plan": ("quote_overweight.wav", 1.201, 1.624),
    "cepts": ("quote_overweight.wav", .586, .945),
    "take": ("quote_override_damage.wav", .278, .480),
    "s": ("quote_override_damage.wav", .487, .704),
    "words": ("quote_preview.wav", .657, 1.134),
    "best": ("quote_preview.wav", .271, .552),
}

# Name, delivered duration, RMS (dBFS), source replay band (Hz), and two overlapping
# voice layers (phoneme, transposition in semitones, relative gain, overlap, pan).
# Pan is used only for CanyonLake, which the map treats as a two-channel background.
MOTORS = {
    "ReactorIdle": (6., -25., (54, 760), [("oo", -5, 1., .64, 0), ("low", -3, .43, .50, 0)]),
    "DriveLoad": (4., -20., (70, 1380), [("oh", -3, 1., .63, 0), ("bong", -3, .52, .39, 0)]),
    "TorsoYaw": (3.349, -22., (95, 1250), [("huge", -1, 1., .59, 0), ("uh", -2, .48, .55, 0)]),
    "TorsoPitch": (4.525, -23., (150, 1680), [("no", 2, .71, .61, 0), ("words", 1, .77, .42, 0)]),
    "VictorReactorIdle": (6., -25., (49, 705), [("oh", -6, .95, .66, 0), ("uh", -4, .52, .48, 0)]),
    "VictorDriveLoad": (4., -20., (64, 1210), [("huge", -5, 1., .54, 0), ("bomb", -4, .61, .40, 0)]),
    "VictorTorsoYaw": (3.095, -22., (100, 1440), [("plan", -4, 1., .61, 0), ("wa", -3, .52, .46, 0)]),
    "VictorTorsoPitch": (1.192, -23., (140, 1760), [("point", 2, .85, .58, 0), ("no", -1, .68, .47, 0)]),
    "CockpitHum": (8.342, -28., (80, 890), [("oo", 0, 1., .74, 0), ("oh", 2, .38, .62, 0)]),
    "JetBurn": (2., -18., (95, 3550), [("ch2", -4, .83, .63, 0), ("huge", -5, .71, .52, 0)]),
    "CanyonLake": (5.394, -25., (72, 2400), [("water", -4, .85, .72, -.73), ("oo", -1, .48, .63, .20),
                                              ("from", -2, .71, .61, .78)]),
    "CanyonRiver": (4.164, -23., (110, 4050), [("st", -3, .85, .63, 0), ("from", 3, .64, .52, 0), ("wa", -4, .35, .58, 0)]),
}

# Finite swells use recorded fricatives for air or coolant. The last two fields are
# seconds of rise and release; they act only as gain envelopes on the recordings.
SWELLS = {
    "CanyonGust1": (6.207, -23., (180, 3600), [("from", -3, .86, .70, 0), ("oo", -2, .44, .54, 0)], 1.76, 2.34),
    "CanyonGust2": (5.892, -24., (240, 4200), [("ch", -2, .79, .67, 0), ("water", -3, .58, .63, 0)], 1.27, 2.56),
    "CoolantExterior": (3.470, -19., (150, 4800), [("s", 1, .83, .62, 0), ("ch2", -4, .60, .52, 0)], .14, 1.27),
    "JetCutoff": (1.186, -19., (65, 2550), [("uh", -4, 1., .54, 0), ("from", -2, .65, .62, 0)], .06, .81),
}

# Each surface has four different recorded foot attacks and four different tails.
# A cabin contact favors the lower vowel; the exterior preserves a second, clear mouth attack.
FEET = {
    "Ground": (("b", "bing", "big", "bomb"), ("oh", "uh", "bong", "low"), 1360, -3),
    "Water": (("wa", "oh", "no", "oo"), ("water", "huge", "from", "ch2"), 2230, -1),
    "Sand": (("from", "so", "ch", "s"), ("st", "cepts", "ch2", "words"), 1920, -2),
    "Rock": (("tr", "take", "tr2", "best"), ("point", "b", "bing", "no"), 3450, 0),
}
DRY_LENGTHS = ((.776, .794, .810, .766), (.674, .680, .810, .616))
WATER_LENGTHS = ((.851, .847, .837, .740), (.599, .605, .628, .559))


def _bandpass(samples, low, high, rate):
    """Filter the recorded spectrum, including its real vocal folds and breath texture."""
    frequencies = np.fft.rfftfreq(len(samples), 1. / rate)
    square = frequencies * frequencies
    gain = square / (square + low * low) / (1. + (frequencies / high) ** 4)
    return np.fft.irfft(np.fft.rfft(samples) * gain, len(samples))


def _taper(samples, attack, release):
    out = samples.copy()
    for part, count in ((out, attack), (out[::-1], release)):
        count = min(len(part), max(1, count))
        t = np.linspace(0., 1., count)
        part[:count] *= t * t * (3. - 2. * t)
    return out


def _rotate_quiet_seam(samples):
    # Layers already wrap on the sample circle. Pick an actual adjacent sample pair
    # near a zero crossing; both stereo channels retain their relative timing.
    channels = samples.reshape(len(samples), -1)
    near = channels[:min(len(samples), 2400)]
    score = np.max(np.abs(np.diff(near, axis=0)), axis=1) + .025 * np.max(np.abs(near[1:]), axis=1)
    shift = 1 + int(np.argmin(score))
    return np.roll(samples, -shift, axis=0), shift


def write_environment(manifest):
    from trump_sound_pack import RATE, load_clip, master, pitch_shift_resample, place, save_wav

    @lru_cache(maxsize=256)
    def grain(mouth, semitones, low, high):
        filename, start, end = MOUTHS[mouth]
        recorded = load_clip(filename, start, end, trim_db=None, smart_end=False)
        voice = _bandpass(pitch_shift_resample(recorded, semitones), low, high, RATE)
        # Equalize the fragment RMS before arranging layers so a quiet lip consonant
        # remains useful next to a sustained voiced vowel.
        rms = np.sqrt(np.mean(voice * voice))
        if rms < .0001:
            raise ValueError(f"Silent mouth fragment {mouth} in {filename}")
        return voice * (.16 / rms)

    def provenance(mouth, pitch, gain, band, onset):
        filename, start, end = MOUTHS[mouth]
        return {"file": filename, "start_s": start, "end_s": end, "onset_s": round(onset, 6),
                "mouth": mouth, "pitch_semitones": pitch, "relative_gain": gain, "band_hz": list(band)}

    def texture(name, seconds, rms_db, band, layers, attack=None, release=None):
        size = round(seconds * RATE)
        channels = 2 if name == "CanyonLake" else 1
        mix = np.zeros((size, channels))
        sources = []
        for index, (mouth, pitch, gain, overlap, pan) in enumerate(layers):
            sound = grain(mouth, pitch, *band)
            sound = _taper(sound, round(len(sound) * .30), round(len(sound) * .33))
            count = max(2, ceil(size / (len(sound) * (1. - overlap))))
            period = size / count
            start = round(period * index / len(layers))
            mono = np.zeros(size)
            for repeat in range(count):
                at = round(start + repeat * period) % size
                span = min(len(sound), size - at)
                mono[at:at + span] += sound[:span]
                if span < len(sound):
                    mono[:len(sound) - span] += sound[span:]
            balance = np.sqrt(np.array([(1. - pan) / 2., (1. + pan) / 2.])) if channels == 2 else np.ones(1)
            mix += mono[:, None] * balance * gain
            row = provenance(mouth, pitch, gain, band, start / RATE)
            row.update(repetitions=count, repeat_period_samples=period, pan=pan)
            sources.append(row)
        mix = mix[:, 0] if channels == 1 else mix
        looping = attack is None
        if looping:
            mix, rotation = _rotate_quiet_seam(mix)
        else:
            mix = _taper(mix, round(RATE * attack), round(RATE * release))
        save_wav("ClassicAudio2017", name, master(mix, rms_db, -3., drive=1.05), channels=channels,
                 loop=looping, desc="Overlapping recorded mouth sounds: " + ", ".join(layer[0] for layer in layers),
                 sources=sources, manifest=manifest)
        metadata = manifest["ClassicAudio2017/" + name]
        if looping:
            metadata["seam_rotation_samples"] = rotation
        else:
            metadata["fade_s"] = [attack, release]

    for name, recipe in MOTORS.items():
        texture(name, *recipe)
    for name, recipe in SWELLS.items():
        texture(name, *recipe)

    for surface, (attacks, tails, cutoff, transpose) in FEET.items():
        lengths = WATER_LENGTHS if surface == "Water" else DRY_LENGTHS
        for outside in (False, True):
            for take, seconds in enumerate(lengths[int(outside)]):
                name = f"Step{surface}{'Outside' if outside else ''}{take + 1}"
                mix = np.zeros(round(seconds * RATE))
                sources = []
                index = (take + int(outside)) % 4
                shift = transpose + (-1, 1, 0, -2)[take]
                band = (83, cutoff) if outside else (64, round(cutoff * .64))
                onset = (.035, .052, .041, .060)[take]
                tail = tails[(take + 2 * int(outside)) % 4]
                layers = ((attacks[index], shift - (0 if outside else 3), .91 if outside else .68, 0.),
                          (tail, shift - 4, .62 if outside else .91, onset),
                          (tail, shift - 6, .25 if outside else .34, onset + (.12 if outside else .16)))
                for mouth, pitch, gain, at in layers:
                    sound = grain(mouth, pitch, *band)
                    sound = _taper(sound, round(RATE * (.010 if outside else .022)), round(len(sound) * .35))
                    place(mix, sound, at, gain)
                    sources.append(provenance(mouth, pitch, gain, band, at))
                mix = _taper(mix, round(.008 * RATE), round(.055 * RATE))
                save_wav("ClassicAudio2017", name, master(mix, -18.8 if outside else -20.3, -2.6, drive=1.06),
                         sources=sources, desc=f"Recorded {attacks[index]} contact and {tail} decay, {surface.lower()}",
                         manifest=manifest)
