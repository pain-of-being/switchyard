"""Encode a Canyon spectator recording at game speed, including the Unreal audio mix."""
import argparse
import csv
from pathlib import Path
import re
import subprocess
import tempfile
import wave


def write_camera_captions(path, rows, times, duration, battle_log):
    """Label the camera subject with its actual team and roster build."""
    if not battle_log.is_file() or "focal_seat" not in rows[0]:
        return False
    roster = {}
    for seat, team, build in re.findall(
        r"CanyonBattle seat (\d+) \| team ([01]) \| class \d+ \| ([^|\r\n]+) \|",
        battle_log.read_text(encoding="utf-8-sig", errors="replace"),
    ):
        roster[seat] = f"Team {'AB'[int(team)]}  ·  {build.strip()}"
    def stamp(seconds):
        total = round(seconds * 1000)
        return f"{total//3600000:02}:{total//60000%60:02}:{total//1000%60:02},{total%1000:03}"
    changes = []
    for row, time in zip(rows, times):
        label = roster.get(row["focal_seat"], "")
        if row["shot_mode"] in ("OpeningEstablish", "BattleGroupOverview"):
            label = ""
        if not changes or label != changes[-1][1]:
            changes.append((time, label))
    cues = []
    for i, (start, label) in enumerate(changes):
        end = changes[i + 1][0] if i + 1 < len(changes) else duration
        if label and end-start >= .45:
            cues.append(f"{len(cues)+1}\n{stamp(start)} --> {stamp(end)}\n{label}\n")
    if cues:
        path.write_text("\n".join(cues), encoding="utf-8")
    return bool(cues)


def encode(frames, output, ffmpeg, fps):
    manifest = (frames / "FrameManifest.csv").read_bytes()
    encoding = "utf-16" if manifest.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
    rows = list(csv.DictReader(manifest.decode(encoding).splitlines()))
    if len(rows) < 2:
        raise ValueError("The camera recorded fewer than two frames")
    times = [float(row["game_time_sec"]) for row in rows]
    wave_file = frames / "battle.wav"
    with wave.open(str(wave_file), "rb") as audio:
        audio_seconds = audio.getnframes() / audio.getframerate()
        if not any(any(block) for block in iter(lambda: audio.readframes(65536), b"")):
            raise ValueError("The Unreal audio mix is silent")
    duration = times[-1] + 1 / fps
    if abs(duration - audio_seconds) > max(.5, .01 * duration):
        raise ValueError(f"Audio and camera clocks differ: {audio_seconds:.2f}s vs {duration:.2f}s")

    # Give ffmpeg the game timestamps, including any gaps caused by a slow GPU readback.
    with tempfile.NamedTemporaryFile("w", dir=frames, suffix=".ffconcat", delete=False) as index:
        playlist = Path(index.name)
    captions = playlist.with_suffix(".srt")
    try:
        with playlist.open("w") as index:
            index.write("ffconcat version 1.0\n")
            for i, row in enumerate(rows):
                name = row["filename"]
                if int(row["frame_index"]) != i or not re.fullmatch(r"frame_\d{6}\.(png|jpg|bmp)", name):
                    raise ValueError(f"Unexpected frame {i}: {name}")
                if not (frames / name).is_file():
                    raise FileNotFoundError(frames / name)
                hold = times[i+1] - times[i] if i+1 < len(rows) else 1 / fps
                if hold < 0:
                    raise ValueError(f"Game clock regressed at frame {i}")
                if i == 0:
                    hold += times[0]
                index.write(f"file {name}\noption framerate 1000\nduration {hold:.6f}\n")
            index.write(f"file {rows[-1]['filename']}\noption framerate 1000\n")
        subtitles = []
        if write_camera_captions(captions, rows, times, duration, frames.parent / "battle.log"):
            subtitles = ["-i", str(captions), "-c:s", "mov_text", "-metadata:s:s:0",
                         "title=Camera subject", "-disposition:s:0", "default"]
        subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-n", "-f", "concat",
                        "-safe", "0", "-i", str(playlist), "-i", str(wave_file), *subtitles,
                        "-vf", f"fps={fps},eq=gamma=1.18:gamma_weight=0.95", "-c:v", "libx264", "-preset", "veryfast",
                        "-threads", "6", "-crf", "19", "-pix_fmt", "yuv420p", "-c:a", "aac",
                        "-ac", "2", "-b:a", "192k", "-ar", "48000", "-af", "loudnorm=I=-18:TP=-1.5:LRA=12,apad", "-t", f"{duration:.6f}",
                        "-movflags", "+faststart", str(output)], check=True)
    finally:
        playlist.unlink(missing_ok=True)
        captions.unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--fps", type=int, default=24)
    args = parser.parse_args()
    if args.fps < 1:
        parser.error("--fps must be positive")
    encode(args.frames.resolve(), args.output, args.ffmpeg, args.fps)
