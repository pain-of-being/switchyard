"""Layer the October 2017 MWO weapon sounds on the authored Dragon Slayer and Clan voices, one emission at a time.

python mix_classic_weapons.py <Game/Sounds.pak> [--legacy-db -4] [--authored DIR] [--output DIR]
Requires NumPy and the 2017 GameData.pak beside Sounds.pak. Writes mono 48 kHz waves and Voices.json to
Saved/ClassicWeapons2017. The five laser mixes of mix_classic_lasers.py are untouched. The authored voices are the WAVs
beside this script, among them presentation_weapons.py's PPCFire, ISPulseFire and Gauss shot and contacts.

Each voice is the authored wave plus the client's own recording, laid at -4 dB beneath it and matched to the authored
wave's K-weighted level, so the existing mix balance holds. The sources are cut to the way the runtime plays them: a
round, a missile, a shot or a state, never a client loop or a whole salvo. Weapons.xml, the FMOD projects and the
collision effect library give the event, take, level, pitch and timing of each. The atmosphere and volume-scale
curves of an event are not baked in, and neither are its pitch and volume randomisation, which the runtime does itself.
"""
import argparse
import hashlib
import json
import math
import re
import wave
import xml.etree.ElementTree as ET
from pathlib import Path, PurePosixPath
from zipfile import ZipFile

import numpy as np

from classic_sound_bank import SoundBank
from mix_classic_lasers import RATE, SOURCE, weighted_rms
from presentation_weapons import WUB_ONSETS


OUTPUT = SOURCE.parents[1] / "Saved/ClassicWeapons2017"
AUTHORED = SOURCE
CEILING = 10. ** (-1. / 20.)  # No voice peaks above -1 dBFS.
RELEASE = .020  # Fade at a gate or cut, in seconds.

# The authored voice each weapon plays. The standard PPC and the Inner Sphere medium pulse laser have their own (PPCFire,
# PPCArmor and PPCTerrain; ISPulseFire); the Inner Sphere and Clan Gauss and the missile racks share their contact sounds.
DRY = {
    "ClanMGFire": "MGTick", "ClanLRMLaunch": "RackLaunch", "ISSRMLaunch": "RackLaunch",
    "ISPPCFire": "PPCFire", "ISMediumPulseFire": "ISPulseFire",
    "ISGaussFire": "GaussFire", "ClanGaussFire": "GaussFire", "GaussCharge": "GaussCharge", "GaussHold": "GaussHold",
    "GaussFizzle": "GaussFizzle",
    "LRMArmor": "LRMArmor", "LRMTerrain": "LRMTerrain", "GaussArmor": "GaussArmor", "GaussTerrain": "GaussTerrain",
    "PPCArmor": "PPCArmor", "PPCTerrain": "PPCTerrain",
}
# Contacts: key, weapon, projectile material in Weapons.xml, authored voices, which of the event's takes (0 = most typical).
CONTACTS = (
    ("ClanLRM", "ClanLRM20", "LRM", 0), ("ISSRM", "SRM6", "LRM", 1),
    ("ISPPC", "PPC", "PPC", 0), ("ISGauss", "GaussRifle", "Gauss", 0), ("ClanGauss", "ClanGaussRifle", "Gauss", 1),
)
SURFACES = (("Armor", "metal"), ("Terrain", "dirt"))
MISSILE_CONTACT = .35  # Seconds: the client plays at most seven missile impacts at once, about 50 ms apart.
MISSILE_LAUNCH = .185  # Seconds: the client plays at most eight LRM tails at once; two missiles per 50 ms volley is
# 0.2 s, and the runtime's lowest pitch (.94) stretches a copy, so the fifth volley finds the first one finished.
# Missiles to a volley and seconds between volleys, as this project's racks fire them (Rack(20, 2, .05, 175.) and
# Rack(6, 6, 0., 400.) in WeaponDefinitions.h). The 2017 client's own volley figures are recorded beside them.
RACK = {"ClanLRM20": (2, .05), "SRM6": (6, 0.)}
PULSE_FLOOR = .08  # What the pulse recording keeps between the wubs, as a share of its level at a wub.
TUNING = 1.2  # Round slices are cut this much longer than needed before the pitch change.


# --- The client's data --------------------------------------------------------------------------------------------

def stem(filename):
    return re.sub(r"\.wav$", "", PurePosixPath(filename.replace("\\", "/")).name, flags=re.I)


