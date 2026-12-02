#!/usr/bin/env python3
"""Synthesize the AC/5's 5-inch (127 mm) high-velocity cannon: its report and the shell striking armor or ground.

Deterministic and standard library only, matching generate.py and presentation_weapons.py.
Writes mono 48 kHz PCM16 WAVs:

    python3 ArtSource/Audio/ac5_audio.py [--voice punch|heavy] [--output-dir ArtSource/Audio]

AC5Fire.wav is the report. AC5Armor.wav and AC5Terrain.wav are what the shell does on arrival, in place of the Gauss strikes
it used to borrow.

The report is a blast, not a tone: the gas body is filtered noise that a mid-band bark, a bore crack and a muzzle-brake chuff
ride on, followed by the breech cycle and the canyon tail. A pitch-dropping sine thump reads as a drum, so only a small one is
kept under the body. `punch` is the shipped voice: tight, bright, hard front edge. `heavy` keeps more of the low body and a longer
blast for a fatter, slower gun. Levels are set by K-weighted loudness, not by peak: both sit near the old shot's loudness, and
`punch` is about 2 dB under it because it keeps less sub-bass energy at the same -1.6 dBFS peak (see RangeProjectiles.cpp's AC/5 volume).
"""

import argparse
import math
from pathlib import Path

from generate import BandPass, HighPass, LowPass, Noise, RATE, TWO_PI, emitter_reflections, finish, metal_strike
from presentation_weapons import squash, write_wav

DIRECTORY = Path(__file__).resolve().parent

# Layer gains and decays (s) for each voice. Gains are in the units of the layer's own unit-RMS noise or oscillator.
VOICES = {
    "punch": dict(crack=2.5, crack_tau=0.0085, shock=2.6, report=2.72, report_tau=0.024, brake=0.7425, brake_tau=0.050,
                  body=0.63, body_tau=0.070, whump=0.36, whump_tau=0.14, chest=0.55, bubble=0.40, sub=0.10, bark=1.007,
                  bark_hi=1.43, tube=0.44, tail=1.05, mech=1.15, drive=1.05),
    "heavy": dict(crack=1.72, crack_tau=0.0070, shock=2.2, report=1.92, report_tau=0.030, brake=0.88, brake_tau=0.075,
                  body=0.84, body_tau=0.095, whump=0.56, whump_tau=0.20, chest=0.75, bubble=0.60, sub=0.16, bark=0.889,
                  bark_hi=0.91, tube=0.40, tail=1.25, mech=1.15, drive=1.05),
}


def unit_scale(cutoff_hz: float) -> float:
    """Gain that brings white noise through two cascaded one-pole low-passes at cutoff_hz back to unit RMS."""
    noise = Noise(0x1234567)
    first, second = LowPass(cutoff_hz), LowPass(cutoff_hz)
    energy = sum(second(first(noise())) ** 2 for _ in range(24000))
    return 1.0 / math.sqrt(energy / 24000)


