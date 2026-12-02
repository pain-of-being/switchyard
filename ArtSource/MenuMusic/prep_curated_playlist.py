#!/usr/bin/env python3
"""Cut the local playtest menu playlist out of the four Cymora-LoudMusic compilation files and render one WAV per song.

    uv run --offline --python 3.11 --with numpy --with scipy python -I -B ArtSource/MenuMusic/prep_curated_playlist.py
    ... prep_curated_playlist.py --only Menu_V18_01 Menu_V18_02      # render a few
    ... prep_curated_playlist.py --check                            # measure and validate only, write nothing but the reports
    ... prep_curated_playlist.py --qa                               # also write listening clips to Curated/QA (seams and within-song breaks)

Reads ArtSource/MenuMusic/CuratedPlaylist.json (the editable cut list) and the untouched originals in Saved/MenuMusic/Candidates/curated_list,
and writes Saved/MenuMusic/Curated/Waves/<id>.wav (stereo, 48 kHz, PCM16) plus RenderManifest.json and QA.md beside them.

Per song: slice the decoded source at the manifest's start/end (seconds, or "[H:]MM:SS.mmm"), apply ONE linear gain that puts its
integrated loudness (BS.1770-4, gated) at target_lufs, and dither once to 16 bits. No compression, limiting or EQ is added. The only edit is an 8 ms de-click fade on an edge whose first/last 2 ms
still peak above -50 dBFS after gain (a cut made on quiet music rather than in silence); a track can set fade_in_ms / fade_out_ms itself (0 turns it off). The gain is held below peak_ceiling_dbfs (a quiet song that would need more is left lower and reported).
ffmpeg decodes and resamples (soxr); set FFMPEG=/path/to/ffmpeg if it is not on PATH. Output is deterministic for one ffmpeg build.
"""
import argparse
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys
import wave
import zlib
from pathlib import Path

import numpy as np
from scipy.signal import lfilter

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RATE = 48000


def find_ffmpeg(explicit=None):
    for candidate in (explicit, os.environ.get("FFMPEG"), shutil.which("ffmpeg")):
        if candidate and Path(candidate).exists():
            return str(candidate)
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        sys.exit("ffmpeg not found: put it on PATH, set FFMPEG=/path/to/ffmpeg, or add --with imageio-ffmpeg")


def seconds(value):
    """A manifest time: a number of seconds, or "[H:]MM:SS[.fff]"."""
    if isinstance(value, (int, float)):
        return float(value)
    total = 0.0
    for part in str(value).split(":"):
        total = total * 60.0 + float(part)
    return total


def clock(t):
    h, rest = divmod(t, 3600.0)
    m, s = divmod(rest, 60.0)
    return "%d:%02d:%06.3f" % (h, m, s)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 22), b""):
            h.update(block)
    return h.hexdigest()


def decode(ffmpeg, path):
    """The whole source as float32 stereo at 48 kHz. Sample 0 is the first decoded sample; manifest times count from it."""
    cmd = [ffmpeg, "-v", "error", "-i", str(path), "-map", "0:a:0",
           "-af", "aformat=sample_fmts=fltp:channel_layouts=stereo,aresample=%d:resampler=soxr:precision=28" % RATE, "-f", "f32le", "-"]
    raw = subprocess.run(cmd, capture_output=True, check=True).stdout
    return np.frombuffer(raw, "<f4").reshape(-1, 2)


# BS.1770-4 K-weighting at 48 kHz: a high-shelf then a high-pass.
SHELF = ([1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585])
HIGHPASS = ([1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621])


def block_powers(x):
    """Mean-square power of each 400 ms block (75 % overlap) of the K-weighted signal, summed over both channels."""
    y = np.zeros(x.shape, np.float64)
    for ch in range(2):
        y[:, ch] = lfilter(*HIGHPASS, lfilter(*SHELF, x[:, ch].astype(np.float64)))
    power = (y ** 2).sum(1)
    block, hop = int(0.4 * RATE), int(0.1 * RATE)
    if len(power) < block:
        return np.array([power.mean()])
    csum = np.concatenate([[0.0], np.cumsum(power)])
    starts = np.arange(0, len(power) - block + 1, hop)
    return (csum[starts + block] - csum[starts]) / block


def lufs(power):
    return -0.691 + 10.0 * np.log10(np.maximum(power, 1e-12))


def integrated(x):
    p = block_powers(x)
    kept = p[lufs(p) > -70.0]
    if len(kept) == 0:
        return -70.0, p
    gate = lufs(kept.mean()) - 10.0
    final = p[lufs(p) > max(gate, -70.0)]
    return float(lufs(final.mean())), p


def db(v):
    return 20.0 * math.log10(max(float(v), 1e-9))


def write_wav(path, pcm):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(np.ascontiguousarray(pcm, "<i2").tobytes())


