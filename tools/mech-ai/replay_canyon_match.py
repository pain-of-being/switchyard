#!/usr/bin/env python3
"""Replay one recorded Canyon match from its fixture and verify every event.

Example: python3 tools/mech-ai/replay_canyon_match.py path/to/arena path/to/8v8-f3-a1.jsonl
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile


def open_record(path):
    return gzip.open(path, "rb") if path.suffix == ".gz" else path.open("rb")


def fingerprint(path):
    # Same unsigned FNV-1a-64 fingerprint as the portable arena binary. The replay
    # also verifies its result and the entire JSON event stream using SHA-256.
    value = 14695981039346656037
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1048576), b""):
            for byte in chunk:
                value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return f"{value:016x}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arena", type=Path, help="the original trusted arena executable")
    parser.add_argument("record", type=Path, help="one complete private .jsonl or .jsonl.gz file")
    args = parser.parse_args()
    with open_record(args.record) as record:
        header = json.loads(record.readline())
    if header["type"] != "match" or header.get("schema") != 1:
        parser.error("expected a schema-1 Canyon match record")
    arena = args.arena.resolve(strict=True)
    for asset in header["assets"]:
        path = arena if asset["role"] == "arena" else Path(asset["path"])
        if path.stat().st_size != asset["bytes"] or fingerprint(path) != asset["fnv1a64"]:
            parser.error(f"{asset['role']} fingerprint differs at {path}")

    # Reconstruct the arena invocation rather than executing arbitrary command text from the log.
    # Use the recorded working directory so relative policy/doctrine inputs resolve identically.
    paths = {a["role"]: a["path"] for a in header["assets"]}
    recorded = header["replay_argv"]
    if len(recorded) not in (12, 13) or recorded[12:] not in ([], ["--starts=mixed"]) or \
            Path(header["cwd"], recorded[1]).absolute() != Path(paths["map"]) or \
            Path(header["cwd"], recorded[2]).absolute() != Path(paths["geometry"]):
        parser.error("recorded arena arguments and input manifest disagree")
    size, fixture, slot = (int(header[key]) for key in ("size", "fixture", "a_slot"))
    if not 1 <= size <= 12 or fixture < 0 or slot not in (0, 1):
        parser.error("invalid fixture identity")
    cmd = [str(arena), recorded[1], recorded[2], str(size), "1", str(int(header["base_seed"])), "1",
           header["spec_a"], header["spec_b"], f"--seconds={float(header['time_limit_s']):.17g}",
           f"--fixture-start={fixture}", "--behavior", *recorded[12:]]
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "replay"
        subprocess.run([*cmd, "--record-dir=" + str(out)], check=True, cwd=header["cwd"], stdout=subprocess.DEVNULL)
        other = out / f"{size}v{size}-f{fixture}-a{slot}.jsonl"
        # Header contains the binary's absolute path, so require the same executable location for byte identity.
        digest = hashlib.sha256()
        rows = 0
        last = b""
        with open_record(args.record) as source, other.open("rb") as replay:
            for rows, line in enumerate(source, 1):
                if line != replay.readline():
                    raise SystemExit(f"Replay differs on JSONL line {rows}. Compare the original binary, inputs and working directory.")
                digest.update(line)
                last = line
            if replay.readline() or not last or json.loads(last)["type"] != "result":
                raise SystemExit("Replay differs in length or the input is incomplete.")
    print(f"Verified {rows} identical JSONL rows, SHA-256 {digest.hexdigest()}")


if __name__ == "__main__":
    main()
