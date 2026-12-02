#!/usr/bin/env python3
"""Render the voice-only alternate soundtrack from recordings in Saved/TrumpSoundPack/Sources.

Run with --sources and --output to build in a separate directory. Each output event records the
exact source file, its checksum, the selected passage, placement and any retiming in Manifest.json.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
import wave
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path

import numpy as np
import soundfile as sf

RATE = 48000
OUT_ROOT = Path(__file__).resolve().parents[2] / "Saved" / "TrumpSoundPack"
SOURCES_DIR = OUT_ROOT / "Sources"
WAVES_ROOT = OUT_ROOT / "Waves"

def find_quiet_cut(mono: np.ndarray, sr: int, approx_s: float, window_s: float = 0.18) -> int:
    """Find the lowest-energy 15 ms window near approx_s so phrase cuts never clip a consonant."""
    center = int(round(approx_s * sr))
    half = int(round(window_s * sr))
    lo = max(0, center - half)
    hi = min(len(mono), center + half)
    win = max(16, int(round(0.015 * sr)))
    if hi - lo <= win:
        return min(len(mono), max(0, center))
    sq = np.convolve(mono[lo:hi] ** 2, np.ones(win) / win, mode="valid")
    return lo + int(np.argmin(sq)) + win // 2



@lru_cache(maxsize=96)
def original(path: Path):
    data, sr = sf.read(path, always_2d=True)
    return data.mean(axis=1), sr, hashlib.sha256(path.read_bytes()).hexdigest()


def source_passage(name, start, end, trim_db, smart_end):
    if name != Path(name).name:
        raise ValueError(f"Expected a source recording filename, got {name}")
    recording, sr, digest = original(SOURCES_DIR / name)
    i0 = max(0, round(start * sr))
    i1 = len(recording) if end is None else min(len(recording), round(end * sr))
    if end is not None and smart_end:
        i1 = find_quiet_cut(recording, sr, end)
    if i1 <= i0:
        raise ValueError(f"Empty passage in {name} at {start}..{end}")
    samples = recording[i0:i1]
    if trim_db is not None:
        centered = samples - samples.mean()
        active = np.flatnonzero(np.abs(centered) >= np.max(np.abs(centered)) * 10**(trim_db / 20.))
        if len(active):
            i1 = i0 + min(len(samples), int(active[-1]) + round(.028 * sr))
            i0 += max(0, int(active[0]) - round(.008 * sr))
    return i0, i1, sr, digest


def load_clip(name, start=0., end=None, trim_db=-42., smart_end=False):
    i0, i1, sr, _ = source_passage(name, start, end, trim_db, smart_end)
    recording, _, _ = original(SOURCES_DIR / name)
    sound = recording[i0:i1] - np.mean(recording[i0:i1])
    if sr != RATE:
        count = max(1, round(len(sound) * RATE / sr))
        sound = np.interp(np.linspace(0., len(sound)-1, count), np.arange(len(sound)), sound)
    return fade_ends(sound, .004, .016)

def fade_ends(x: np.ndarray, fade_in_s: float = 0.005, fade_out_s: float = 0.018) -> np.ndarray:
    out = x.copy()
    n = len(out)
    fi = min(n // 3, int(round(fade_in_s * RATE)))
    fo = min(n // 3, int(round(fade_out_s * RATE)))
    if fi > 1:
        out[:fi] *= 0.5 - 0.5 * np.cos(np.linspace(0.0, math.pi, fi))
    if fo > 1:
        out[-fo:] *= 0.5 + 0.5 * np.cos(np.linspace(0.0, math.pi, fo))
    return out


def highpass_voice(x: np.ndarray, cutoff_hz: float = 95.0) -> np.ndarray:
    rc = 1.0 / (2.0 * math.pi * cutoff_hz)
    alpha = rc / (rc + 1.0 / RATE)
    out = np.empty_like(x)
    y = 0.0
    prev = 0.0
    for i, s in enumerate(x):
        y = alpha * (y + s - prev)
        prev = s
        out[i] = y
    return out


def presence_boost(x: np.ndarray, amount: float = 0.32) -> np.ndarray:
    hp = highpass_voice(x, 1400.0)
    alpha = 1.0 - math.exp(-2.0 * math.pi * 4800.0 / RATE)
    band = np.empty_like(hp)
    y = 0.0
    for i, s in enumerate(hp):
        y += alpha * (s - y)
        band[i] = y
    mixed = highpass_voice(x, 90.0) + amount * band
    pk = float(np.max(np.abs(mixed))) + 1e-9
    return np.tanh(1.30 * mixed / pk)


def pitch_shift_resample(x: np.ndarray, semitones: float) -> np.ndarray:
    factor = 2.0 ** (semitones / 12.0)
    new_len = max(1, int(round(len(x) / factor)))
    return fade_ends(np.interp(np.linspace(0, len(x) - 1, new_len), np.arange(len(x)), x), 0.003, 0.012)


def time_stretch_ola(x: np.ndarray, seconds: float) -> np.ndarray:
    """Align overlapping grains from a real voice to change length while retaining its pitch."""
    size = round(seconds * RATE)
    if size == len(x):
        return x.copy()
    width = min(round(.030 * RATE), len(x), size)
    if width < 40 or width == len(x) or width == size:
        return fade_ends(np.interp(np.linspace(0., len(x)-1, size), np.arange(len(x)), x), .003, .008)
    hop = width // 2
    positions = list(range(0, size-width+1, hop))
    if positions[-1] != size-width:
        positions.append(size-width)
    out, weight = np.zeros(size), np.zeros(size)
    window = np.hanning(width)
    for i, at in enumerate(positions):
        source_at = round(at * (len(x)-width) / (size-width))
        gains = window.copy()
        if i == 0:
            gains[:hop] = 1.
        elif i == len(positions)-1:
            gains[-hop:] = 1.
        else:
            # Choose the most phase-aligned candidate within 7 ms of the desired position.
            lo, hi = max(0, source_at-round(.007*RATE)), min(len(x)-width, source_at+round(.007*RATE))
            reference = out[at:at+hop] / np.maximum(weight[at:at+hop], .0001)
            search = x[lo:hi+hop]
            energies = np.convolve(search*search, np.ones(hop), "valid")
            score = np.correlate(search, reference, "valid") / np.sqrt(np.maximum(energies, 1.e-12))
            if np.max(np.abs(reference)) > .001:
                source_at = lo + int(np.argmax(score))
        out[at:at+width] += x[source_at:source_at+width] * gains
        weight[at:at+width] += gains
    return fade_ends(out / np.maximum(weight, .0001), .004, .014)


def fit_pulse_syllable(clip: np.ndarray, seconds: float) -> np.ndarray:
    """Shorten the voiced middle of a recorded bing or bong, retaining its attack, pitch and nasal release."""
    size = round(seconds * RATE)
    removed = len(clip) - size
    if removed <= 0:
        return clip
    width = min(round(.018 * RATE), size // 5)
    first, last = round(size * .27), round(size * .62)
    a = clip[first:last + width]
    b = clip[first + removed:last + width + removed]
    # Splice where the two vowel waveforms already agree, preserving the consonants on either side.
    kernel = np.ones(width)
    energy = np.sqrt(np.maximum(np.convolve(a*a, kernel, "valid") * np.convolve(b*b, kernel, "valid"), 0.))
    match = np.convolve(a*b, kernel, "valid") / np.maximum(energy, 1.e-8)
    at = first + int(np.argmax(match))
    blend = .5 - .5 * np.cos(np.linspace(0., math.pi, width))
    join = clip[at:at+width] * (1.-blend) + clip[at+removed:at+removed+width] * blend
    return np.concatenate((clip[:at], join, clip[at+removed+width:]))


def rms_db(x: np.ndarray) -> float:
    return 10.0 * math.log10(float(np.mean(x ** 2)) + 1e-18)


def master(x: np.ndarray, target_rms_db: float, ceiling_dbfs: float = -1.2, drive: float = 1.22) -> np.ndarray:
    pk = float(np.max(np.abs(x))) + 1e-9
    shaped = np.tanh(drive * x / pk)
    cur_rms = math.sqrt(float(np.mean(shaped ** 2)) + 1e-18)
    want_rms = 10.0 ** (target_rms_db / 20.0)
    scaled = shaped * (want_rms / cur_rms)
    ceiling = 10.0 ** (ceiling_dbfs / 20.0)
    new_pk = float(np.max(np.abs(scaled)))
    if new_pk > ceiling:
        scaled = ceiling * np.tanh(scaled / ceiling)
    return scaled


def place(buf: np.ndarray, clip: np.ndarray, onset_s: float, gain: float = 1.0) -> None:
    i0 = max(0, int(round(onset_s * RATE)))
    if i0 >= len(buf):
        return
    m = min(len(clip), len(buf) - i0)
    buf[i0:i0 + m] += gain * clip[:m]


def save_wav(folder, name, audio, *, sources, manifest, channels=1, loop=False, desc=""):
    """Write one source-traceable voice cue. Every row identifies a real, decoded passage."""
    key = f"{folder}/{name}"
    if not sources or key in manifest:
        raise ValueError(f"Missing sources or duplicate cue: {key}")
    provenance = []
    for source in sources:
        row = dict(source)
        start, stop, sr, digest = source_passage(row["file"], row.get("start_s", 0.), row.get("end_s"),
                                                  row.get("trim_db"), row.get("smart_end", False))
        row.update(start_s=round(start/sr, 6), end_s=round(stop/sr, 6), source_sha256=digest)
        row.setdefault("onset_s", 0.)
        provenance.append(row)
    data = np.asarray(audio, dtype=np.float64)
    if channels == 2 and data.ndim == 1:
        data = np.column_stack((data, data))
    if channels == 1 and data.ndim == 2:
        data = data.mean(axis=1)
    if not len(data) or not np.isfinite(data).all() or np.max(np.abs(data)) >= 1.:
        raise ValueError(f"Invalid samples or clipping in {key}")
    pcm = np.round(data * 32767.).astype("<i2")
    if not pcm.any():
        raise ValueError(f"Inaudible cue: {key}")
    path = WAVES_ROOT / folder / f"{name}.wav"
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as stream:
        stream.setparams((channels, 2, RATE, 0, "NONE", "not compressed"))
        stream.writeframes(pcm.tobytes())
    manifest[key] = {
        "folder": folder, "name": name, "channels": channels, "loop": loop,
        "duration_s": round(len(data)/RATE, 6), "rms_db": round(rms_db(data), 2),
        "peak_dbfs": round(20.*math.log10(float(np.max(np.abs(data)))), 2),
        "description": desc, "sources": provenance,
    }
    return path


@dataclass(frozen=True)
class Cut:
    file: str
    start: float = 0.
    end: float | None = None
    trim_db: float | None = None

    def sound(self):
        return presence_boost(load_clip(self.file, self.start, self.end, self.trim_db), .22)

    def source(self, at=0., **processing):
        return {"file": self.file, "start_s": self.start, "end_s": self.end,
                "trim_db": self.trim_db, "onset_s": round(at, 6), **processing}


BING = Cut("cs_bingbong.mp3", 1.710, 1.940, -38.)
BONG = Cut("cs_bingbong.mp3", .553, .935, -38.)
OOH = Cut("ts_ooh.mp3", 0., None, -40.)
WRONG = Cut("ts_wrong.mp3")
HOLD = Cut("cs_holdit.mp3", .82, 1.40, -42.)


def say(manifest, folder, name, text, *cuts, level=-14., ceiling=-2.6, gap=.055,
        pitch=0., seconds=None, syllable_limit=None, channels=1):
    """Play a complete recording or assemble consecutive excerpts with documented placements."""
    audio, sources = [], []
    cursor = 0
    for i, cut in enumerate(cuts):
        if i:
            pause = np.zeros(round(gap * RATE))
            audio.append(pause)
            cursor += len(pause)
        sound = cut.sound()
        changes = {}
        if pitch:
            sound = pitch_shift_resample(sound, pitch)
            changes["pitch_semitones"] = pitch
        if seconds is not None:
            sound = time_stretch_ola(sound, seconds)
            changes["retimed_s"] = seconds
        if syllable_limit is not None:
            sound = fit_pulse_syllable(sound, syllable_limit)
            changes["voiced_s"] = round(len(sound)/RATE, 6)
        sources.append(cut.source(cursor/RATE, **changes))
        audio.append(sound)
        cursor += len(sound)
    spoken = master(fade_ends(np.concatenate(audio), .002, .014), level, ceiling)
    save_wav(folder, name, spoken, manifest=manifest, sources=sources, channels=channels, desc=text)


def write_lasers(manifest):
    groans = (
        ("raspy ugh", Cut("ts_ugh_ya_ye.mp3", .000, .345)),
        ("rising ooh", OOH),
        ("three rounded oohs", Cut("ra_boo.mp3")),
        ("wavering yah-yeh", Cut("ts_ugh_ya_ye.mp3", .350, 1.045)),
    )
    for name, size, pitch, rotation in (
        ("LaserBurn", 1.510, -.65, 0), ("LaserBurnRight", 1.510, -.35, 2),
        ("ERMediumBurn", 1.220, .50, 1), ("ERMediumBurnRight", 1.220, .80, 3),
    ):
        for i in range(4):
            label, cut = groans[(i+rotation) % 4]
            cue = name if i == 0 else f"{name}_{i+1:02d}"
            say(manifest, "ClassicLaserMix", cue, label, cut, pitch=pitch, seconds=size, level=-16.)
    for folder, name, duration, onsets in (
        ("ClassicAudio2017", "ISMediumPulseFire", .677, (.045, .285, .525)),
        ("LargePulse2017", "ISLargePulseFire", .670, (.030, .190, .350, .510)),
        ("ClassicLaserMix", "PulseFire", .970, (.000, .300, .550, .750)),
        ("LargePulse2017", "ClanLargePulseFire", 1.090, (.050, .270, .460, .630, .780, .910)),
    ):
        buf, sources = np.zeros(round(duration * RATE)), []
        for i, (at, until) in enumerate(zip(onsets, (*onsets[1:], duration))):
            cut = (BING, BONG)[i % 2]
            beat = fit_pulse_syllable(cut.sound(), min(.210, until-at-.014))
            place(buf, master(beat, -15., -3.), at)
            sources.append(cut.source(at, voiced_s=round(len(beat)/RATE, 6)))
        save_wav(folder, name, master(buf, -15.8, -2.8), sources=sources, manifest=manifest,
                 desc="Alternating recorded bing and bong syllables")
        manifest[f"{folder}/{name}"]["pulse_onsets_s"] = list(onsets)


def write_cockpit(manifest):
    cockpit, target, cue = "ClassicCockpit2017", "ClassicTargeting2017", "Reactions"
    for name, text, cuts in (
        ("ReactorOnline", "More energy tonight, I like that", [Cut("ts_more_energy.mp3")]),
        ("SystemsOffline", "Low energy individual", [Cut("ts_low_energy.mp3", 0., 3.04)]),
        ("HeatWarning", "Ooh ooh ooh", [Cut("ra_boo.mp3")]),
        ("HeatCritical", "You know you’re gonna get in trouble now", [Cut("ts_trouble.mp3", .30, 1.96)]),
        ("OverheatVent", "It’s been a total disaster", [Cut("ts_failed.mp3", 3.78, 5.45)]),
        ("OverrideEngaged", "I don’t care; we have to keep it going", [Cut("cs_idontcare.mp3", 0., 1.05), Cut("lib_keep_going.mp3")]),
        ("GaussAmmoLow", "We’re dying; we need money", [Cut("ts_need_money.mp3", 0., .90), Cut("ts_need_money.mp3", 2.72)]),
        ("GaussAmmoEmpty", "All talk, no action", [Cut("ts_all_talk.mp3", 2.18)]),
    ):
        say(manifest, cockpit, name, text, *cuts, level=-12.)
    say(manifest, target, "TargetAcquired", "Be quiet and just hit him", Cut("cs_hitthem.mp3", 0., 1.56), level=-12.)
    say(manifest, target, "NewTargetAcquired", "Excuse me; they’re losers", Cut("ts_excuse_me.mp3"), Cut("ts_losers.mp3"), level=-12.)
    ping = Cut("ra_bing.mp3", .12, .48, -38.)
    sound = fit_pulse_syllable(ping.sound(), .230)
    buf = np.zeros(round(.420 * RATE))
    place(buf, sound, .012)
    save_wav(target, "MissileAcquiring", master(buf, -12.6, -2.), sources=[ping.source(.012, voiced_s=len(sound)/RATE)],
             desc="One spoken bing per seeker cycle", loop=True, channels=2, manifest=manifest)
    say(manifest, target, "MissileAcquired", "Single spoken bong", BONG, level=-11.8, syllable_limit=.270)
    say(manifest, target, "MissileLost", "Nope", Cut("cs_nope.wav"), level=-12., channels=2)
    for name, cut, line in (
        ("PPCTooClose", WRONG, "Wrong"), ("LRMSalvo", Cut("cs_gethimout.mp3"), "Get him out of here"),
        ("ArmedArmLost", Cut("ts_fired.mp3"), "You’re fired"),
        ("WaterEntry", Cut("quote_water_entry.wav"), "From the standpoint of water"),
        ("Overweight", Cut("quote_overweight.wav"), "I have concepts of a plan"),
        ("OverrideDamage", Cut("quote_override_damage.wav"), "I don’t take responsibility at all"),
        ("Preview", Cut("quote_preview.wav"), "I have the best words"),
    ):
        say(manifest, cue, name, line, cut, level=-14.7)
    say(manifest, cue, "AC5Fire", "China", Cut("ts_chyna.mp3", .031, .523, -38.), pitch=.2, level=-14.8)
    say(manifest, cue, "AC5LastRound", "Drawn-out China", Cut("ts_chyyna.mp3", .035, .780, -38.), pitch=-1.2, level=-14.8)
def write_actions(manifest):
    folder = "ClassicAudio2017"
    say(manifest, folder, "ISPPCFire", "Spoken plane and pew imitation", Cut("ra_plane.mp3"), level=-16.3)
    say(manifest, folder, "ISPPCArmor", "Low bong on armor", BONG, pitch=-1.9, syllable_limit=.280, level=-19.)
    say(manifest, folder, "ISPPCTerrain", "Rising ooh on rock", OOH, pitch=.7, syllable_limit=.295, level=-20.)
    for stem, pitch, discharge, text in (
        ("ISGauss", -.6, Cut("ts_yuge.mp3"), "Yuge"),
        ("ClanGauss", .5, Cut("ts_big_league.mp3"), "Big league"),
    ):
        say(manifest, folder, stem+"Charge", "Wait a minute, hold it", Cut("cs_holdit.mp3", 0., 1.42),
            seconds=.750, pitch=pitch, level=-16.4)
        buf, sources = np.zeros(round(2.*RATE)), []
        for at, cut, max_time in ((.070, HOLD, .64), (.945, Cut("ts_believe_me.mp3"), .94)):
            word = pitch_shift_resample(cut.sound(), pitch)
            if len(word) > round(max_time*RATE):
                word = time_stretch_ola(word, max_time)
            place(buf, word, at)
            sources.append(cut.source(at, pitch_semitones=pitch, voiced_s=round(len(word)/RATE, 6)))
        save_wav(folder, stem+"Hold", master(buf, -16.2, -3.), loop=True, sources=sources,
                 desc="Hold it, believe me", manifest=manifest)
        say(manifest, folder, stem+"Fire", text, discharge, pitch=pitch, level=-15.2)
        say(manifest, folder, stem+"Fizzle", "Wrong", WRONG, pitch=pitch-.7, level=-16.8)
        hit = OOH if stem == "ISGauss" else Cut("cs_hitthem.mp3", 2.40)
        say(manifest, folder, stem+"Armor", "Ooh" if stem == "ISGauss" else "Just hit him", hit, pitch=pitch, level=-18.9)
        say(manifest, folder, stem+"Terrain", "Bong", BONG, syllable_limit=.290, pitch=pitch-1., level=-19.8)
    say(manifest, folder, "ClanMGFire", "Bing", BING, pitch=1., syllable_limit=.106, level=-17.1)
    say(manifest, folder, "ClanLRMLaunch", "One short Trump syllable per tube", Cut("cs_trumpx3.mp3", .53, .77, -38.),
        syllable_limit=.098, level=-19.2)
    say(manifest, folder, "ISSRMLaunch", "Spoken bing at the tube", Cut("cs_bingbong.mp3", 1.51, 1.72, -38.),
        syllable_limit=.130, level=-18.5)
    for stem, pitch in (("ClanLRM", -.8), ("ISSRM", 1.0)):
        say(manifest, folder, stem+"Armor", "Ooh", OOH, pitch=pitch, syllable_limit=.155, level=-21.2)
        say(manifest, folder, stem+"Terrain", "Bing", BING, pitch=pitch-.5, syllable_limit=.139, level=-21.8)
    say(manifest, folder, "JetIgnition", "Ten feet higher", Cut("ts_ten_feet_higher.mp3", 1.64, 2.92), level=-12.9)
    say(manifest, folder, "PowerUp", "Let’s go and do it", Cut("cs_letsdoit.mp3"), seconds=1.28, level=-12.)
    say(manifest, folder, "VictorPowerUp", "We’re going to do a fantastic job", Cut("lib_fantastic_job.mp3"), seconds=1.32, level=-12.)
    say(manifest, folder, "PowerDown", "Bye bye", Cut("ts_bye_bye.mp3"), level=-12.)
    say(manifest, folder, "VictorPowerDown", "Get out, out, out", Cut("ts_out_out_out.mp3", 0., 1.30), level=-12.)
    say(manifest, folder, "CoolantCockpit", "So amazing", Cut("lib_so_amazing.mp3"), level=-12.9)
    say(manifest, folder, "UAVLaunch", "I’ve been watching you", Cut("cs_watching_you.mp3"), level=-12.9)


def write_october_weapons(manifest):
    folder = "OctoberWeapons"
    # At ten rounds per second the initial consonant and a short vowel carry the rhythm.
    for name, cut, pitch, length in (
        ("Rotary2", BING, 2.4, .075), ("Rotary5", BONG, -2.7, .091),
        ("LightMG", Cut("ts_ugh_ya_ye.mp3", .35, .51), 3., .062),
        ("HeavyMG", Cut("ts_ugh_ya_ye.mp3", .025, .25), -3.5, .085),
        ("ArmorTap", OOH, -1.8, .13), ("GroundTap", BONG, -.5, .10),
    ):
        say(manifest, folder, name, name, cut, pitch=pitch, syllable_limit=length,
            level=-21. if name.endswith("Tap") else -17.5)
    for name, text, file, length in (
        ("LB2", "Nope", "cs_nope.wav", .28), ("LB5", "Wrong", "ts_wrong.mp3", .46),
        ("LB10", "Large", "lib_large.mp3", .62), ("LB20", "Yuge", "ts_yuge.mp3", .64),
        ("ArtemisLRM", "Get him out of here", "cs_gethimout.mp3", 1.05),
        ("ArtemisSRM", "Out, out, out", "ts_out_out_out.mp3", .90),
        ("ATM", "Bye bye", "ts_bye_bye.mp3", .68),
        ("MRM", "Unleash", "lib_unleash.mp3", 1.05),
        ("Narc", "I've been watching you", "cs_watching_you.mp3", 1.65),
        ("Tag", "Excuse me", "ts_excuse_me.mp3", .53),
    ):
        cut = Cut(file, end=1.30 if name == "ArtemisSRM" else None, trim_db=-38.)
        say(manifest, folder, name, text, cut, seconds=length, level=-15.)

def write_october_preview():
    parts = []
    for name, count, interval in (("Rotary2", 8, .10), ("Rotary5", 8, .10),
            ("LightMG", 5, .10), ("HeavyMG", 5, .10), ("LB2", 1, 0), ("LB5", 1, 0),
            ("LB10", 1, 0), ("LB20", 1, 0), ("Tag", 1, 0), ("Narc", 1, 0),
            ("ArtemisLRM", 1, 0), ("ArtemisSRM", 1, 0), ("ATM", 1, 0), ("MRM", 1, 0)):
        clip, rate = sf.read(WAVES_ROOT / "OctoberWeapons" / (name + ".wav"))
        assert rate == RATE
        burst = np.zeros(round((count - 1) * interval * RATE) + len(clip))
        for i in range(count):
            place(burst, clip, i * interval)
        parts.extend((burst, np.zeros(round(.18 * RATE))))
    sf.write(OUT_ROOT / "OctoberWeapons-Preview.wav", np.concatenate(parts), RATE, subtype="PCM_16")

def write_showcase(manifest):
    playlist = [
        "Reactions/Preview", "Reactions/AC5Fire", "Reactions/AC5LastRound",
        "ClassicLaserMix/LaserBurn", "ClassicLaserMix/LaserBurn_02", "ClassicLaserMix/LaserBurnRight", "ClassicLaserMix/LaserBurnRight_02",
        "ClassicLaserMix/ERMediumBurn_03", "ClassicLaserMix/ERMediumBurn_04",
        "ClassicAudio2017/ISMediumPulseFire", "ClassicLaserMix/PulseFire",
        "LargePulse2017/ISLargePulseFire", "LargePulse2017/ClanLargePulseFire",
        "ClassicAudio2017/ISPPCFire", "Reactions/PPCTooClose", "ClassicAudio2017/ISPPCArmor",
        "ClassicAudio2017/ISGaussCharge", "ClassicAudio2017/ISGaussFire", "ClassicAudio2017/ClanGaussFire",
        "Reactions/ArmedArmLost", "ClassicAudio2017/ClanMGFire", "ClassicTargeting2017/MissileAcquired", "Reactions/LRMSalvo",
        "ClassicAudio2017/ReactorIdle", "ClassicAudio2017/TorsoYaw",
        "ClassicAudio2017/StepGround1", "ClassicAudio2017/StepRock2", "ClassicAudio2017/StepSand3", "ClassicAudio2017/StepWater4",
        "ClassicAudio2017/JetIgnition", "ClassicAudio2017/JetBurn", "ClassicAudio2017/JetCutoff",
        "ClassicAudio2017/CanyonGust1", "ClassicAudio2017/CanyonRiver", "Reactions/WaterEntry", "Reactions/Overweight",
        "ClassicCockpit2017/OverrideEngaged", "Reactions/OverrideDamage", "ClassicCockpit2017/HeatCritical",
    ]
    def read(key):
        if key not in manifest:
            raise ValueError(f"Missing showcase cue: {key}")
        audio, rate = sf.read(WAVES_ROOT / (key+".wav"), always_2d=True)
        if rate != RATE:
            raise ValueError(f"Bad rate in {key}")
        return audio.mean(axis=1)
    reel = []
    for key in playlist:
        audio = read(key)
        if key == "Reactions/LRMSalvo":
            tube = read("ClassicAudio2017/ClanLRMLaunch")
            take = np.zeros(max(len(audio), round(.95*RATE)+len(tube)))
            for i in range(20):
                place(take, tube, i*.05, .36)
            place(take, audio, 0.)
            audio = take
        elif key == "ClassicAudio2017/ClanMGFire":
            take = np.zeros(round(.5*RATE)+len(audio))
            for i in range(6):
                place(take, audio, i*.1, .9)
            audio = take
        elif manifest[key]["loop"] or "/Canyon" in key:
            audio = fade_ends(audio[:round(1.65*RATE)], .015, .060)
        reel.extend((master(audio, -15., -2.), np.zeros(round(.20*RATE))))
    with wave.open(str(OUT_ROOT/"TrumpPack_Showcase.wav"), "wb") as out:
        out.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        out.writeframes(np.round(np.concatenate(reel)*32767.).astype("<i2").tobytes())


def main():
    global OUT_ROOT, SOURCES_DIR, WAVES_ROOT
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sources", type=Path, default=SOURCES_DIR)
    parser.add_argument("--output", type=Path, default=OUT_ROOT)
    parser.add_argument("--october-only", action="store_true", help="Render just the new arsenal and its listening preview")
    args = parser.parse_args()
    OUT_ROOT, SOURCES_DIR = args.output.resolve(), args.sources.resolve()
    WAVES_ROOT = OUT_ROOT/"Waves"
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    from trump_environment import write_environment
    manifest = {}
    write_october_weapons(manifest)
    write_october_preview()
    if args.october_only:
        (OUT_ROOT/"OctoberVoices.json").write_text(json.dumps(manifest, indent=2)+"\n")
        return
    write_lasers(manifest)
    write_cockpit(manifest)
    write_actions(manifest)
    write_environment(manifest)
    write_showcase(manifest)
    (OUT_ROOT/"Manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False)+"\n", encoding="utf-8")
    print(f"Rendered {len(manifest)} voice cues and TrumpPack_Showcase.wav in {OUT_ROOT}")


if __name__ == "__main__":
    # The environment module imports the same configured source/output globals when invoked as a script.
    sys.modules["trump_sound_pack"] = sys.modules[__name__]
    main()
