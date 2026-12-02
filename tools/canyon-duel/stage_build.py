#!/usr/bin/env python3
"""Stage a packaged Windows game tree for the Canyon duel host, in the private project bucket only.

    stage_build.py stock <tree>                         upload the tree's shared content ahead of time
    stage_build.py release <tree> --arguments "..."     upload what is missing, then switch the host to this build

Files go up once, as deployments/canyon-duel/blobs/<sha256>. A release is a private file list over those blobs
(game/<version>.json) and, written last, server.json, which the host reads at boot. Saved/ folders, debug symbols and
anything credential-like never leave this machine, and a release whose executable lacks the ticket admission code is
refused, so the host can never run an open server. Set AWS to a CLI wrapper and SWITCHYARD_BUCKET to the bucket.
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

PREFIX = "deployments/canyon-duel"
EXECUTABLE = "MechPrototype/Binaries/Win64/MechPrototype.exe"
# A stock upload leaves out the files every new build replaces.
REPLACED = {EXECUTABLE, "BuildManifest.json", "MechPrototype/BuildInfo.txt"}
PRIVATE = ("credential", "token", ".pem", ".pfx", ".key", "secret")
# The admission code's own log text (UTF-16 in a Windows build), proving the executable checks tickets.
ADMISSION = ["Duel admission | admitted".encode("utf-16-le"), "SWITCHYARD_DUEL_VERIFIER".encode("utf-16-le")]


def aws(*args, capture=True):
    command = [os.environ.get("AWS", "aws"), *args]
    return subprocess.run(command, check=True, text=True, capture_output=capture).stdout


def files(tree, symbols):
    for path in sorted(p for p in tree.rglob("*") if p.is_file()):
        rel = path.relative_to(tree).as_posix()
        if "Saved" in path.relative_to(tree).parts or (path.suffix.lower() == ".pdb" and not symbols):
            continue
        if any(word in rel.lower() for word in PRIVATE):
            sys.exit(f"refusing to stage {rel}: it looks like private material")
        yield rel, path


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 22), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def present(bucket):
    keys = json.loads(aws("s3api", "list-objects-v2", "--bucket", bucket, "--prefix", f"{PREFIX}/blobs/",
                          "--query", "Contents[].Key", "--output", "json") or "null") or []
    return {key.rsplit("/", 1)[1] for key in keys}


def upload(bucket, listing, dry_run):
    have = present(bucket)
    missing = {digest: path for rel, (path, digest) in listing.items() if digest not in have}
    size = sum(path.stat().st_size for path in missing.values())
    print(f"{len(listing)} files, {len(missing)} new blobs ({size / 2**20:.0f} MB) to upload", flush=True)
    for digest, path in sorted(missing.items(), key=lambda item: item[1].stat().st_size):
        if dry_run:
            continue
        aws("s3", "cp", str(path), f"s3://{bucket}/{PREFIX}/blobs/{digest}", "--only-show-errors", "--no-progress")
        print(f"  uploaded {path.name} ({path.stat().st_size / 2**20:.1f} MB)", flush=True)


def put_json(bucket, key, value):
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as stream:
        json.dump(value, stream, indent=1, sort_keys=True)
    try:
        aws("s3", "cp", stream.name, f"s3://{bucket}/{key}", "--only-show-errors", "--content-type", "application/json")
    finally:
        os.unlink(stream.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["stock", "release"])
    parser.add_argument("tree", type=Path)
    parser.add_argument("--executable", default=EXECUTABLE, help="server executable, relative to the tree")
    parser.add_argument("--arguments", help="server command line before the host's -port and -abslog (release)")
    parser.add_argument("--symbols", action="store_true", help="include .pdb files")
    parser.add_argument("--dry-run", action="store_true")
    options = parser.parse_args()
    bucket = os.environ.get("SWITCHYARD_BUCKET") or sys.exit("Set SWITCHYARD_BUCKET to the project bucket name")
    tree = options.tree.resolve()
    if not tree.is_dir():
        sys.exit(f"{tree} is not a folder")

    listing = {}
    for rel, path in files(tree, options.symbols):
        if options.mode == "stock" and rel in REPLACED:
            continue
        listing[rel] = (path, sha256(path))

    if options.mode == "release":
        if not options.arguments:
            sys.exit("a release needs --arguments, e.g. the map URL with ?listen and the duel host flags")
        if options.executable not in listing:
            sys.exit(f"{options.executable} is not in {tree}")
        image = listing[options.executable][0].read_bytes()
        if not all(marker in image for marker in ADMISSION):
            sys.exit(f"{options.executable} has no RangeDuelAdmission code; refusing to host it")
        del image
    upload(bucket, listing, options.dry_run)
    if options.mode == "stock" or options.dry_run:
        return

    table = {rel: digest for rel, (path, digest) in listing.items()}
    version = hashlib.sha256((json.dumps(table, sort_keys=True) + options.arguments).encode()).hexdigest()[:12]
    put_json(bucket, f"{PREFIX}/game/{version}.json", {"files": table})
    put_json(bucket, f"{PREFIX}/server.json", {"admission": "RangeDuelAdmission", "version": version,
                                               "files": f"game/{version}.json", "executable": options.executable,
                                               "arguments": options.arguments})
    print(f"released {version}: the host runs it at its next boot (ops.sh wake, or a pilot's Join)")


if __name__ == "__main__":
    main()
