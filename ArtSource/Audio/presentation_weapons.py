#!/usr/bin/env python3
"""Generate the original synthetic voices of the Inner Sphere PPC, medium pulse laser and Gauss rifle.

Deterministic and standard library only, like generate.py and gauss_audio.py beside it. Writes mono 48 kHz PCM16 WAVs:

    python3 ArtSource/Audio/presentation_weapons.py [--output DIRECTORY] [VOICE ...]

PPCFire, PPCArmor and PPCTerrain are the particle cannon: a capacitor bank dumping through the barrel as a hard arc crack and
a falling electrical rip, a weighty thoom, crackling arcs and a plasma hum, and the same arcs spent on plate and on soil. ISPulseFire is the medium pulse laser's 0.60 s beam: three
pitched wubs, one per pulse. GaussFire, GaussArmor and GaussTerrain are the rifle's heavier shot, plate strike and ground
strike; GaussCharge, GaussHold and GaussFizzle stay with gauss_audio.py, which no longer writes the shot, and generate.py
no longer writes the Gauss strikes.

Each voice is levelled so that its loudest 400 ms (K-weighted, BS.1770 momentary) matches the voice it replaces, so the
weapon definitions' volumes still hold: ISPulseFire against PulseFire, PPCArmor and PPCTerrain against the Gauss strikes
the PPC borrowed, and the Gauss shot and strikes 1.5 dB above their old selves. PPCFire is the exception: its first form was
levelled to the laser it replaced and read as a quiet "pew" (a falling sine sweep with a soft front edge), so it is now a noise
discharge with a hard front edge and about 2 dB above the Gauss shot (K-weighted, 400 ms), as a 10-damage, 7-heat alpha weapon.
"""

import argparse
import math
import os
import struct
import wave

from generate import BandPass, HighPass, LowPass, Noise, RATE, TWO_PI, emitter_reflections, finish, metal_strike

OUT_DIR = os.path.dirname(os.path.abspath(__file__))

BEAM_SECONDS = 0.60  # MediumPulseLaser duration in the 2017 Weapons.xml, and the length of ISPulseFire.
WUB_ONSETS = (0.045, 0.285, 0.525)
WUB_HZ = (164.81, 196.00, 246.94)  # E3, G3, B3: they rise with the pulses, over the 82.4 Hz E2 the client's pulse buzzes on.


class Crackle:
    """Sparse random pops, as arcs jump: about `rate` a second, each decaying over `tau` seconds."""

    def __init__(self, noise, rate, tau):
        self.noise, self.p, self.decay, self.level = noise, rate / RATE, math.exp(-1.0 / (tau * RATE)), 0.0

    def __call__(self, rate_scale=1.0):
        self.level *= self.decay
        u = 0.5 + 0.5 * self.noise()
        if u < self.p * rate_scale:
            self.level = (0.4 + 0.6 * (u / (self.p * rate_scale))) * (1.0 if self.noise() > 0.0 else -1.0)
        return self.level


class Rip:
    """State-variable band-pass whose centre moves every sample. Noise through it falls like an electrical rip, with none of the
    pure tone a swept sine has."""

    def __init__(self, quality):
        self.low = self.band = 0.0
        self.damping = 1.0 / quality

    def __call__(self, x, hz):
        f = 2.0 * math.sin(math.pi * min(hz, 0.45 * RATE) / RATE)
        self.low += f * self.band
        high = x - self.low - self.damping * self.band
        self.band += f * high
        return self.band


def squash(samples, drive):
    """Soft-limit the sum so that its crest comes down: a loud, dense burst is then as loud as its peak allows."""
    peak = max(abs(s) for s in samples)
    return [math.tanh(drive * s / peak) for s in samples]


