#!/usr/bin/env python3
"""Run paired Elite Canyon duels or the ten-chassis fit screen against this checkout."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
LASERBOAT = "TBR 2xcLPL 4xcERML"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("duel", "fits"))
    parser.add_argument("--out", required=True, type=Path, help="new directory for results and input receipts")
    parser.add_argument("--assets", type=Path, default=ROOT / "Content/CanyonAI",
                        help="directory holding canyon_tactical_map.bin, canyon_geometry.bin and pilot.bin")
    parser.add_argument("--policy", type=Path, help="focal neural pilot; also flies all opponents in the fit study")
    parser.add_argument("--opponent", help="duel opponent policy file or 'scripted' for the v2 teacher (default: asset pilot.bin)")
    parser.add_argument("--fit", help="focal roster name in duel mode (default: Timber Wolf laserboat)")
    parser.add_argument("--opponent-fit", help="opposing roster name in duel mode (default: focal build)")
    parser.add_argument("--seed", type=int, default=26751000, help="first screen or duel fixture key")
    parser.add_argument("--pairs", type=int, default=32, help="two mirrored games per pair")
    parser.add_argument("--confirm-seed", type=int, default=26761000, help="first fresh confirmation fixture for fit study")
    parser.add_argument("--confirm-pairs", type=int, default=64, help="pairs per selected challenger in fit study")
    parser.add_argument("--seconds", type=int, default=600, help="match clock limit")
    parser.add_argument("--threads", type=int, default=min(4, os.cpu_count() or 1))
    args = parser.parse_args()
    if not 0 < args.pairs <= 1000000 or not 0 < args.confirm_pairs <= 1000000 or not 1 <= args.threads <= 64 or args.seconds <= 0:
        parser.error("use 1–1,000,000 pairs, 1–64 threads and a positive clock limit")
    if not 0 <= args.seed <= 2**64 - args.pairs or not 0 <= args.confirm_seed <= 2**64 - args.confirm_pairs:
        parser.error("fixture keys must fit in uint64")
    if args.mode == "fits":
        if args.fit or args.opponent_fit or args.opponent:
            parser.error("--fit, --opponent-fit and --opponent apply to duel mode")
        if max(args.seed, args.confirm_seed) < min(args.seed + args.pairs, args.confirm_seed + args.confirm_pairs):
            parser.error("screen and confirmation fixture ranges overlap")
    return args


def sources(command, targets):
    rules = subprocess.check_output([*command, "-MM", "-MT", "target", *targets], cwd=ROOT, text=True)
    paths = {value for line in rules.replace("\\\n", " ").splitlines()
             for value in shlex.split(line.split(":", 1)[1])}
    paths.add(str(Path(__file__).resolve().relative_to(ROOT)))
    return {value: digest(ROOT / value) for value in sorted(paths)}


def read_csv(path):
    with path.open(newline="") as handle:
        return list(csv.DictReader(handle))


def scores(path, fits, pairs):
    counts = {}
    for row in read_csv(path):
        key = int(row["id"])
        stats = counts.setdefault(key, [0, 0, 0, 0])
        if (int(row["pair"]), int(row["side"])) != divmod(stats[3], 2):
            raise ValueError(f"incomplete or out-of-order fixture in {path}, fit {key}")
        stats[1 - int(row["outcome"])] += 1  # win, draw, loss
        stats[3] += 1
    if any(n != 2 * pairs for _, _, _, n in counts.values()):
        raise ValueError(f"incomplete panel in {path}")
    return {key: {"id": key, "stock": fits[key]["stock"], "tweak": fits[key]["tweak"],
                  "wins": w, "draws": d, "losses": l, "win_fraction": w / n}
            for key, (w, d, l, n) in counts.items()}


def main():
    args = arguments()
    out = args.out.resolve()
    if out.exists():
        raise SystemExit(f"Output directory already exists: {out}")
    out.parent.mkdir(parents=True, exist_ok=True)
    assets = args.assets.resolve(strict=True)
    mapfile = assets / "canyon_tactical_map.bin"
    geometry = assets / "canyon_geometry.bin"
    actor = (args.policy or assets / "pilot.bin").resolve(strict=True)
    scripted = args.opponent == "scripted"
    if args.mode == "fits":
        opponent = actor
    elif not scripted:
        opponent = Path(args.opponent or assets / "pilot.bin").resolve(strict=True)
    else:
        opponent = None
    inputs = {"map": mapfile, "geometry": geometry, "focal_policy": actor}
    if opponent is not None:
        inputs["opponent_policy"] = opponent
    assets_used = {key: {"path": str(path), "sha256": digest(path)} for key, path in inputs.items()}

    # Compile against the working sources on every invocation, including uncommitted changes.
    cc = [os.environ.get("CXX", "g++"), "-std=c++17", "-O3", "-march=native", "-pthread", "-ISource/MechPrototype"]
    units = ["tools/mech-ai/duels/duel_bench.cpp", "Source/MechPrototype/ChassisModel.cpp"]
    hashes = sources(cc, units)
    with tempfile.TemporaryDirectory(dir=out.parent) as temp:
        work = Path(temp)
        exe = work / "duel_bench"
        subprocess.run([*cc, *units, "-o", str(exe)], cwd=ROOT, check=True)
        if hashes != sources(cc, units):
            raise RuntimeError("Canyon source changed during compilation; rerun with a consistent checkout")
        result = work / "results"
        result.mkdir()

        def run_panel(filename, pairs, seed, ids=()):
            fit = args.fit or LASERBOAT
            cmd = [exe, args.mode, mapfile, geometry, actor, opponent or "scripted", fit,
                   args.opponent_fit or fit, pairs, seed, args.threads, args.seconds,
                   result / filename, work / "fits.csv", ",".join(map(str, ids))]
            subprocess.run(list(map(str, cmd)), check=True)
            if (result / "fits.csv").exists():
                if digest(result / "fits.csv") != digest(work / "fits.csv"):
                    raise RuntimeError("fit definitions changed between panels")
            else:
                (work / "fits.csv").replace(result / "fits.csv")

        run_panel("matches.csv", args.pairs, args.seed)
        fits = {int(row["id"]): row for row in read_csv(result / "fits.csv")}
        screen = scores(result / "matches.csv", fits, args.pairs)
        if screen.keys() != fits.keys():
            raise RuntimeError("missing screen fits")
        panels = {"screen" if args.mode == "fits" else "duel": screen}
        if args.mode == "fits":
            candidates = {}
            for row in screen.values():
                if row["tweak"] != "stock control":
                    candidates.setdefault(row["stock"], []).append(row)
            if len(candidates) != 10:
                raise RuntimeError("a study chassis has no deployable challenger")
            ids = [max(group, key=lambda r: (r["wins"], -r["losses"], -r["id"]))["id"]
                   for group in candidates.values()]
            run_panel("confirmation.csv", args.confirm_pairs, args.confirm_seed, ids)
            confirmed = scores(result / "confirmation.csv", fits, args.confirm_pairs)
            if set(ids) != confirmed.keys():
                raise RuntimeError("missing confirmation fits")
            panels["confirmation"] = confirmed
        with (result / "summary.csv").open("w", newline="") as handle:
            writer = csv.DictWriter(handle, fieldnames=["panel", "id", "stock", "tweak", "wins", "draws", "losses", "win_fraction"])
            writer.writeheader()
            for panel, rows in panels.items():
                for row in rows.values():
                    writer.writerow({"panel": panel, **row})
        if any(digest(inputs[key]) != entry["sha256"] for key, entry in assets_used.items()):
            raise RuntimeError("input asset changed during the trial")
        manifest = {"mode": args.mode, "arguments": {k: str(v) if isinstance(v, Path) else v for k, v in vars(args).items()},
                    "inputs": assets_used, "compiler": subprocess.check_output([cc[0], "--version"], text=True).splitlines()[0],
                    "compile_command": [*cc, *units, "-o", "duel_bench"], "executable_sha256": digest(exe),
                    "source_sha256": hashes, "elite": True, "team_radio": False, "team_directives": False}
        (result / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        result.rename(out)
    print(f"Results: {out}")


if __name__ == "__main__":
    main()
