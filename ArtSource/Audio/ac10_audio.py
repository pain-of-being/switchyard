#!/usr/bin/env python3
"""Synthesize the AC/10: a weightier, slower cannon than the AC/5, its last round, and its shell on plate and on ground.

Deterministic and standard library only, like ac5_audio.py, whose primitives it uses. Writes mono 48 kHz PCM16 WAVs:

    python3 ArtSource/Audio/ac10_audio.py [--output-dir ArtSource/Audio]

AC10Fire is the report and the full loading cycle, inside the gun's 2.375 s installed recycle (2.5 s less 5% fast fire):
a broader bore crack, a two-port muzzle brake, a deeper gas body and chest, lower and longer barrel modes, then recoil, the
breech opening, the case ringing clear, a powered rammer driving the next round home and the breech locking, under a long
canyon tail. AC10LastRound is the same report when the bin runs dry: the breech opens and stays open on an empty tray, so
there is no rammer, and the gun rings out longer. AC10Armor is a heavier plate strike than the AC/5's, lower and longer
ringing, with a spall crunch; AC10Terrain heaves more earth, lower, with clods and stones falling back.

Each voice is levelled by its loudest 400 ms (K-weighted, BS.1770 momentary) 1 dB above the AC/5 voice it sits beside, under a
-1 dBFS ceiling (loudness.py).
"""

import argparse
import math
from pathlib import Path

from ac5_audio import debris, scatter, unit_scale
from generate import BandPass, HighPass, LowPass, Noise, RATE, TWO_PI, emitter_reflections, metal_strike
from loudness import level, reference
from presentation_weapons import write_wav

DIRECTORY = Path(__file__).resolve().parent
CYCLE = 2.5 * 0.95          # the installed recycle the report and its loading must fit inside
HEAVIER_DB = 1.0            # each AC/10 voice against its AC/5 counterpart


