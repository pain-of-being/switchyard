"""Run two compiled wingmate_skirmish_trials binaries on matched official drops.

python3 tools/mech-ai/wingmate_skirmish_compare.py /tmp/baseline /tmp/candidate \
    /tmp/wingmate-holdout --first-seed 910 --count 12

Each arm runs the identical lineup in both drop assignments. Paths, executable
and input hashes, seat CSVs, and per-team totals remain in the output folder.
"""

import argparse
import csv
import hashlib
import json
from pathlib import Path
import subprocess


def digest(path):
    with path.open("rb") as data:
        result = hashlib.sha256()
        for block in iter(lambda: data.read(1024 * 1024), b""):
            result.update(block)
        return result.hexdigest()


def summarize(path, seed, size, arm, swapped):
    with path.open(newline="") as data:
        rows = list(csv.DictReader(data))
    end = float(rows[-1]["t"])
    for team in range(2):
        first = {}
        alive_seconds = seen_seconds = tracked_seconds = stationary_exposed = 0
        contact_time = None
        final = []
        for row in rows:
            seat = int(row["seat"])
            if seat // size != team:
                continue
            t = float(row["t"])
            if t == end:
                final.append(row)
            if row["alive"] != "1" or row["contact"] != "1":
                continue
            if contact_time is None:
                contact_time = t
            if row["direct_target"] == "1":
                first.setdefault(seat, int(row["cover"]) > 0)
            # A terminal fraction is a snapshot, not an additional full second.
            if t == 0 or not t.is_integer():
                continue
            alive_seconds += 1
            seen_seconds += int(row["seenby"]) > 0
            tracked_seconds += int(row["trackedby"]) > 0
            stationary_exposed += int(row["seenby"]) >= 2 and abs(float(row["speed_mps"])) < 1
        if len(final) != size:
            raise ValueError(f"Missing terminal seats in {path}")
        yield dict(seed=seed, swap=int(swapped), arm=arm, team=team, end_s=end,
                   team_contact_s=contact_time, direct_contact_seats=len(first), supported_at_first_contact=sum(first.values()),
                   live_post_contact_s=alive_seconds, seen_s=seen_seconds, tracked_s=tracked_seconds,
                   stopped_in_multiple_sights_s=stationary_exposed, surviving=sum(int(r["alive"]) for r in final),
                   enemy_damage=round(sum(float(r["damage"]) for r in final), 3),
                   friendly_damage=round(sum(float(r["friendly_dmg"]) for r in final), 3),
                   travel_m=round(sum(float(r["travel_m"]) for r in final), 2),
                   ally_blocked_fire_s=round(sum(int(r["blocked_ticks"]) for r in final) / 30, 3))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--first-seed", type=int, required=True)
    parser.add_argument("--count", type=int, required=True)
    parser.add_argument("--team-size", type=int, choices=(8, 12), default=8)
    parser.add_argument("--seconds", type=int, default=100)
    parser.add_argument("--match-seconds", type=int, default=600)
    parser.add_argument("--data", type=Path, default=Path(__file__).resolve().parents[2] / "Content/CanyonAI")
    args = parser.parse_args()
    if args.first_seed < 0 or args.count < 1 or not 1 <= args.seconds <= args.match_seconds:
        parser.error("Require a nonnegative first seed, positive count, and a sample within the match clock")
    assets = [args.data / "canyon_tactical_map.bin", args.data / "canyon_geometry.bin"]
    executables = {"baseline": args.baseline.resolve(), "candidate": args.candidate.resolve()}
    inputs = {str(p.resolve()): digest(p) for p in [*assets, *executables.values()]}
    args.output.mkdir(parents=True, exist_ok=False)
    options = {k: str(v) if isinstance(v, Path) else v for k, v in vars(args).items()}
    manifest = {"options": options, "inputs_sha256": inputs, "arms": {k: str(v) for k, v in executables.items()}}
    (args.output / "inputs.json").write_text(json.dumps(manifest, indent=2) + "\n")
    with (args.output / "teams.csv").open("w", newline="") as table:
        writer = None
        for seed in range(args.first_seed, args.first_seed + args.count):
            for swapped in (False, True):
                for arm, exe in executables.items():
                    path = args.output / f"{seed}-swap{int(swapped)}-{arm}.csv"
                    cmd = [str(exe), *map(str, assets), str(seed), "--team-size", str(args.team_size),
                           "--seconds", str(args.seconds), "--match-seconds", str(args.match_seconds)]
                    if swapped:
                        cmd.append("--swap-rosters")
                    with path.open("w") as seats:
                        subprocess.run(cmd, stdout=seats, check=True)
                    for summary in summarize(path, seed, args.team_size, arm, swapped):
                        if writer is None:
                            writer = csv.DictWriter(table, fieldnames=summary)
                            writer.writeheader()
                        writer.writerow(summary)
                    table.flush()


if __name__ == "__main__":
    main()