class Project:
    """The events of one FMOD Designer project, as the 2017 client defines them."""

    def __init__(self, pak, name):
        root = ET.fromstring(pak.read(f"Sounds/{name}/{name}.fdp"))
        self.name = name
        self.defs = {d.findtext("name"): d for d in root.iter("sounddef")}
        self.events = {}

        def walk(group, parents):
            for event in group.findall("event"):
                self.events["/".join(parents + [event.findtext("name")])] = event
            for child in group.findall("eventgroup"):
                walk(child, parents + [child.findtext("name")])

        for group in root.findall("eventgroup"):
            walk(group, [group.findtext("name")])

    def event(self, key):
        node = self.events[key]
        layers = []
        for layer in node.findall("layer"):
            sound = layer.find("sound")
            definition = self.defs[sound.findtext("name")]
            gain = float(sound.findtext("volume"))
            for envelope in layer.findall("envelope"):
                # A constant distance curve is that layer's level at the source.
                if (envelope.findtext("dsp_name"), envelope.findtext("parametername")) == ("Volume", "distance"):
                    gain *= float(envelope.find("point").text.split(",")[1])
            layers.append({"def": sound.findtext("name"), "gain": gain, "loop": sound.findtext("loopmode") == "0",
                           "waves": [(stem(w.findtext("filename")), w.findtext("soundbankname"))
                                     for w in definition.findall("waveform")]})
        return {"asset": f"sounds/{self.name}:{key.replace('/', ':')}", "volume_db": float(node.findtext("volume_db")),
                "pitch": float(node.findtext("pitch")), "oneshot": node.findtext("oneshot") == "Yes",
                "maxplaybacks": int(node.findtext("maxplaybacks")), "fadein": float(node.findtext("fadein_time")) / 1000.,
                "fadeout": float(node.findtext("fadeout_time")) / 1000., "layers": layers}


class Client:
    """Sounds.pak with its projects and banks, and the GameData that points weapons at them."""

    def __init__(self, sounds, data):
        self.pak, self.projects, self.banks = sounds, {}, {}
        root = ET.fromstring(data.read("Libs/Items/Weapons/Weapons.xml").lstrip(b"\xef\xbb\xbf"))
        self.weapons = {w.get("name"): w for w in root.iter("Weapon")}
        effects = ET.fromstring(data.read("Libs/MaterialEffects/FXLibs/collisions.xml").lstrip(b"\xef\xbb\xbf"))
        self.impacts = {e.get("name"): e.findtext("Sound/TPName") for e in effects.iter("Effect")}

    def stats(self, weapon):
        return {k: float(v) for k, v in self.weapons[weapon].find("WeaponStats").attrib.items()
                if re.fullmatch(r"-?[\d.]+", v)}

    def sound(self, weapon, name):
        return next(e.get("asset") for e in self.weapons[weapon].iter("Effect") if e.get("name") == name)

    def event(self, asset):
        project, *path = asset.split("/")[-1].split(":")
        if project not in self.projects:
            self.projects[project] = Project(self.pak, project)
        return self.projects[project].event("/".join(path))

    def bank(self, project, name):
        path = f"Sounds/{project}/{name}.fsb"
        if path not in self.banks:
            self.banks[path] = SoundBank(self.pak, path), hashlib.sha1(self.pak.read(path)).hexdigest()
        return path, *self.banks[path]


# --- Signal handling ----------------------------------------------------------------------------------------------

def ramp(count):
    return .5 - .5 * np.cos(np.linspace(0., math.pi, count))


def fade(x, head=0., tail=0.):
    x = x.copy()
    head, tail = min(round(head * RATE), len(x)), min(round(tail * RATE), len(x))
    if head:
        x[:head] *= ramp(head)
    if tail:
        x[len(x) - tail:] *= ramp(tail)[::-1]
    return x


def resample(x, rate, octaves):
    step = rate * 2. ** octaves / RATE
    return np.interp(np.arange(math.ceil((len(x) - 1) / step) + 1) * step, np.arange(len(x)), x, right=0.)