def ac10_fire(last_round=False, seconds=2.30):
    """The report and, unless the bin is empty, the loading cycle."""
    noise, noise_tail, noise_report, noise_brake = Noise(0xAC10F1), Noise(0x10CA9E), Noise(0xB10A5E), Noise(0xC0FF10)
    crack_hp = HighPass(1150.0)
    slap_bp = BandPass(920.0, 0.85)
    bark_low, bark_mid, bark_high = BandPass(168.0, 0.70), BandPass(430.0, 0.75), BandPass(980.0, 0.80)
    report_bp = BandPass(1750.0, 0.55)
    brake_lp = (LowPass(3000.0), LowPass(3000.0))
    body_lp = (LowPass(420.0), LowPass(420.0))
    whump_lp = (LowPass(140.0), LowPass(140.0))
    blast_roar, canyon_rumble = LowPass(2200.0), LowPass(160.0)
    breech_air, hiss_bp = BandPass(1550.0, 1.15), BandPass(2650.0, 0.90)
    motor_bp, chain_bp = BandPass(310.0, 2.2), BandPass(2300.0, 1.4)
    brake_gain, body_gain, whump_gain = unit_scale(3000.0), unit_scale(420.0), unit_scale(140.0)

    # A longer, thicker tube and a heavier cradle ring lower and longer than the AC/5's.
    tube_modes = ((97.0, 0.58, 0.30), (204.0, 0.50, 0.22), (386.0, 0.38, 0.15), (688.0, 0.26, 0.10), (1146.0, 0.17, 0.062),
                  (1790.0, 0.10, 0.040))
    casing_modes = ((452.0, 0.40, 0.11), (861.0, 0.46, 0.085), (1407.0, 0.30, 0.060), (2116.0, 0.20, 0.040))
    breech_open_modes = ((152.0, 0.60, 0.050), (566.0, 0.40, 0.030), (1310.0, 0.30, 0.016))
    seat_modes = ((118.0, 0.65, 0.060), (338.0, 0.45, 0.035), (905.0, 0.25, 0.018))
    breech_lock_modes = ((131.0, 0.55, 0.055), (472.0, 0.36, 0.026), (1105.0, 0.25, 0.014))
    held_open_modes = ((211.0, 0.42, 0.090), (733.0, 0.30, 0.045), (1688.0, 0.20, 0.022), (2950.0, 0.12, 0.012))
    tray_modes = ((1240.0, 0.30, 0.030), (2480.0, 0.20, 0.018))
    links = debris(0xC4A1A, 16, 0.0, 0.30, 1900.0, 3600.0, (0.004, 0.010), (0.30, 0.55))

    bubble_phase = punch_phase = sub_phase = motor_phase = 0.0
    air_lp_state = 0.0
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x, xt, xr, xb = noise(), noise_tail(), noise_report(), noise_brake()

        # 1. The bore crack, broader than the AC/5's, and its ground slap
        n_wave = (1.0 - t / 0.0030) * math.exp(-t / 0.0024) if t < 0.008 else 0.0
        crack = (2.3 * n_wave + 2.0 * crack_hp(x) * math.exp(-t / 0.0105)) * (1.0 - math.exp(-t / 0.00045))
        ground_slap = 0.0
        if t >= 0.016:
            tg = t - 0.016
            ground_slap = 1.25 * slap_bp(x) * (1.0 - math.exp(-tg / 0.0015)) * math.exp(-tg / 0.024)

        # 2. Propellant report and a two-port brake: chuffs 5 ms and 11 ms behind the crack
        report = 2.35 * report_bp(xr) * (1.0 - math.exp(-t / 0.0010)) * math.exp(-t / 0.034)
        brake = 0.0
        for delay, gain in ((0.0050, 0.95), (0.0110, 0.62)):
            if t >= delay:
                tb = t - delay
                brake += gain * brake_gain * brake_lp[1](brake_lp[0](xb)) * (1.0 - math.exp(-tb / 0.004)) * math.exp(-tb / 0.085)

        # 3. The gas body, its whump and a deeper chest under it
        gas = 0.92 * body_gain * body_lp[1](body_lp[0](x)) * (1.0 - math.exp(-t / 0.0016)) * math.exp(-t / 0.115)
        whump = 0.66 * whump_gain * whump_lp[1](whump_lp[0](xt)) * (1.0 - math.exp(-t / 0.004)) * math.exp(-t / 0.26)
        bubble_phase += TWO_PI * (48.0 + 82.0 * math.exp(-t / 0.060)) / RATE
        bubble = math.tanh(1.8 * (math.sin(bubble_phase) + 0.45 * math.sin(2.0 * bubble_phase + 0.35)))
        bubble *= (1.0 - math.exp(-t / 0.0024)) * math.exp(-t / 0.18)
        punch_phase += TWO_PI * (74.0 + 80.0 * math.exp(-t / 0.042)) / RATE
        chest = math.tanh(2.3 * math.sin(punch_phase)) * (1.0 - math.exp(-t / 0.0020)) * math.exp(-t / 0.12)
        sub_phase += TWO_PI * (41.0 + 14.0 * math.exp(-t / 0.090)) / RATE
        sub = math.sin(sub_phase) * (1.0 - math.exp(-t / 0.007)) * math.exp(-t / 0.30)

        # 4. The bark, lower than the AC/5's, which carries the size of the gun on small speakers
        bark = 0.95 * (2.05 * bark_low(x) + 1.45 * bark_mid(x)) * (1.0 - math.exp(-t / 0.0018)) * math.exp(-t / 0.095)
        bark += 1.05 * bark_high(xr) * (1.0 - math.exp(-t / 0.0015)) * math.exp(-t / 0.058)

        # 5. Barrel and cradle
        tube = metal_strike(t, tube_modes) * (1.0 - math.exp(-t / 0.0025))

        # 6. The canyon tail: air absorbs the top as it travels, the rumble lasts
        cutoff_hz = 200.0 + 2700.0 * math.exp(-t / (0.26 if not last_round else 0.30))
        air_lp_state += (1.0 - math.exp(-TWO_PI * cutoff_hz / RATE)) * (blast_roar(0.62 * x + 0.58 * xt) - air_lp_state)
        hold = 1.25 if last_round else 1.0
        roar_env = (1.0 - math.exp(-t / 0.010)) * (0.74 * math.exp(-t / 0.32) + 0.36 * math.exp(-t / (0.86 * hold)))
        rumble_env = (1.0 - math.exp(-t / 0.030)) * math.exp(-t / (1.00 * hold))
        tail = 1.5 * air_lp_state * roar_env + 1.05 * canyon_rumble(xt) * rumble_env

        # 7. Recoil and counter-recoil, breech open (0.30 s), case out (0.41 s)
        mech = 0.0
        if 0.075 <= t < 0.40:
            tr = t - 0.075
            mech += 0.26 * hiss_bp(xt) * math.sin(math.pi * min(1.0, tr / 0.26)) * math.exp(-tr / 0.16)
        if t >= 0.300:
            tb = t - 0.300
            mech += 0.40 * metal_strike(tb, breech_open_modes) + 0.30 * breech_air(x) * math.exp(-tb / 0.012)
        if t >= 0.410:
            tc = t - 0.410
            mech += 0.24 * metal_strike(tc, casing_modes) * (1.0 - math.exp(-tc / 0.0015))
            if t >= 0.560:     # the heavy case lands once on the deck
                td = t - 0.560
                mech += 0.13 * metal_strike(td, casing_modes[1:]) * (1.0 - math.exp(-td / 0.0015))
        if not last_round:
            # 8. The rammer motor spins up, its chain drives the round home (0.50-0.86 s), the round seats, the breech locks (1.02 s)
            if 0.50 <= t < 0.90:
                tm = t - 0.50
                spin = min(1.0, tm / 0.05) * (1.0 if tm < 0.32 else math.exp(-(tm - 0.32) / 0.025))
                motor_phase += TWO_PI * (88.0 + 46.0 * min(1.0, tm / 0.12)) / RATE
                whir = math.sin(motor_phase) + 0.35 * math.sin(3.0 * motor_phase)
                mech += spin * (0.10 * whir + 0.16 * motor_bp(xt) + 0.10 * chain_bp(x) * (0.5 + 0.5 * math.sin(TWO_PI * 38.0 * tm)))
                for at, hz, decay, gain in links:
                    if 0.0 <= tm - (0.06 + at) < 6 * decay:
                        tk = tm - (0.06 + at)
                        mech += 0.12 * gain * math.sin(TWO_PI * hz * tk) * math.exp(-tk / decay)
            if t >= 0.865:
                ts = t - 0.865
                mech += 0.36 * metal_strike(ts, seat_modes) * (1.0 - math.exp(-ts / 0.001))
            if t >= 1.020:
                tl = t - 1.020
                mech += 0.34 * metal_strike(tl, breech_lock_modes) + 0.20 * breech_air(xt) * math.exp(-tl / 0.009)
        else:
            # 8. Empty: the breech is caught open on its latch and the feed tray clicks over with nothing on it
            if t >= 0.470:
                th = t - 0.470
                mech += 0.36 * metal_strike(th, held_open_modes) * (1.0 - math.exp(-th / 0.0012))
            if t >= 0.640:
                ty = t - 0.640
                mech += 0.18 * metal_strike(ty, tray_modes) * (1.0 - math.exp(-ty / 0.0008))

        out.append(1.55 * crack + 0.9 * ground_slap + report + brake + gas + whump + 0.62 * bubble + 0.70 * chest
                   + 0.17 * sub + bark + 0.50 * tube + 1.15 * tail + 1.2 * mech)

    # Exterior mount and canyon reflections, a little further off than the AC/5's
    return emitter_reflections(out, ((0.0081, 0.22), (0.024, -0.12), (0.094, 0.19), (0.214, 0.12), (0.381, 0.06)))


