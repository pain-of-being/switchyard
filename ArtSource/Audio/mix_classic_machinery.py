"""Build private Timber Wolf and Victor machinery, jump jets and equipment sounds from October 2017 Game/Sounds.pak."""
import argparse
import json
from pathlib import Path
import wave
import xml.etree.ElementTree as ET
from zipfile import ZipFile

import numpy as np

from bring_over_classic_audio import PROJECT, RATE, accent, dry_voice, footsteps, layer, recording, repeat_to, save_wave
from classic_sound_bank import SoundBank


OUTPUT = PROJECT / "Saved/ClassicMech2017"


class EventBank:
    """Resolve a Designer event layer through its sound definition to the actual named PCM take."""
    def __init__(self, pak, project):
        prefix = f"Sounds/{project}/{project}"
        self.bank_path = prefix + ".fsb"
        self.bank = SoundBank(pak, self.bank_path)
        tree = ET.fromstring(pak.read(prefix + ".fdp"))
        self.events = {e.findtext("name"): e for e in tree.iter("event")}
        self.defs = {d.findtext("name"): d for d in tree.iter("sounddef")}

    def render(self, event, gains, *, loop=False):
        e = self.events[event]
        audio, sources = [], []
        for track in e.findall("layer"):
            if track.findtext("mute") == "1":
                continue
            for sound in track.findall("sound"):
                definition = self.defs[sound.findtext("name")]
                files = definition.findall("waveform")
                if len(files) != 1:
                    raise ValueError(f"Expected one recording for {sound.findtext('name')}")
                take = Path(files[0].findtext("filename").replace("\\", "/")).stem
                if take not in gains:
                    continue
                pitch = float(e.findtext("pitch")) + float(definition.findtext("pitch"))
                gain = gains[take]
                audio.append(recording(self.bank, take, pitch, loop=loop) * gain)
                sources.append(dict(bank=self.bank_path, event=event, take=take, gain=gain, octaves=pitch))
        if {s["take"] for s in sources} != set(gains):
            raise ValueError(f"{self.bank_path}/{event} does not match {tuple(gains)}")
        size = max(map(len, audio))
        if len(audio) == 1:
            return audio[0], sources
        return sum(repeat_to(a, size) if loop else np.pad(a, (0, size-len(a))) for a in audio), sources


def jet_bed():
    with wave.open(str(PROJECT / "ArtSource/Canyon/JetThrust.wav"), "rb") as src:
        if src.getsampwidth() != 2 or src.getnchannels() != 1:
            raise ValueError("Expected mono PCM exhaust")
        audio = np.frombuffer(src.readframes(src.getnframes()), "<i2").astype(float) / 32768.
        frames = round(len(audio) * RATE / src.getframerate())
        return np.interp(np.arange(frames) * src.getframerate() / RATE, np.arange(len(audio)), audio, period=len(audio))


def build(archive):
    voices = {}
    def emit(name, bank, event, weights, dry=None, dry_name=None, loop=False):
        sound, sources = bank.render(event, weights, loop=loop)
        if dry is not None:
            sound = layer(dry, repeat_to(sound, len(dry))) if loop else accent(sound, dry)
        save_wave(voices, name, sound, loop, output=OUTPUT)
        voices[name].update(sources=sources, authored=dry_name)

    with ZipFile(archive) as pak:
        footsteps(pak, voices, exterior_only=True, output=OUTPUT)
        victor = EventBank(pak, "mech_victor")
        mech = EventBank(pak, "mech")
        idle, drive, jets = dry_voice("ReactorIdle"), dry_voice("DriveLoad"), jet_bed()
        # The third speed layer and motion are effectively silent at rest. Their full-speed weights
        # are read from victor_engine's parameter envelopes. The idle bed continues under throttle.
        emit("VictorReactorIdle", victor, "victor_engine", {"victor_engine3": .8265}, idle, "ReactorIdle", True)
        emit("VictorDriveLoad", victor, "victor_engine",
             {"victor_engine5": .5, "victor_engine2": 1., "victor_move": .164835}, drive, "DriveLoad", True)
        timber = EventBank(pak, "mech_clan_timberwolf")
        for bank, prefix, hull, yaw, pitch, up, down in (
                (timber, "", "timberwolf", "twist_5_FX", "twist_4", "timber_powerup", "timber_powerdown"),
                (victor, "Victor", "victor", "victor_yaw", "victor_pitch", "victor_powerup", "victor_powerdown")):
            for axis, suffix, take in (("TorsoYaw", "yaw", yaw), ("TorsoPitch", "pitch", pitch)):
                audio, sources = bank.render(hull + "_" + suffix, {take: 1.}, loop=True)
                name = prefix + axis
                save_wave(voices, name, accent(audio, drive), True, output=OUTPUT)
                voices[name].update(sources=sources, authored="DriveLoad")
            emit(prefix + "PowerUp", bank, hull + "_powerup", {up: 1.}, idle, "ReactorIdle")
            emit(prefix + "PowerDown", bank, hull + "_powerdown", {down: 1.}, idle, "ReactorIdle")
        # At full load the 2017 jet event uses the in-flight burn plus -6.5 dB of flame.
        emit("JetBurn", mech, "jumpjet", {"jumpjet_catapult_dist": 1., "flame_loop2_dist": .472934}, jets, "JetThrust", True)
        emit("JetIgnition", mech, "jumpjet_ignite", {"jumpjet_powerup2": 1.}, jets, "JetThrust")
        emit("JetCutoff", mech, "jumpjet_shutdown", {"jumpjet_shutdown": .662699, "jumpjet_powerup2rev": 1.}, jets, "JetThrust")
        emit("CoolantCockpit", mech, "coolant_flush_internal", {"flushingcoolant_inside1": 1.})
        emit("CoolantExterior", mech, "coolant_flush_external", {"flushingcoolant_outside": 1.})
        emit("UAVLaunch", mech, "uav_launch", {"uav_launch": 1.})
    (OUTPUT / "Voices.json").write_text(json.dumps(voices, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    build(parser.parse_args().archive)