def ac5_five_inch_fire(voice: str = "punch", seconds: float = 1.45) -> list[int]:
    """A 5-inch (127 mm L/54) cannon: supersonic muzzle N-wave crack, wide-band propellant report and muzzle-brake chuff,
    a noise-driven gas body with a small chest thump (60-190 Hz), forged gun-tube/trunnion recoil modes, hydro-pneumatic
    counter-recoil with sliding-wedge breech/casing ejection (~0.19-0.35 s), and an air-absorbed outdoor canyon blast tail
    finishing cleanly inside the 1.58 s cycle.
    """
    p = VOICES[voice]
    noise, noise_tail, noise_report, noise_brake = Noise(0xAC50127), Noise(0x5127CA9), Noise(0xB4A5E11), Noise(0xC0FFEE5)

    crack_hp = HighPass(1450.0)
    slap_bp = BandPass(1150.0, 0.80)
    bark_low = BandPass(215.0, 0.72)
    bark_mid = BandPass(560.0, 0.78)
    bark_high = BandPass(1250.0, 0.80)
    report_bp = BandPass(2300.0, 0.55)
    brake_lp = (LowPass(3600.0), LowPass(3600.0))
    body_lp = (LowPass(520.0), LowPass(520.0))
    whump_lp = (LowPass(170.0), LowPass(170.0))
    blast_roar = LowPass(2600.0)
    canyon_rumble = LowPass(195.0)
    breech_air = BandPass(1850.0, 1.15)
    hiss_bp = BandPass(2950.0, 0.90)
    brake_gain, body_gain, whump_gain = unit_scale(3600.0), unit_scale(520.0), unit_scale(170.0)

    # Thick-walled forged 127 mm ordnance barrel & breech-ring modes (damped faster & pitched lower than Gauss rails)
    tube_modes = (
        (134.0, 0.52, 0.21),
        (278.0, 0.44, 0.15),
        (512.0, 0.34, 0.10),
        (886.0, 0.22, 0.065),
        (1470.0, 0.14, 0.040),
    )
    # Spent brass/steel 5-inch cartridge case kicked clear of the chute around t = 0.252 s
    casing_modes = (
        (638.0, 0.34, 0.075),
        (1174.0, 0.42, 0.058),
        (1892.0, 0.26, 0.042),
        (2740.0, 0.18, 0.028),
    )
    breech_open_modes = ((196.0, 0.55, 0.038), (740.0, 0.36, 0.022), (1680.0, 0.28, 0.012))
    breech_lock_modes = ((162.0, 0.48, 0.042), (590.0, 0.30, 0.020), (1390.0, 0.22, 0.011))

    bubble_phase = punch_phase = sub_phase = 0.0
    air_lp_state = 0.0
    out = []

    n_samples = round(seconds * RATE)
    for i in range(n_samples):
        t = i / RATE
        x = noise()
        xt = noise_tail()
        xr = noise_report()
        xb = noise_brake()

        # 1. Supersonic bore exit N-wave shock crack (Mach 3.8 shell) + 13 ms ground bounce slap
        n_wave = (1.0 - t / 0.0022) * math.exp(-t / 0.0018) if t < 0.006 else 0.0
        crack = (p["shock"] * n_wave + p["crack"] * crack_hp(x) * math.exp(-t / p["crack_tau"])) * (1.0 - math.exp(-t / 0.00035))
        ground_slap = 0.0
        if t >= 0.013:
            tg = t - 0.013
            ground_slap = 1.15 * slap_bp(x) * (1.0 - math.exp(-tg / 0.0012)) * math.exp(-tg / 0.018)

        # 2. Wide-band propellant report and the muzzle brake's chuff 4.5 ms behind the bore crack
        report = p["report"] * report_bp(xr) * (1.0 - math.exp(-t / 0.0008)) * math.exp(-t / p["report_tau"])
        brake = 0.0
        if t >= 0.0045:
            tb = t - 0.0045
            brake = p["brake"] * brake_gain * brake_lp[1](brake_lp[0](xb)) * (1.0 - math.exp(-tb / 0.003)) * math.exp(-tb / p["brake_tau"])

        # 3. Propellant gas body: filtered noise for the blast and its low whump, over a small pitch-dropping chest thump
        gas = p["body"] * body_gain * body_lp[1](body_lp[0](x)) * (1.0 - math.exp(-t / 0.0012)) * math.exp(-t / p["body_tau"])
        whump = p["whump"] * whump_gain * whump_lp[1](whump_lp[0](xt)) * (1.0 - math.exp(-t / 0.003)) * math.exp(-t / p["whump_tau"])
        bubble_phase += TWO_PI * (62.0 + 100.0 * math.exp(-t / 0.045)) / RATE
        bubble = math.tanh(1.7 * (math.sin(bubble_phase) + 0.4 * math.sin(2.0 * bubble_phase + 0.35)))
        bubble *= (1.0 - math.exp(-t / 0.0018)) * math.exp(-t / 0.13)
        punch_phase += TWO_PI * (92.0 + 95.0 * math.exp(-t / 0.032)) / RATE
        chest_punch = math.tanh(2.1 * math.sin(punch_phase)) * (1.0 - math.exp(-t / 0.0015)) * math.exp(-t / 0.085)
        sub_phase += TWO_PI * (52.0 + 16.0 * math.exp(-t / 0.070)) / RATE
        sub_weight = math.sin(sub_phase) * (1.0 - math.exp(-t / 0.005)) * math.exp(-t / 0.20)

        # 4. Artillery mid-band propellant bark (gives "5-inch naval/field gun" authority on all speakers)
        bark_env = (1.0 - math.exp(-t / 0.0014)) * math.exp(-t / 0.072)
        bark = p["bark"] * (1.95 * bark_low(x) + 1.55 * bark_mid(x)) * bark_env
        bark += p["bark_hi"] * bark_high(xr) * (1.0 - math.exp(-t / 0.0012)) * math.exp(-t / 0.045)

        # 5. Heavy gun-cradle & barrel resonance
        tube = metal_strike(t, tube_modes) * (1.0 - math.exp(-t / 0.002))

        # 6. Progressive air-absorbed outdoor canyon blast & cliff reflections
        cutoff_hz = 240.0 + 3100.0 * math.exp(-t / 0.19)
        alpha = 1.0 - math.exp(-TWO_PI * cutoff_hz / RATE)
        raw_roar = blast_roar(0.65 * x + 0.55 * xt)
        air_lp_state += alpha * (raw_roar - air_lp_state)

        roar_env = (1.0 - math.exp(-t / 0.008)) * (0.72 * math.exp(-t / 0.23) + 0.34 * math.exp(-t / 0.58))
        rumble_env = (1.0 - math.exp(-t / 0.025)) * math.exp(-t / 0.72)
        canyon_tail = 1.45 * air_lp_state * roar_env + 0.95 * canyon_rumble(xt) * rumble_env

        # 7. Hydro-pneumatic counter-recoil, sliding-wedge breech unlock (0.188 s), case eject (0.252 s), lock (0.345 s)
        mech = 0.0
        if 0.060 <= t < 0.260:
            tr = t - 0.060
            mech += 0.22 * hiss_bp(xt) * math.sin(math.pi * min(1.0, tr / 0.18)) * math.exp(-tr / 0.11)
        if t >= 0.188:
            tb = t - 0.188
            mech += 0.34 * metal_strike(tb, breech_open_modes) + 0.28 * breech_air(x) * math.exp(-tb / 0.010)
        if t >= 0.252:
            tc = t - 0.252
            mech += 0.20 * metal_strike(tc, casing_modes) * (1.0 - math.exp(-tc / 0.0015))
        if t >= 0.345:
            tl = t - 0.345
            mech += 0.26 * metal_strike(tl, breech_lock_modes) + 0.18 * breech_air(xt) * math.exp(-tl / 0.008)

        sample = (
            1.65 * crack
            + 0.85 * ground_slap
            + report
            + brake
            + gas
            + whump
            + p["bubble"] * bubble
            + p["chest"] * chest_punch
            + p["sub"] * sub_weight
            + bark
            + p["tube"] * tube
            + p["tail"] * canyon_tail
            + p["mech"] * mech
        )
        out.append(sample)

    # Early exterior gun-shield & canyon wall reflections (6.8 ms mount bounce, 86 ms near rock, 198 ms opposite wall)
    with_reflections = emitter_reflections(
        squash(out, p["drive"]),
        ((0.0068, 0.22), (0.021, -0.12), (0.086, 0.18), (0.198, 0.11), (0.355, 0.055)),
    )
    return finish(with_reflections, fade_out=0.26, peak_dbfs=-1.6)