def ac10_armor(seconds=0.86):
    """A heavier shell on plate: a crack, a deep crump and a spall crunch, then the plate ringing long and low, fragments after."""
    noise, noise_crump, noise_spall = Noise(0xA10A12), Noise(0xA10B34), Noise(0xA10C56)
    crack_hp = HighPass(1500.0)
    crump_lp = (LowPass(560.0), LowPass(560.0))
    spall_bp = BandPass(1650.0, 1.3)
    plate_modes = ((128.0, 0.74, 0.16), (309.0, 0.60, 0.11), (741.0, 0.48, 0.075), (1693.0, 0.32, 0.046), (3046.0, 0.20, 0.026))
    fragments = scatter(seconds, debris(0xA10D78, 20, 0.060, 0.72, 900.0, 4200.0, (0.008, 0.028), (0.30, 0.85)), 0x200, 1.5)
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x, y, z = noise(), noise_crump(), noise_spall()
        crack = 2.3 * crack_hp(x) * math.exp(-t / 0.0060) * (1.0 - math.exp(-t / 0.0004))
        crump = 7.0 * crump_lp[1](crump_lp[0](y)) * (1.0 - math.exp(-t / 0.0025)) * math.exp(-t / 0.090)
        thump = 0.85 * math.sin(TWO_PI * (36.0 + 26.0 * math.exp(-t / 0.04)) * t) * math.exp(-t / 0.11)
        spall = 1.4 * spall_bp(z) * (1.0 - math.exp(-t / 0.002)) * math.exp(-t / 0.032) * (0.6 + 0.4 * math.sin(TWO_PI * 210.0 * t) ** 2)
        ring = metal_strike(t, plate_modes) * (1.0 - math.exp(-t / 0.0010))
        out.append(crack + crump + thump + spall + 1.0 * ring + 1.5 * fragments[i])
    return out


