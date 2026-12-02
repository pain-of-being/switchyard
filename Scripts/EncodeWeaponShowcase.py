"""Encode the packaged range's timestamped frames and simultaneous stereo master. Requires FFmpeg with libass."""
import argparse
import math
from pathlib import Path
import subprocess
import tempfile
import wave

FPS = 30
SHOTS = (
    (0, "CLAN ER LARGE", "Left arm  /  single burn across moving armor and rock"),
    (65, "CANYON WALL", "Surface cut after the beam releases"),
    (86, "CLAN ER LARGE", "TBR-M right shoulder  /  same emitter on the outer energy port"),
    (155, "CLAN ER MEDIUM", "Paired arms  /  cutting arcs"),
    (214, "MEDIUM PULSE", "Left torso  /  alternating discharge and return"),
    (246, "MACHINE GUN", "Chin and right torso  /  sustained stream"),
    (275, "LONG LANE", "Target acquisition at 300 m"),
    (337, "ALPHA STRIKE", "Five weapon families  /  forty missiles from two shoulder racks"),
    (370, "LRM 20", "Guided impacts on armor and terrain"),
    (404, "GAUSS PREVIEW", "Right arm  /  bank charge and sustained hold"),
    (478, "GAUSS PREVIEW", "Discharge and armor spall  /  slug flight at quarter speed"),
    (518, "GAUSS PREVIEW", "Cancelled charge vents the bank"),
    (592, "GAUSS PREVIEW", "Charged shot into canyon stone"),
)


def stamp(seconds):
    cs = round(seconds * 100)
    return f"0:{cs // 6000:02}:{cs // 100 % 60:02}.{cs % 100:02}"


def encode(take, output, ffmpeg):
    frames = sorted(take.glob("Frame-*.png"))
    if len(frames) != 675 or any(p.name != f"Frame-{i:04}.png" for i, p in enumerate(frames)):
        raise ValueError("Expected contiguous game frames 0000 through 0674")
    sound = take / "WeaponShowcase.wav"
    with wave.open(str(sound), "rb") as wav:
        if (wav.getnchannels(), wav.getframerate()) != (2, 48000):
            raise ValueError("Expected the 48 kHz stereo Unreal master")
        audio_duration = wav.getnframes() / wav.getframerate()
    times = [float(line) for line in (take / "FrameTimes.txt").read_text(encoding="utf-8-sig").splitlines()]
    if len(times) != len(frames) + 1 or times[0] != 0 or any(a >= b for a, b in zip(times, times[1:])):
        raise ValueError("Expected a timestamp for every rendered frame plus the end of the take")
    if not math.isclose(times[-1], audio_duration, abs_tol=.125):
        raise ValueError(f"Picture ended at {times[-1]:.3f}s and the stereo master ended at {audio_duration:.3f}s")
    # The recording starts and ends at mixer block boundaries. Match its exact duration
    # while retaining the measured presentation times through any longer GPU frames.
    times = [t * audio_duration / times[-1] for t in times]
    # Put identification below the viewport so it cannot cover the cockpit, muzzle or impact.
    ass = """[Script Info]
ScriptType: v4.00+
PlayResX: 1280
PlayResY: 784
[V4+ Styles]
Format: Name,Fontname,Fontsize,PrimaryColour,SecondaryColour,OutlineColour,BackColour,Bold,Italic,Underline,StrikeOut,ScaleX,ScaleY,Spacing,Angle,BorderStyle,Outline,Shadow,Alignment,MarginL,MarginR,MarginV,Encoding
Style: Name,Arial,22,&H00BFF3DF,&H00FFFFFF,&H00000000,&H00000000,-1,0,0,0,100,100,0,0,1,0,0,1,24,0,31,1
Style: Detail,Arial,19,&H00E3E3DC,&H00FFFFFF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,0,0,1,24,0,7,1
[Events]
Format: Layer,Start,End,Style,Name,MarginL,MarginR,MarginV,Effect,Text
"""
    for i, (begin, title, detail) in enumerate(SHOTS):
        end = SHOTS[i + 1][0] if i + 1 < len(SHOTS) else len(frames)
        for style, caption in (("Name", title), ("Detail", detail)):
            ass += f"Dialogue: 0,{stamp(times[begin])},{stamp(times[end])},{style},,0,0,0,,{caption}\n"
    with tempfile.TemporaryDirectory() as temp:
        Path(temp, "titles.ass").write_text(ass, encoding="utf-8")
        playlist = ["ffconcat version 1.0"]
        def frame_entry(path):
            quoted = str(path.resolve().as_posix()).replace("'", "'\\''")
            return [f"file '{quoted}'", "option framerate 1000"]
        for i, frame in enumerate(frames):
            playlist.extend(frame_entry(frame))
            playlist.append(f"duration {times[i + 1] - times[i]:.6f}")
        playlist.extend(frame_entry(frames[-1]))
        Path(temp, "frames.ffconcat").write_text("\n".join(playlist) + "\n", encoding="utf-8")
        subprocess.run([
            ffmpeg, "-hide_banner", "-loglevel", "warning", "-n", "-safe", "0", "-f", "concat",
            "-i", "frames.ffconcat", "-i", str(sound), "-r", str(FPS), "-fps_mode", "cfr",
            "-vf", "scale=1280:720,pad=1280:784:0:0:color=0x102024,ass=titles.ass",
            "-c:v", "libx264", "-crf", "18", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "256k",
            "-movflags", "+faststart", "-shortest", str(output),
        ], cwd=temp, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("take", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    encode(args.take.resolve(), args.output.resolve(), args.ffmpeg)