def debris(seed: int, count: int, start: float, end: float, low_hz: float, high_hz: float,
           tau: tuple[float, float], level: tuple[float, float]) -> list[tuple[float, float, float, float]]:
    """Deterministic scatter of (time, Hz, decay, level): grains thin out and soften over the span, like fragments settling."""
    noise = Noise(seed)
    grains = []
    for k in range(count):
        u = (k + 0.5 + 0.35 * noise()) / count
        hz = low_hz * (high_hz / low_hz) ** ((noise() + 1.0) / 2.0)
        decay = tau[0] + (tau[1] - tau[0]) * (noise() + 1.0) / 2.0
        gain = (level[0] + (level[1] - level[0]) * (1.0 - u)) * (0.6 + 0.4 * (noise() + 1.0) / 2.0)
        grains.append((start + (end - start) * u**1.5, hz, decay, gain))
    return grains


def scatter(length: float, grains: list[tuple[float, float, float, float]], seed: int, quality: float) -> list[float]:
    """Sum short resonant noise grains: a piece of shell, plate or stone hitting something hard."""
    out = [0.0] * round(length * RATE)
    for k, (start, hz, decay, gain) in enumerate(grains):
        noise, band = Noise(seed + k), BandPass(hz, quality)
        first = round(start * RATE)
        for j in range(round(decay * 6.0 * RATE)):
            if first + j >= len(out):
                break
            out[first + j] += gain * band(noise()) * (1.0 - math.exp(-(j / RATE) / 0.0004)) * math.exp(-(j / RATE) / decay)
    return out