def ac10_terrain(seconds=0.96):
    """The same shell in ground: a deep heave, a spray of soil and grit, then clods and stones falling back."""
    noise, noise_heave, noise_crumble = Noise(0xA10E9A), Noise(0xA10F01), Noise(0xA11023)
    heave_lp = (LowPass(190.0), LowPass(190.0))
    burst_bp, grit_bp, crumble_bp = BandPass(420.0, 0.85), BandPass(2150.0, 1.1), BandPass(980.0, 0.9)
    clods = scatter(seconds, debris(0xA11145, 34, 0.09, 0.86, 380.0, 1600.0, (0.012, 0.036), (0.25, 0.85)), 0x500, 1.0)
    stones = scatter(seconds, debris(0xA11267, 18, 0.15, 0.80, 1500.0, 3600.0, (0.005, 0.014), (0.18, 0.55)), 0x600, 1.8)
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x, y, z = noise(), noise_heave(), noise_crumble()
        heave = 11.0 * heave_lp[1](heave_lp[0](y)) * (1.0 - math.exp(-t / 0.004)) * math.exp(-t / 0.15)
        low = 1.15 * math.sin(TWO_PI * (31.0 + 20.0 * math.exp(-t / 0.06)) * t) * math.exp(-t / 0.21)
        spray = 1.8 * burst_bp(x) * (1.0 - math.exp(-t / 0.0025)) * math.exp(-t / 0.11) + 0.95 * grit_bp(x) * math.exp(-t / 0.050)
        crumble = 0.55 * crumble_bp(z) * (1.0 - math.exp(-t / 0.03)) * math.exp(-t / 0.34)
        out.append(heave + low + spray + crumble + 1.6 * clods[i] + 1.1 * stones[i])
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output-dir', type=Path, default=DIRECTORY)
    args = parser.parse_args()
    fire_target = reference('AC5Fire') + HEAVIER_DB
    voices = (('AC10Fire', ac10_fire(), fire_target, 0.30), ('AC10LastRound', ac10_fire(last_round=True), fire_target, 0.34),
              ('AC10Armor', ac10_armor(), reference('AC5Armor') + HEAVIER_DB, 0.08),
              ('AC10Terrain', ac10_terrain(), reference('AC5Terrain') + HEAVIER_DB, 0.10))
    for name, samples, target, fade in voices:
        write_wav(str(args.output_dir), name + '.wav', level(samples, target, fade_out=fade))
    return voices


if __name__ == '__main__':
    main()