def write_wav(directory, name, samples):
    path = os.path.join(directory, name)
    with wave.open(path, "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(RATE)
        wav.writeframes(struct.pack("<%dh" % len(samples), *samples))
    peak = max(abs(s) for s in samples)
    print("%s: %.3f s, %d samples, peak %d (%.2f dBFS)"
          % (name, len(samples) / RATE, len(samples), peak, 20.0 * math.log10(peak / 32768.0)))


def pulse_fire():
    """Three wubs, one per pulse: each arrives as a pitch zip that settles onto its note while a formant opens and
    closes over it, and the beam cuts at 0.60 s as the third is still opening."""
    noise = Noise(0x9E70B1)
    click = BandPass(2900.0, 1.1)
    out = [0.0] * round(BEAM_SECONDS * RATE)
    for onset, hz in zip(WUB_ONSETS, WUB_HZ):
        phase = detune = 0.0
        first = round(onset * RATE)
        for j in range(len(out) - first):
            age = j / RATE
            # Integrated pitch: a quick fall from a fifth above, then a slow sag.
            f = hz * (1.0 + 0.5 * math.exp(-age / 0.016) - 0.04 * min(age, 0.2) / 0.2)
            phase += TWO_PI * f / RATE
            detune += TWO_PI * f * 1.006 / RATE
            cutoff = 380.0 + 2200.0 * (age / 0.040) * math.exp(1.0 - age / 0.040)
            tone = 0.0
            for k in range(1, 9):
                tone += math.sin(k * phase) / k / (1.0 + (k * f / cutoff) ** 3)
            body = tone + 0.55 * math.sin(0.5 * phase) + 0.30 * (math.sin(detune) + 0.5 * math.sin(2.0 * detune))
            bite = 0.30 * click(noise()) * math.exp(-age / 0.007)
            out[first + j] += (body * (1.0 - math.exp(-age / 0.005)) * math.exp(-age / 0.085)) + bite
    casing = emitter_reflections(out, ((0.0036, 0.12), (0.0087, -0.07)))
    return finish(casing, fade_out=0.015, peak_dbfs=-10.8)


def ppc_fire(seconds=1.60):
    """The capacitor bank dumps through the barrel: a hard crack as the arc closes, a falling electrical rip, a weighty thoom,
    crackling discharge across the coils, the emitter ringing, and a plasma hum with a breath of air as it dissipates."""
    noise, noise_rip, noise_body = Noise(0x90C001), Noise(0x90C0AA), Noise(0x90C0BB)
    spark = Crackle(Noise(0x90C002), 190.0, 0.0022)
    crack_hp = HighPass(2500.0)
    rip = Rip(1.7)
    body = (LowPass(230.0), LowPass(230.0))
    air = BandPass(700.0, 0.8)
    arc_air = BandPass(2300.0, 0.9)
    pop_air = BandPass(3100.0, 1.0)
    # Gain that brings white noise through the two body low-passes back to unit RMS.
    calibration = Noise(0x1234567)
    first, second = LowPass(230.0), LowPass(230.0)
    body_gain = 1.0 / math.sqrt(sum(second(first(calibration())) ** 2 for _ in range(24000)) / 24000)
    boom = hum = 0.0
    modes = ((181.0, 0.50, 0.23), (413.0, 0.38, 0.15), (922.0, 0.26, 0.095), (1743.0, 0.17, 0.06))
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x, xr, xb = noise(), noise_rip(), noise_body()
        click = (1.0 - t / 0.0018) * math.exp(-t / 0.0014) if t < 0.004 else 0.0
        crack = (1.9 * click + 2.2 * crack_hp(x) * math.exp(-t / 0.0065)) * (1.0 - math.exp(-t / 0.0003))
        rip_hz = 700.0 + 4500.0 * math.exp(-t / 0.05)
        zap = 3.9 * rip(xr, rip_hz) * (1.0 - math.exp(-t / 0.002)) * math.exp(-t / 0.11)
        boom += TWO_PI * (34.0 + 62.0 * math.exp(-t / 0.075)) / RATE
        thump = (math.sin(boom) + 0.35 * math.sin(2.0 * boom)) * math.exp(-t / 0.30) * (1.0 - math.exp(-t / 0.006))
        thoom = 0.55 * body_gain * body[1](body[0](xb)) * (1.0 - math.exp(-t / 0.004)) * math.exp(-t / 0.13)
        arcs = pop_air(spark(1.0 + 1.4 * math.exp(-t / 0.25))) * 3.4 + arc_air(x) * 0.7 * (0.4 + 0.6 * abs(spark.level))
        arcs *= math.exp(-t / 0.42) * (1.0 - math.exp(-t / 0.002))
        ring = metal_strike(t, modes) * (1.0 - math.exp(-t / 0.002))
        hum += TWO_PI * 120.0 / RATE
        plasma = (math.sin(hum) + 0.55 * math.sin(1.5 * hum + 0.4) + 0.38 * math.sin(2.0 * hum) + 0.2 * math.sin(3.0 * hum)) \
            * math.exp(-t / 0.55) * (1.0 - math.exp(-t / 0.05))
        breath = air(x) * math.exp(-t / 0.45) * (1.0 - math.exp(-t / 0.03))
        out.append(1.7 * crack + zap + 0.42 * thump + thoom + 0.95 * arcs + 0.6 * ring + 0.5 * plasma + 1.15 * breath)
    casing = emitter_reflections(squash(out, 1.7), ((0.0041, 0.16), (0.0102, -0.09), (0.047, 0.10), (0.121, 0.06)))
    return finish(casing, fade_out=0.25, peak_dbfs=-6.4)


def ppc_impact(armor):
    """The cannon's arc spent on a target: on plate it splashes and crawls across the metal; in soil it throws a column of
    scorched dirt that falls back as glassy grit."""
    seconds = 1.0 if armor else 1.25
    noise = Noise(0x90C101 + armor)
    spark = Crackle(Noise(0x90C103 + armor), 170.0 if armor else 95.0, 0.0025)
    pop_air = BandPass(2800.0 if armor else 1900.0, 1.0)
    dust = BandPass(1500.0, 0.6)
    sizzle = BandPass(4100.0, 0.9)
    plate = ((296.0, 0.45, 0.19), (671.0, 0.50, 0.14), (1488.0, 0.36, 0.10), (2310.0, 0.24, 0.06), (3390.0, 0.14, 0.04))
    soil = LowPass(260.0)
    thump = hum = crater = 0.0
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        thump += TWO_PI * ((66.0 if armor else 42.0) + 70.0 * math.exp(-t / 0.045)) / RATE
        low = math.sin(thump) * math.exp(-t / (0.12 if armor else 0.30)) * (1.0 - math.exp(-t / 0.006))
        x = noise()
        pops = pop_air(spark(1.0 + 1.5 * math.exp(-t / 0.15))) * 3.0 * (1.0 - math.exp(-t / 0.002))
        if armor:
            pops *= math.exp(-t / 0.20)
            ring = metal_strike(t, plate) * (1.0 - math.exp(-t / 0.0025))
            hum += TWO_PI * (100.0 - 24.0 * min(t / 0.5, 1.0)) / RATE
            buzz = (math.sin(hum) + 0.5 * math.sin(2.0 * hum)) * math.exp(-t / 0.16) * (1.0 - math.exp(-t / 0.01))
            crawl = sizzle(x) * math.exp(-t / 0.20) * (0.35 + 0.65 * abs(spark.level))
            out.append(0.95 * low + 0.95 * ring + 1.35 * pops + 0.55 * buzz + 1.3 * crawl)
        else:
            pops *= math.exp(-t / 0.45) * 0.55
            crater += (1.0 - math.exp(-TWO_PI * (160.0 + 1800.0 * math.exp(-t / 0.11)) / RATE)) * (x - crater)
            column = crater * math.exp(-t / 0.32) * 2.2 * (1.0 - math.exp(-t / 0.004))
            fall = dust(x) * (1.0 - math.exp(-t / 0.06)) * math.exp(-t / 0.40) * 0.75
            glass = sizzle(spark.level) * 1.8 * math.exp(-t / 0.5) * (1.0 - math.exp(-t / 0.05))
            rumble = soil(x) * math.exp(-t / 0.55) * 2.0
            out.append(1.20 * low + column + fall + 1.3 * pops + glass + 0.8 * rumble)
    return finish(squash(out, 2.2 if armor else 2.0), fade_out=0.20, peak_dbfs=-12.8 if armor else -13.3)


def gauss_fire(seconds=1.50):
    """A heavier shot: the bank dumps with a falling zip, the slug cracks away and whistles off, the mount takes a kick
    that shakes the cockpit, and the rail rings on like a struck girder over the air the slug displaced."""
    noise = Noise(0x6A057)
    crack = HighPass(1800.0)
    slap = HighPass(1200.0)
    bark = BandPass(760.0, 0.9)
    body = LowPass(2400.0)
    rush = HighPass(300.0)
    zip_phase = kick_phase = shove_phase = whistle = 0.0
    rail = ((143.0, 0.45, 0.62), (266.0, 0.40, 0.45), (523.0, 0.50, 0.30), (1318.0, 0.32, 0.16),
            (2147.0, 0.22, 0.09), (3410.0, 0.12, 0.05))
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x = noise()
        late = max(0.0, t - 0.011)
        echo = max(0.0, t - 0.210)
        report = crack(x) * math.exp(-t / 0.006) + (0.35 * slap(x) * math.exp(-late / 0.010) if t >= 0.011 else 0.0)
        report += 0.22 * slap(x) * math.exp(-echo / 0.035) if t >= 0.210 else 0.0

        zip_phase += TWO_PI * (180.0 + 1140.0 * math.exp(-t / 0.035)) / RATE
        dump = (math.sin(zip_phase) + 0.4 * math.sin(2.0 * zip_phase)) * math.exp(-t / 0.070)

        kick_phase += TWO_PI * (38.0 + 110.0 * math.exp(-t / 0.045)) / RATE
        kick = math.sin(kick_phase) * math.exp(-t / 0.34) + 0.25 * math.sin(TWO_PI * 29.0 * t) * math.exp(-t / 0.50)
        shove_phase += TWO_PI * (78.0 + 40.0 * math.exp(-t / 0.06)) / RATE
        shove = math.tanh(2.0 * math.sin(shove_phase)) * math.exp(-t / 0.22)

        attack = 1.0 - math.exp(-t / 0.002)
        ring = attack * sum(level * math.sin(TWO_PI * hz * t) * math.exp(-t / decay) for hz, level, decay in rail)
        whistle += TWO_PI * (650.0 + 3550.0 * math.exp(-t / 0.12)) / RATE
        flyby = math.sin(whistle) * math.exp(-t / 0.30) * (1.0 - math.exp(-t / 0.010))

        swell = (t / 0.020) * math.exp(1.0 - t / 0.020) if t < 0.020 else math.exp(-(t - 0.020) / 0.350)
        wake = rush(body(x)) * swell
        punch = bark(x) * math.exp(-t / 0.040) * (1.0 - math.exp(-t / 0.002))
        out.append(2.8 * report + 1.6 * punch + 0.55 * dump + 1.3 * kick + 0.60 * shove + 0.60 * ring + 0.14 * flyby + 0.80 * wake)
    return finish(out, fade_out=0.30, peak_dbfs=-5.0)


def gauss_impact(armor):
    """A slug arriving at that speed: on plate a deep dent and a girder's ring, torn fasteners and a groan of buckling
    metal; in ground a slam, a heave of earth and a long fall of debris over a rumble."""
    seconds = 1.30 if armor else 1.60
    noise = Noise(0x67A3 + 117 * armor)
    ticks = Crackle(Noise(0x67A5 + armor), 90.0 if armor else 230.0, 0.0018)
    ping = BandPass(2400.0, 1.2)
    grit_a, grit_b = BandPass(1300.0, 0.9), BandPass(3200.0, 1.2)
    snap = HighPass(2200.0)
    dust = BandPass(1900.0, 0.6)
    rumble = LowPass(220.0 if armor else 130.0)
    plate = ((187.0, 0.80, 0.34), (412.0, 0.60, 0.22), (417.0, 0.40, 0.20), (766.0, 0.50, 0.15), (1330.0, 0.35, 0.09),
             (2190.0, 0.20, 0.05))
    slam = groan = heave = 0.0
    out = []
    for i in range(round(seconds * RATE)):
        t = i / RATE
        x = noise()
        slam += TWO_PI * ((52.0 if armor else 34.0) + 60.0 * math.exp(-t / 0.035)) / RATE
        low = math.sin(slam) * math.exp(-t / (0.26 if armor else 0.45)) * (1.0 - math.exp(-t / 0.006))
        if armor:
            ring = metal_strike(t, plate) * (1.0 - math.exp(-t / 0.002))
            groan += TWO_PI * (310.0 - 170.0 * min(t / 0.5, 1.0)) / RATE
            buckle = math.sin(groan + 1.6 * math.sin(0.5 * groan)) * math.exp(-t / 0.35) * (1.0 - math.exp(-t / 0.02))
            fasteners = ping(ticks()) * 1.6 * math.exp(-t / 0.20)
            hit = snap(x) * math.exp(-t / 0.004) * 1.2
            out.append(1.5 * low + 0.85 * ring + 0.30 * buckle + 1.25 * fasteners + 1.4 * hit + rumble(x) * math.exp(-t / 0.5) * 1.8)
        else:
            heave += (1.0 - math.exp(-TWO_PI * (170.0 + 1800.0 * math.exp(-t / 0.12)) / RATE)) * (x - heave)
            column = heave * math.exp(-t / 0.30) * 2.2
            rain = (grit_a(ticks(1.0 - 0.7 * t / seconds)) + grit_b(ticks())) * 1.4 * (1.0 - math.exp(-t / 0.06))
            hiss = dust(x) * (1.0 - math.exp(-t / 0.05)) * math.exp(-t / 0.45) * 0.9
            out.append(1.7 * low + 1.25 * column + 1.3 * rain + hiss + rumble(x) * math.exp(-t / 0.7) * 2.2)
    return finish(squash(out, 1.5 if armor else 2.2), fade_out=0.25, peak_dbfs=-12.8 if armor else -11.4)


VOICES = (("PPCFire.wav", ppc_fire, ()), ("PPCArmor.wav", ppc_impact, (True,)), ("PPCTerrain.wav", ppc_impact, (False,)),
          ("ISPulseFire.wav", pulse_fire, ()), ("GaussFire.wav", gauss_fire, ()),
          ("GaussArmor.wav", gauss_impact, (True,)), ("GaussTerrain.wav", gauss_impact, (False,)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Render the Switchyard PPC, medium pulse and Gauss presentation voices.")
    parser.add_argument("--output", default=OUT_DIR, help="directory for the WAVs (default: beside this script)")
    parser.add_argument("only", nargs="*", help="voice names to render (default: all)")
    args = parser.parse_args()
    for name, make, arguments in VOICES:
        if not args.only or name[:-4] in args.only:
            write_wav(args.output, name, make(*arguments))