def natural_end(x, floor_db=-50.):
    """Samples to the last 5 ms block within floor_db of the loudest."""
    block = RATE // 200
    level = np.sqrt((x[:len(x) // block * block].reshape(-1, block) ** 2).mean(1))
    return (np.nonzero(level > level.max() * 10. ** (floor_db / 20.))[0][-1] + 1) * block


def total(parts, size=0):
    """Sum (samples, start) parts into one clip."""
    size = max([size] + [start + len(x) for x, start in parts])
    clip = np.zeros(size)
    for x, start in parts:
        clip[start:start + len(x)] += x
    return clip


def decibels(x):
    return 20. * math.log10(max(x, 1e-12))


def blend(dry, legacy, relative_db):
    """The authored wave with the client's laid beneath it, both levelled over the authored wave's own length. Returns the mix
    and its two parts as they sit in it."""
    n, size = len(dry), max(len(dry), len(legacy))
    dry, legacy = np.pad(dry, (0, size - n)), np.pad(legacy, (0, size - len(legacy)))
    reference = weighted_rms(dry[:n])
    legacy = legacy * (10. ** (relative_db / 20.) * reference / weighted_rms(legacy[:n]))
    mix = dry + legacy
    scale = reference / weighted_rms(mix[:n])
    return mix * scale, dry * scale, legacy * scale


def low_end(x, cutoff=150.):
    """Power below `cutoff`, where both the authored and the client's recordings keep their weight."""
    power = np.abs(np.fft.rfft(x, 1 << (len(x) - 1).bit_length())) ** 2
    return power[np.fft.rfftfreq(1 << (len(x) - 1).bit_length(), 1. / RATE) < cutoff].sum()


def authored(name):
    with wave.open(str(AUTHORED / (name + ".wav")), "rb") as source:
        if (source.getnchannels(), source.getsampwidth(), source.getframerate()) != (1, 2, RATE):
            raise ValueError(f"Unexpected authored format for {name}")
        return np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(float) / 32768.


def seamless(x, length):
    """A loop of exactly `length` samples, its seam an equal-power crossfade of the take's own wrap."""
    overlap = max(len(x) - length, round(.05 * RATE))
    x = np.resize(x, length + overlap)
    angle = np.linspace(0., math.pi / 2., overlap)
    loop = x[:length].copy()
    loop[:overlap] = x[:overlap] * np.sin(angle) + x[length:] * np.cos(angle)
    return loop


# --- The mixer ----------------------------------------------------------------------------------------------------

class Mixer:
    def __init__(self, client, relative_db):
        self.client, self.relative_db, self.trace = client, relative_db, []

    def layer(self, event, index=0, wave_index=0, octaves=None, extra_db=0., fade_in=0.):
        """One recording of an event, at the event's pitch and level, as mono 48 kHz."""
        layer = event["layers"][index]
        name, bank_name = layer["waves"][wave_index]
        path, bank, sha1 = self.client.bank(event["asset"].split("/")[-1].split(":")[0], bank_name)
        rate, audio = bank.pcm(name)
        octaves = event["pitch"] if octaves is None else octaves
        db = event["volume_db"] + decibels(layer["gain"]) + extra_db
        self.trace.append({"event": event["asset"], "bank": path, "bank_sha1": sha1, "take": name, "source_hz": rate,
                           "source_seconds": round(len(audio) / rate, 4), "pitch_octaves": round(octaves, 4),
                           "level_db": round(db, 2)})
        x = resample(audio.mean(axis=1), rate, octaves) * 10. ** (db / 20.)
        return fade(x, max(fade_in, .001))

    def pool(self, event, rank):
        """The event's takes ordered by how typical they are of it (the first 0.35 s's level against the median)."""
        waves = event["layers"][0]["waves"]
        levels = []
        for index in range(len(waves)):
            trace = len(self.trace)
            levels.append(decibels(weighted_rms(self.layer(event, 0, index)[:round(.35 * RATE)])))
            del self.trace[trace:]
        order = sorted(range(len(waves)), key=lambda i: abs(levels[i] - np.median(levels)))
        return order[rank], [waves[i][0] for i in order]

    def voice(self, name, dry, legacy, loop=False):
        mix, plain, laid = blend(dry, legacy, self.relative_db)
        # Below 150 Hz the two can cancel as well as add; 0 dB is no interference, negative is cancellation.
        interference = 10. * math.log10(low_end(mix) / (low_end(plain) + low_end(laid)))
        limited = 0.
        if np.max(np.abs(mix)) > CEILING:
            limited = decibels(CEILING / np.max(np.abs(mix)))
            mix *= CEILING / np.max(np.abs(mix))
        record = {"loop": loop, "file": name + ".wav", "seconds": round(len(mix) / RATE, 4),
                  "legacy_db": self.relative_db, "limited_db": round(limited, 2), "low_end_interference_db": round(interference, 2),
                  "takes": self.trace}
        self.trace = []
        return mix, record


# --- One recipe per voice -----------------------------------------------------------------------------------------

def machine_gun_round(mixer, event, interval):
    """One round of the Clan machine gun's fire loop. The take is a seamless loop of N rounds; fold its transients on
    their period, take the round of median level, and cut it shorter than the interval so the next Play() finds it silent."""
    layer = event["layers"][0]
    name, bank_name = layer["waves"][0]
    path, bank, sha1 = mixer.client.bank("weapons_clan", bank_name)
    rate, audio = bank.pcm(name)
    x = audio.mean(axis=1)
    hp = np.diff(x, prepend=x[-1])
    block = rate // 1000
    envelope = np.sqrt((hp[:len(hp) // block * block].reshape(-1, block) ** 2).mean(1))
    spectrum = np.abs(np.fft.rfft(envelope - envelope.mean())) ** 2
    autocorrelation = np.fft.irfft(spectrum, len(envelope))
    lag = 60 + int(np.argmax(autocorrelation[60:140]))  # Milliseconds.
    rounds = round(len(x) / rate * 1000. / lag)
    period = len(x) / rounds
    fold = np.bincount((np.arange(len(x)) % period // 8).astype(int), weights=hp ** 2)
    fold = np.convolve(np.r_[fold[-2:], fold, fold[:2]], np.ones(5) / 5, "valid")
    onset = int(np.argmax(fold)) * 8
    length = round(interval * .975 * RATE)
    octaves = event["pitch"]
    slices, levels = [], []
    start = onset - round(.003 * rate)
    for k in range(rounds):
        at = start + round(k * period)
        segment = np.take(x, np.arange(at, at + round(TUNING * length * rate / RATE)), mode="wrap")
        piece = fade(resample(segment, rate, octaves)[:length], .001, .008)
        slices.append(piece)
        levels.append(weighted_rms(piece))
    chosen = int(np.argsort(levels)[rounds // 2])
    db = event["volume_db"]
    mixer.trace.append({"event": event["asset"], "bank": path, "bank_sha1": sha1, "take": name, "source_hz": rate,
                        "source_seconds": round(len(x) / rate, 4), "pitch_octaves": round(octaves, 4), "level_db": db,
                        "rounds_in_loop": rounds, "round_period_ms": round(period / rate * 1000., 2),
                        "round_onset_ms": round(onset / rate * 1000., 2), "round_used": chosen,
                        "round_levels_db": [round(decibels(v), 1) for v in levels]})
    return slices[chosen] * 10. ** (db / 20.)


def missile_launch(mixer, tail, internal, salvo):
    """One missile's launch: the first MISSILE_LAUNCH seconds of the client's per-missile tail, and a 1/sqrt(N) share of
    the salvo's single internal event so that N emissions add up to one of them."""
    count = round(MISSILE_LAUNCH * RATE)
    first = fade(mixer.layer(tail)[:count], .001, .060)
    share = fade(mixer.layer(internal, extra_db=-10. * math.log10(salvo))[:count], .001, .060)
    return total([(first, 0), (share, 0)], count)


def pulse_laser(mixer, client, dry, burn):
    """The beam's three authored wubs, with the client's pulse beneath them. Its recording is one continuous 82 Hz buzz, so
    it is moved to land its first swell on the first wub's and follows the wubs' own envelope, which leaves the gaps to
    them. Returns the gated authored voice, the legacy layer and the alignment that was used."""
    event = client.event(client.sound("MediumPulseLaser", "Sound:Fire"))
    gate = round(burn * RATE)
    dry = fade(dry[:gate], 0., RELEASE)
    hop = RATE // 100
    wubs = np.sqrt(np.convolve(dry ** 2, np.ones(hop) / hop, "same"))
    raw = mixer.layer(event)
    first = round(.15 * RATE)
    delay = int(np.argmax(wubs[:first])) - int(np.argmax(np.sqrt(np.convolve(raw[:first] ** 2, np.ones(hop) / hop, "same"))))
    legacy = np.zeros(gate)
    count = min(gate - max(delay, 0), len(raw) + min(delay, 0))
    if delay >= 0:
        legacy[delay:delay + count] = raw[:count]
    else:
        legacy[:count] = raw[-delay:-delay + count]
    follow = PULSE_FLOOR + (1. - PULSE_FLOOR) * wubs / wubs.max()
    return dry, fade(legacy * follow, 0., RELEASE), {"legacy_delay_s": round(delay / RATE, 4), "legacy_follows": "authored wub envelope (10 ms RMS)",
                                                     "legacy_floor": PULSE_FLOOR}


def cannon(mixer, event, extras=()):
    parts = [(mixer.layer(event), 0)] + [(mixer.layer(e, **kw), round(delay * RATE)) for e, delay, kw in extras]
    clip = total(parts)
    return fade(clip[:natural_end(clip)], 0., .05)


def gauss_fire(mixer, client, weapon, dry):
    event = client.event(client.sound(weapon, "Sound:Fire"))
    # The second layer is the railgun sweetener, its level the layer's own distance curve at the muzzle.
    clip = total([(mixer.layer(event, 0), 0), (mixer.layer(event, 1), 0)])
    return dry, fade(clip[:natural_end(clip)], 0., .05)


def gauss_states(mixer, client, charge_seconds, dry):
    """Charge, hold (a loop) and fizzle. Both Gauss rifles name the Inner Sphere events, and the Clan ones are empty."""
    event, fizzle_event = (client.event(client.sound("GaussRifle", name)) for name in ("Sound:Charging", "Sound:Fizzle"))
    n = len(dry["GaussCharge"])
    assert abs(n / RATE - charge_seconds) < 1e-3, "The authored charge no longer lasts the 2017 chargeTime"
    voices = {}

    def state(name, plain, legacy, loop):
        voices[name] = (plain, legacy, loop, mixer.trace)
        mixer.trace = []

    state("Charge", dry["GaussCharge"], fade(mixer.layer(event, 0)[:n], 0., .004), False)
    state("Hold", np.tile(dry["GaussHold"], 2), seamless(mixer.layer(event, 1), len(dry["GaussHold"]) * 2), True)
    clip = mixer.layer(fizzle_event, fade_in=fizzle_event["fadein"])
    state("Fizzle", dry["GaussFizzle"], fade(clip[:natural_end(clip)], 0., .05), False)
    return voices


# --- Checks on what was written -----------------------------------------------------------------------------------

def read_voice(name):
    with wave.open(str(OUTPUT / "Waves" / (name + ".wav")), "rb") as source:
        params = (source.getnchannels(), source.getsampwidth(), source.getframerate())
        return params, np.frombuffer(source.readframes(source.getnframes()), "<i2").astype(float) / 32768.


def schedule(clip, starts, volume, ratios, restart=False):
    """Copies of clip started at `starts` seconds, each pitched by ratio. Returns the sum and the most playing at once."""
    parts, spans = [], []
    for i, (start, ratio) in enumerate(zip(starts, ratios)):
        x = np.interp(np.arange(math.ceil((len(clip) - 1) / ratio) + 1) * ratio, np.arange(len(clip)), clip, right=0.) * volume
        if restart and i + 1 < len(starts):
            x = x[:max(0, round((starts[i + 1] - start) * RATE))]
        parts.append((x, round(start * RATE)))
        spans.append((round(start * RATE), round(start * RATE) + len(x)))
    clip_sum = total(parts)
    edges = np.zeros(len(clip_sum) + 1)
    for a, b in spans:
        edges[a] += 1
        edges[b] -= 1
    return clip_sum, int(np.cumsum(edges).max())


def check(report, condition, text):
    report.append((bool(condition), text))
    return condition


def verify(client, voices, dry):
    report = []
    names = {name: read_voice(name) for name in voices}
    for name, ((channels, width, rate), x) in names.items():
        peak = np.max(np.abs(x))
        check(report, (channels, width, rate) == (1, 2, RATE) and np.all(np.isfinite(x)), f"{name}: mono 48 kHz PCM16")
        check(report, peak <= CEILING * 1.001, f"{name}: peak {decibels(peak):.1f} dBFS (ceiling -1.0)")
        edge = max(abs(x[0]), abs(x[-1]))
        if not voices[name]["loop"]:
            check(report, edge < .004, f"{name}: starts and ends at silence (edge {decibels(edge):.0f} dBFS)")
        check(report, abs(x.mean()) < .01 * max(peak, 1e-9) + .002, f"{name}: no DC offset ({x.mean():+.5f})")
        check(report, voices[name]["low_end_interference_db"] > -2.5, f"{name}: authored and client layers do not cancel below 150 Hz ({voices[name]['low_end_interference_db']:+.1f} dB against the sum of their powers)")
    x = names["ClanMGFire"][1]
    rof, interval = client.stats("ClanMachineGun")["rof"], 1. / client.stats("ClanMachineGun")["rof"]
    starts = [i * interval for i in range(round(rof))]
    second = round(len(starts) * interval * RATE)
    burst, playing = schedule(x, starts, 1., [1.] * len(starts), restart=True)
    baseline, _ = schedule(dry["ClanMGFire"], starts, 1., [1.] * len(starts), restart=True)
    burst, baseline = np.pad(burst, (0, second - len(burst))), np.pad(baseline, (0, second - len(baseline)))
    first = [burst[round(s * RATE):round((s + interval) * RATE)] for s in starts]
    check(report, len(x) / RATE <= interval and playing == 1, f"ClanMGFire: {len(x) / RATE * 1000:.1f} ms against a {interval * 1000:.0f} ms round, so no round overlaps or is cut")
    check(report, max(abs(f[-1]) for f in first) < .004 and np.ptp([weighted_rms(f) for f in first]) < 1e-9,
          f"ClanMGFire: {len(starts)} rounds a second, each identical and silent before the next")
    delta = decibels(weighted_rms(burst)) - decibels(weighted_rms(baseline))
    check(report, abs(delta) < 1.5, f"ClanMGFire: one second of fire is {delta:+.1f} dB against the same second of MGTick")
    for name, key, copies in (("ClanLRMLaunch", "ClanLRM20", 20), ("ISSRMLaunch", "SRM6", 6)):
        volley, delay = RACK[key]
        stats = client.stats(key)
        check(report, copies == stats["numFiring"], f"{name}: Weapons.xml fires {stats['numFiring']:.0f} missiles")
        starts = [(i // volley) * delay for i in range(copies)]
        ratios = [.94 + .012 * ((i * 7) % 11) for i in range(copies)]  # RangeProjectiles.cpp's pitch, for hardpoint 0.
        salvo, playing = schedule(names[name][1], starts, .25, ratios)
        base, _ = schedule(dry[name], starts, .25, ratios)
        check(report, decibels(np.max(np.abs(salvo))) < -3., f"{name}: the {copies}-missile salvo at volume .25 peaks at {decibels(np.max(np.abs(salvo))):.1f} dBFS ({decibels(np.max(np.abs(base))):.1f} for RackLaunch)")
        check(report, playing <= (8 if copies == 20 else copies), f"{name}: at most {playing} playing at once")
        loud = decibels(weighted_rms(salvo)) - decibels(weighted_rms(base))
        check(report, abs(loud) < 2.5, f"{name}: the salvo is {loud:+.1f} dB against the same salvo of RackLaunch")
    pulse = client.stats("MediumPulseLaser")["duration"]
    x = names["ISMediumPulseFire"][1]
    check(report, abs(len(x) / RATE - pulse) < 1e-3, f"ISMediumPulseFire: ends with the {pulse:.2f} s beam")
    hop = RATE // 100
    swell = np.sqrt(np.convolve(x ** 2, np.ones(hop) / hop, "same"))
    tops = []
    for onset in WUB_ONSETS:
        span = swell[round(onset * RATE):round((onset + .08) * RATE)]
        tops.append((round(onset * RATE) + int(np.argmax(span))) / RATE - onset)
    check(report, all(.005 < top < .06 for top in tops), "ISMediumPulseFire: three wubs swell " + ", ".join(f"{t * 1000:.0f}" for t in tops) + f" ms after their onsets {WUB_ONSETS}")
    dips = [decibels(swell[round((b - .012) * RATE)]) - decibels(swell[round((a + tops[0]) * RATE)]) for a, b in zip(WUB_ONSETS, WUB_ONSETS[1:])]
    check(report, all(d < -9. for d in dips), "ISMediumPulseFire: each wub has died back " + " and ".join(f"{d:.0f} dB" for d in dips) + " before the next")
    charge_time = client.stats("GaussRifle")["chargeTime"]
    charge, hold = names["ISGaussCharge"][1], names["ISGaussHold"][1]
    check(report, abs(len(charge) / RATE - charge_time) < 1e-3, f"ISGaussCharge: lasts the {charge_time:.2f} s charge")
    window = round(.1 * RATE)
    step = decibels(weighted_rms(hold[:window])) - decibels(weighted_rms(charge[-window:]))
    check(report, abs(step) < 3., f"ISGaussCharge into ISGaussHold: {step:+.1f} dB at the hand-over")
    for name, clip in (("ISGaussHold", hold),):
        wrap = np.r_[clip[-window:], clip[:window]]
        blocks = [weighted_rms(clip[i:i + window // 2]) for i in range(0, len(clip) - window // 2, window // 2)]
        seam = weighted_rms(wrap[window - window // 4:window + window // 4])
        jump = abs(clip[0] - clip[-1])
        check(report, abs(decibels(seam) - decibels(np.median(blocks))) < 1.5, f"{name}: level across the join {decibels(seam) - decibels(np.median(blocks)):+.1f} dB of the loop's median")
        check(report, jump < 4. * np.percentile(np.abs(np.diff(clip)), 99), f"{name}: join step {jump:.4f} against a 99th-percentile sample step of {np.percentile(np.abs(np.diff(clip)), 99):.4f}")
        check(report, len(clip) == 2 * len(dry["GaussHold"]), f"{name}: {len(clip) / RATE:.2f} s is two periods of the authored 1.00 s loop")
    for state in ("Charge", "Hold", "Fizzle"):
        same = np.array_equal(names["ISGauss" + state][1], names["ClanGauss" + state][1])
        check(report, same, f"ClanGauss{state}: identical to ISGauss{state}, the one event both weapons name")
    for key in ("ClanLRM", "ISSRM"):
        check(report, len(names[key + "Armor"][1]) / RATE <= MISSILE_CONTACT + 1e-3 and len(names[key + "Terrain"][1]) / RATE <= MISSILE_CONTACT + 1e-3,
              f"{key} contacts: no longer than {MISSILE_CONTACT} s")
    for key, dry_pair in (("ClanLRM", ("LRMArmor", "LRMTerrain")), ("ISSRM", ("LRMArmor", "LRMTerrain")), ("ISPPC", ("PPCArmor", "PPCTerrain")),
                          ("ISGauss", ("GaussArmor", "GaussTerrain")), ("ClanGauss", ("GaussArmor", "GaussTerrain"))):
        for surface, original in zip(("Armor", "Terrain"), dry_pair):
            n = len(dry[original])
            level = decibels(weighted_rms(names[key + surface][1][:n])) - decibels(weighted_rms(dry[original]))
            check(report, abs(level) < .3, f"{key}{surface}: {level:+.2f} dB against {original} over its length")
    return report


# --- Run ----------------------------------------------------------------------------------------------------------

def main():
    global AUTHORED, OUTPUT
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--legacy-db", type=float, default=-4., help="Level of the MWO layer relative to the authored voice")
    parser.add_argument("--authored", type=Path, default=AUTHORED, help="Directory of the authored WAVs")
    parser.add_argument("--output", type=Path, default=OUTPUT, help="Directory for Waves/ and Voices.json")
    args = parser.parse_args()
    AUTHORED, OUTPUT = args.authored, args.output
    with ZipFile(args.archive) as sounds, ZipFile(args.archive.parent / "GameData.pak") as data:
        client = Client(sounds, data)
        dry = {name: authored(wave_name) for name, wave_name in DRY.items()}
        mixer = Mixer(client, args.legacy_db)
        mixes = {}

        def add(name, weapons, dry_name, wave_and_record):
            mix, record = wave_and_record
            record.update({"weapon": weapons, "weapon_id": int(client.weapons[weapons].get("id")), "authored": DRY[dry_name] + ".wav"})
            mixes[name] = (mix, record)

        # Clan machine gun: one round at the weapon's rate of fire.
        stats = client.stats("ClanMachineGun")
        fire = client.event(client.sound("ClanMachineGun", "Sound:FireLoop"))
        interval = 1. / stats["rof"]
        legacy = machine_gun_round(mixer, fire, interval)
        add("ClanMGFire", "ClanMachineGun", "ClanMGFire", mixer.voice("ClanMGFire", dry["ClanMGFire"], legacy))
        mixes["ClanMGFire"][1]["timing"] = {"rof": stats["rof"], "round_interval_s": interval,
                                           "not_baked": "Sound:PostFireLoop (the burst-end tail), and the loop itself"}

        # Missiles: one tube. The Clan LRM-20 and the SRM 6 each take their own tail and internal event.
        for key, weapon, name in (("ClanLRMLaunch", "ClanLRM20", "ClanLRMLaunch"), ("ISSRMLaunch", "SRM6", "ISSRMLaunch")):
            stats = client.stats(weapon)
            tail, internal = (client.event(client.sound(weapon, "Sound:PostFire")), client.event(client.sound(weapon, "Sound:Fire")))
            legacy = missile_launch(mixer, tail, internal, round(stats["numFiring"]))
            add(key, weapon, name, mixer.voice(key, dry[name], legacy))
            mixes[key][1]["timing"] = {"missiles": int(stats["numFiring"]), "runtime_volley": RACK[weapon],
                                      "client_volleysize": stats.get("volleysize", 1.), "client_volleydelay_s": stats["volleydelay"],
                                      "emission_s": MISSILE_LAUNCH, "tail_maxplaybacks": tail["maxplaybacks"],
                                      "internal_share_db": round(-10. * math.log10(stats["numFiring"]), 2),
                                      "not_baked": "Sound:Reload and Sound:Trail"}

        # Inner Sphere pulse laser, gated at its 2017 beam time, and the standard PPC.
        stats = client.stats("MediumPulseLaser")
        gated_dry, legacy, aligned = pulse_laser(mixer, client, dry["ISMediumPulseFire"], stats["duration"])
        add("ISMediumPulseFire", "MediumPulseLaser", "ISMediumPulseFire", mixer.voice("ISMediumPulseFire", gated_dry, legacy))
        mixes["ISMediumPulseFire"][1]["timing"] = dict({"beam_s": stats["duration"], "release_s": RELEASE, "wub_onsets_s": WUB_ONSETS,
                                                       "not_baked": "Sound:PostFire and Sound:Reload"}, **aligned)
        fire, internal = (client.event(client.sound("PPC", n)) for n in ("Sound:Fire", "Sound:PostFire"))
        legacy = cannon(mixer, fire, [(internal, 0., {})])
        add("ISPPCFire", "PPC", "ISPPCFire", mixer.voice("ISPPCFire", dry["ISPPCFire"], legacy))
        mixes["ISPPCFire"][1]["timing"] = {"cooldown_s": client.stats("PPC")["cooldown"], "postfire_delay_s": 0.,
                                          "not_baked": "Sound:Reload (ppc_power, 0.5 s later)"}

        # Gauss: the shot of each rifle, and the three states the Inner Sphere events share with the Clan rifle.
        for key, weapon in (("ISGaussFire", "GaussRifle"), ("ClanGaussFire", "ClanGaussRifle")):
            plain, legacy = gauss_fire(mixer, client, weapon, dry[key])
            add(key, weapon, key, mixer.voice(key, plain, legacy))
            mixes[key][1]["timing"] = {"cooldown_s": client.stats(weapon)["cooldown"],
                                      "not_baked": "Sound:PostFire (gauss_reload; the Clan one has no recording)"}
        states = gauss_states(mixer, client, client.stats("GaussRifle")["chargeTime"], dry)
        for state, (plain, legacy, loop, trace) in states.items():
            mixer.trace = trace
            mix, record = mixer.voice("ISGauss" + state, plain, legacy, loop)
            for prefix, weapon in (("ISGauss", "GaussRifle"), ("ClanGauss", "ClanGaussRifle")):
                shared = client.stats(weapon)
                routed = {"Charge": "Sound:Charging", "Hold": "Sound:Charging", "Fizzle": "Sound:Fizzle"}[state]
                copy = dict(record, weapon=weapon, weapon_id=int(client.weapons[weapon].get("id")), authored=f"Gauss{state}.wav", file=f"{prefix}{state}.wav",
                            timing={"chargeTime_s": shared["chargeTime"], "chargeFizzleTime_s": shared["chargeFizzleTime"],
                                    "weapons_xml_event": client.sound(weapon, routed)})
                if prefix == "ClanGauss":
                    own = {"Charge": "gauss_clan/gauss_clan_mechanic", "Hold": "gauss_clan/gauss_clan_mechanic", "Fizzle": "gauss_clan/gauss_clan_discharge"}[state]
                    empty = all(not layer["waves"] for layer in client.event("sounds/weapons_clan:" + own.replace("/", ":"))["layers"])
                    copy["note"] = (f"Weapons.xml sends {weapon} to the Inner Sphere event; the Clan project's own {own} "
                                    f"has {'no recordings' if empty else 'recordings'}. Identical to ISGauss{state}.")
                mixes[f"{prefix}{state}"] = (mix, copy)

        # Contacts, from the collision library: the effect a weapon's projectile material names, on metal and on dirt.
        for key, weapon, kind, rank in CONTACTS:
            material = next(e.get("asset") for e in client.weapons[weapon].iter("Effect") if e.get("name") == "ProjectileMaterial")
            prefix = material.replace("mat_", "")
            for surface, ground in SURFACES:
                asset = client.impacts[f"{prefix}_{ground}"]
                event = client.event(asset)
                take, order = mixer.pool(event, rank)
                legacy = mixer.layer(event, 0, take)
                if kind == "LRM":
                    legacy = fade(legacy[:round(MISSILE_CONTACT * RATE)], 0., .060)
                else:
                    legacy = fade(legacy[:natural_end(legacy)], 0., .050)
                dry_name = kind + surface
                mix, record = mixer.voice(key + surface, dry[dry_name], legacy)
                record.update({"weapon": weapon, "weapon_id": int(client.weapons[weapon].get("id")), "authored": dry_name + ".wav", "projectile_material": material,
                               "surface_effect": f"{prefix}_{ground}", "takes_in_event_by_typicality": order, "take_rank": rank,
                               "timing": {"concurrent_impacts_allowed": event["maxplaybacks"],
                                          "cap_s": MISSILE_CONTACT if kind == "LRM" else None}})
                mixes[key + surface] = (mix, record)

    (OUTPUT / "Waves").mkdir(parents=True, exist_ok=True)
    voices = {}
    for name, (mix, record) in mixes.items():
        dest = OUTPUT / "Waves" / (name + ".wav")
        with wave.open(str(dest.with_suffix(".tmp")), "wb") as output:
            output.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
            output.writeframes(np.rint(mix * 32767.).astype("<i2").tobytes())
        dest.with_suffix(".tmp").replace(dest)
        data_read = read_voice(name)[1]
        record.update({"peak_dbfs": round(decibels(np.max(np.abs(data_read))), 2),
                       "k_weighted_rms_db": round(decibels(weighted_rms(data_read)), 2),
                       "sha256": hashlib.sha256(dest.read_bytes()).hexdigest()})
        voices[name] = record
        print(f"{name}: {len(mix) / RATE:.3f} s, peak {record['peak_dbfs']:.1f} dBFS, K-RMS {record['k_weighted_rms_db']:.1f} dB"
              + (f", limited {record['limited_db']:+.1f} dB" if record["limited_db"] else ""))
    (OUTPUT / "Voices.json").write_text(json.dumps(voices, indent=2) + "\n")
    report = verify(client, voices, dry)
    for ok, text in report:
        print(("  ok    " if ok else "  FAIL  ") + text)
    failed = [text for ok, text in report if not ok]
    print("ALL CHECKS PASSED" if not failed else f"{len(failed)} CHECKS FAILED")
    raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