def ac5_armor_impact(seconds: float = 0.62) -> list[int]:
    """A 5-inch high-explosive shell on plate: hard crack, a mid-band crump, the plate ringing, then fragments pattering off it."""
    noise, noise_crump = Noise(0xAC5A12), Noise(0xAC5B34)
    crack_hp = HighPass(1800.0)
    crump_lp = (LowPass(700.0), LowPass(700.0))
    plate_modes = ((176.0, 0.70, 0.105), (431.0, 0.55, 0.072), (1018.0, 0.45, 0.050), (2310.0, 0.30, 0.030), (4120.0, 0.20, 0.018))
    fragments = scatter(seconds, debris(0xAC5C56, 26, 0.045, 0.50, 1200.0, 5200.0, (0.006, 0.022), (0.25, 0.9)), 0x100, 1.6)
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x, y = noise(), noise_crump()
        crack = 2.6 * crack_hp(x) * math.exp(-t / 0.0045) * (1.0 - math.exp(-t / 0.0003))
        crump = 6.4 * crump_lp[1](crump_lp[0](y)) * (1.0 - math.exp(-t / 0.002)) * math.exp(-t / 0.065)
        thump = 0.75 * math.sin(TWO_PI * (44.0 + 30.0 * math.exp(-t / 0.03)) * t) * math.exp(-t / 0.085)
        ring = metal_strike(t, plate_modes) * (1.0 - math.exp(-t / 0.0008))
        out.append(crack + crump + thump + 0.9 * ring + 1.6 * fragments[i])
    return finish(out, fade_out=0.07, peak_dbfs=-4.9)


def ac5_terrain_impact(seconds: float = 0.72) -> list[int]:
    """The same shell in canyon ground: a heavy burst that heaves earth, a spit of grit, then debris falling back."""
    noise, noise_heave = Noise(0xAC5D78), Noise(0xAC5E9A)
    heave_lp = (LowPass(240.0), LowPass(240.0))
    burst_bp = BandPass(530.0, 0.9)
    grit_bp = BandPass(2500.0, 1.1)
    falling = scatter(seconds, debris(0xAC5F01, 40, 0.07, 0.62, 600.0, 3200.0, (0.008, 0.026), (0.15, 0.75)), 0x400, 1.2)
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x, y = noise(), noise_heave()
        heave = 10.2 * heave_lp[1](heave_lp[0](y)) * (1.0 - math.exp(-t / 0.003)) * math.exp(-t / 0.11)
        low = 1.0 * math.sin(TWO_PI * (38.0 + 24.0 * math.exp(-t / 0.05)) * t) * math.exp(-t / 0.16)
        spray = 1.7 * burst_bp(x) * (1.0 - math.exp(-t / 0.002)) * math.exp(-t / 0.085) + 1.0 * grit_bp(x) * math.exp(-t / 0.035)
        out.append(heave + low + spray + 1.7 * falling[i])
    return finish(out, fade_out=0.09, peak_dbfs=-7.2)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--voice", choices=sorted(VOICES), default="punch")
    parser.add_argument("--output-dir", type=Path, default=DIRECTORY)
    args = parser.parse_args()
    write_wav(str(args.output_dir), "AC5Fire.wav", ac5_five_inch_fire(args.voice))
    write_wav(str(args.output_dir), "AC5Armor.wav", ac5_armor_impact())
    write_wav(str(args.output_dir), "AC5Terrain.wav", ac5_terrain_impact())


if __name__ == "__main__":
    main()