def process(track, source, target, ceiling, declick_ms, declick_threshold):
    start, end = seconds(track["start"]), seconds(track["end"])
    a, b = int(round(start * RATE)), int(round(end * RATE))
    x = np.array(source[a:b], np.float64)
    for key in ("fade_in_ms", "fade_out_ms"):
        n = int(round(track.get(key, 0) * RATE / 1000.0))
        if n:
            ramp = np.sin(np.linspace(0.0, np.pi / 2, n)) ** 2
            if key == "fade_in_ms":
                x[:n] *= ramp[:, None]
            else:
                x[-n:] *= ramp[::-1, None]
    loud, power = integrated(x)
    peak = float(np.abs(x).max())
    gain = target - loud
    limited = False
    if db(peak) + gain > ceiling:
        gain, limited = ceiling - db(peak), True
    y = x * 10.0 ** (gain / 20.0)
    declicked = []
    for key, sign in (("fade_in_ms", 1), ("fade_out_ms", -1)):
        if key in track:                                                   # set by hand in the manifest
            continue
        n2, n = int(0.002 * RATE), int(round(declick_ms * RATE / 1000.0))
        seg = y[:n2] if sign > 0 else y[-n2:]
        if db(np.abs(seg).max()) > declick_threshold:
            ramp = np.sin(np.linspace(0.0, np.pi / 2, n)) ** 2
            if sign > 0:
                y[:n] *= ramp[:, None]
            else:
                y[-n:] *= ramp[::-1, None]
            declicked.append(key[:-3])
    rng = np.random.default_rng(zlib.crc32(track["id"].encode()))
    noise = rng.random(y.shape) - rng.random(y.shape)                      # TPDF, +-1 LSB
    pcm = np.rint(y * 32768.0 + noise)
    clipped = int((np.abs(pcm) > 32767).sum())
    pcm = np.clip(pcm, -32768, 32767).astype(np.int16)
    out = pcm.astype(np.float64) / 32768.0
    loud_out, power_out = integrated(out)
    short = lufs(np.convolve(power_out, np.ones(30) / 30.0, "valid")) if len(power_out) >= 30 else lufs(power_out)    # ~3 s
    edge = int(0.005 * RATE)
    record = {
        "id": track["id"], "source": track["source"], "start": clock(start), "end": clock(end), "start_sample": a, "end_sample": b,
        "seconds": round((b - a) / RATE, 3), "gain_db": round(gain, 3), "gain_limited_by_peak_ceiling": limited, "clipped_samples": clipped,
        "source_integrated_lufs": round(loud, 2), "integrated_lufs": round(loud_out, 2),
        "momentary_max_lufs": round(float(lufs(power_out).max()), 1), "short_term_max_lufs": round(float(short.max()), 1),
        "short_term_p10_lufs": round(float(np.percentile(short, 10)), 1), "loudness_range_p95_p10_lu": round(float(np.percentile(short, 95) - np.percentile(short, 10)), 1),
        "sample_peak_dbfs": round(db(np.abs(out).max()), 2),
        "first_5ms_peak_dbfs": round(db(np.abs(out[:edge]).max()), 1), "last_5ms_peak_dbfs": round(db(np.abs(out[-edge:]).max()), 1),
        "declick": declicked,
    }
    return pcm, record


def read_wav(path):
    with wave.open(str(path), "rb") as w:
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, 2)


