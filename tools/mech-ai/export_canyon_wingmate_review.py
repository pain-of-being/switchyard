"""Export a portable Canyon review with terrain and an optional initial match."""
import argparse
import array
import base64
import csv
import gzip
import json
import re
from pathlib import Path
import struct
import sys
import zlib


def terrain_image(path):
    """Shade the shipped gym survey, with higher terrain lighter and north (+Y) up."""
    with path.open("rb") as stream:
        magic, version, n, cell, origin, _, _ = struct.unpack("<8sIIffII", stream.read(32))
        if magic != b"CNYN2017" or version != 1 or not 64 <= n <= 4096:
            raise ValueError("Unsupported Canyon tactical map")
        floor = array.array("f")
        floor.fromfile(stream, n * n)
        if sys.byteorder != "little":
            floor.byteswap()
    rows = bytearray()
    for y in reversed(range(n)):
        rows.append(0)  # PNG row filter
        for x in range(n):
            i = y * n + x
            height = floor[i]
            slope = (height - floor[max(i - 1, y * n)]) / cell
            rows.append(max(14, min(104, round(42 + height / 650 + 13 * slope))))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 0, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    return dict(origin=origin, span=n * cell, image="data:image/png;base64," + base64.b64encode(png).decode())


def camera_subjects(manifest):
    raw = manifest.read_bytes()
    encoding = "utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
    changes = []
    last_time = -1.
    for row in csv.DictReader(raw.decode(encoding).splitlines()):
        time = float(row["game_time_sec"])
        mode = row["shot_mode"]
        seat = int(row["focal_seat"])
        if time < last_time:
            raise ValueError("Camera manifest game time moved backwards")
        last_time = time
        if not changes or (changes[-1]["seat"], changes[-1]["mode"]) != (seat, mode):
            changes.append(dict(t=time, seat=seat, mode=mode))
    return changes


def export(output, log=None, terrain=None, video=None, camera=None):
    page = Path(__file__).with_name("canyon_wingmate_review.html").read_text(encoding="utf-8")
    if video and (not log or not video.is_file() or video.resolve().parent != output.resolve().parent):
        raise ValueError("Place the matching movie beside the HTML and supply its match log")
    if camera and not video:
        raise ValueError("A camera manifest needs matching spectator footage")
    initial = None
    if log:
        opener = gzip.open if log.suffix == ".gz" else open
        with opener(log, "rt", encoding="utf-8-sig", errors="replace") as stream:
            # Preserve source line numbers without distributing unrelated engine diagnostics.
            event = re.compile(r"LogTemp: (?:Display|Warning|Error): Canyon")
            text = "\n".join(line.rstrip() if event.search(line) else "" for line in stream)
        initial = dict(name=log.name, text=text, video=video.name if video else None,
                       camera=camera_subjects(camera) if camera else [])
    for key, obj in (("embedded", initial), ("terrain", terrain_image(terrain) if terrain else None)):
        tag = f'<script type="application/json" id="{key}">'
        page = page.replace(tag + "null</script>", tag + json.dumps(obj).replace("<", r"\u003c") + "</script>")
    output.write_text(page, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--log", type=Path)
    parser.add_argument("--terrain", type=Path, default=Path(__file__).resolve().parents[2] / "Content/CanyonAI/canyon_tactical_map.bin")
    parser.add_argument("--video", type=Path, help="Matching same-clock movie beside the exported HTML")
    parser.add_argument("--camera", type=Path, help="FrameManifest.csv from the same capture")
    args = parser.parse_args()
    export(args.output, args.log, args.terrain, args.video, args.camera)