def qa_clips(manifest, waves, out):
    """Listening clips: each cut as 6 s of the song that ends + 1 s of silence + 6 s of the song that starts, and 12 s around each documented within-song break."""
    qa = out / "QA"
    qa.mkdir(parents=True, exist_ok=True)
    tracks = manifest["tracks"]
    gap = np.zeros((RATE, 2), np.int16)
    count = 0
    for prev, cur in zip(tracks, tracks[1:]):
        if prev["source"] != cur["source"]:
            continue
        a, b = read_wav(waves / (prev["id"] + ".wav")), read_wav(waves / (cur["id"] + ".wav"))
        write_wav(qa / ("Seam_%s_to_%s.wav" % (prev["id"], cur["id"])), np.concatenate([a[-6 * RATE:], gap, b[:6 * RATE]]))
        count += 1
    for br in manifest.get("within_song_breaks", []):
        t = seconds(br["at"])
        for track in tracks:
            if track["source"] == br["source"] and seconds(track["start"]) <= t < seconds(track["end"]):
                x = read_wav(waves / (track["id"] + ".wav"))
                centre = int((t - seconds(track["start"])) * RATE)
                clip = x[max(0, centre - 6 * RATE):centre + 6 * RATE]
                write_wav(qa / ("Break_%s_%s.wav" % (track["id"], clock(t).replace(":", "-").replace(".", "_")[2:])), clip)
                count += 1
    print("QA: %d clips in %s" % (count, qa))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--manifest", type=Path, default=HERE / "CuratedPlaylist.json")
    parser.add_argument("--source-dir", type=Path, help="directory containing the original compilation files")
    parser.add_argument("--out", type=Path, default=ROOT / "Saved/MenuMusic/Curated")
    parser.add_argument("--only", nargs="*", default=[], help="track ids to process (default: all)")
    parser.add_argument("--check", action="store_true", help="measure and validate without writing WAVs")
    parser.add_argument("--qa", action="store_true", help="also write listening clips (seams, within-song breaks) from the rendered WAVs")
    parser.add_argument("--ffmpeg")
    args = parser.parse_args()

    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    target, ceiling = manifest.get("target_lufs", -17.0), manifest.get("peak_ceiling_dbfs", -1.0)
    ids = [t["id"] for t in manifest["tracks"]]
    assert len(set(ids)) == len(ids), "duplicate track ids"
    assert all(i.isascii() and all(c.isalnum() or c == "_" for c in i) for i in ids), "ids must be ASCII letters, digits and underscores"
    waves = args.out / "Waves"
    if not args.check:
        waves.mkdir(parents=True, exist_ok=True)
    ffmpeg = find_ffmpeg(args.ffmpeg)

    records, by_source = [], {}
    for t in manifest["tracks"]:
        if args.only and t["id"] not in args.only:
            continue
        by_source.setdefault(t["source"], []).append(t)
    source_dir = args.source_dir
    if source_dir is None:
        candidates = ROOT / "Saved/MenuMusic/Candidates"
        source_dir = candidates / "curated_list"
        if by_source and not source_dir.is_dir():
            matches = [folder for folder in candidates.glob("*/")
                       if all((folder / name).is_file() for name in by_source)]
            if len(matches) != 1:
                parser.error("pass --source-dir with the directory containing the compilation files")
            source_dir = matches[0]
    for name, tracks in by_source.items():
        path = source_dir / name
        expected = manifest["sources"][name].get("sha256") if name in manifest.get("sources", {}) else None
        digest = sha256(path)
        if expected and digest != expected:
            sys.exit("%s: sha256 %s does not match the manifest (%s)" % (name, digest, expected))
        print("decoding", name, flush=True)
        source = decode(ffmpeg, path)
        for t in tracks:
            pcm, record = process(t, source, target, ceiling, manifest.get("declick_ms", 8), manifest.get("declick_threshold_dbfs", -50.0))
            assert 0 <= record["start_sample"] < record["end_sample"] <= len(source), "%s runs outside its source" % t["id"]
            record["wav_sha256"] = hashlib.sha256(np.ascontiguousarray(pcm, "<i2").tobytes()).hexdigest()
            if not args.check:
                write_wav(waves / (t["id"] + ".wav"), pcm)
                record["file_bytes"] = (waves / (t["id"] + ".wav")).stat().st_size
                record["file_sha256"] = sha256(waves / (t["id"] + ".wav"))
            records.append(record)
            print("  %-12s %s  %7.2f s  gain %+6.2f dB  %6.2f LUFS  peak %6.2f dBFS%s" % (
                t["id"], record["start"], record["seconds"], record["gain_db"], record["integrated_lufs"], record["sample_peak_dbfs"],
                "  (peak-limited)" if record["gain_limited_by_peak_ceiling"] else ""), flush=True)
        del source

    order = {i: n for n, i in enumerate(ids)}
    records.sort(key=lambda r: order[r["id"]])
    args.out.mkdir(parents=True, exist_ok=True)
    report = {"target_lufs": target, "peak_ceiling_dbfs": ceiling, "sample_rate": RATE, "ffmpeg": subprocess.run([ffmpeg, "-version"], capture_output=True, text=True).stdout.splitlines()[0],
              "tracks": records, "total_seconds": round(sum(r["seconds"] for r in records), 3)}
    (args.out / "RenderManifest.json").write_text(json.dumps(report, indent=1) + "\n", encoding="utf-8")
    lines = ["| id | start | seconds | gain dB | LUFS | short-term max | sample peak | first/last 5 ms | de-click |", "|---|---|---|---|---|---|---|---|---|"]
    for r in records:
        lines.append("| %s | %s | %.2f | %+.2f | %.2f | %.1f | %.2f | %.0f / %.0f dBFS | %s |" % (
            r["id"], r["start"], r["seconds"], r["gain_db"], r["integrated_lufs"], r["short_term_max_lufs"], r["sample_peak_dbfs"], r["first_5ms_peak_dbfs"], r["last_5ms_peak_dbfs"], ", ".join(r["declick"]) or "-"))
    (args.out / "QA.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("%d tracks, %.1f s total" % (len(records), report["total_seconds"]))
    if args.qa and not args.check:
        qa_clips(manifest, waves, args.out)


if __name__ == "__main__":
    main()
