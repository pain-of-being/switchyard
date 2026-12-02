"""Compare two pilots against identical opponents, using paired fixtures as sampling units."""
import argparse
import csv
import random
from collections import defaultdict
from pathlib import Path
from statistics import fmean

from analyze_canyon_doctrine import identity, quantile


def read_games(path):
    matches = {}
    with path.open(newline="") as stream:
        for row in csv.DictReader(stream):
            key = int(row["size"]), row["seed"], int(row["a_slot"])
            if key in matches or row["result"] not in {"win", "loss", "draw"}:
                raise ValueError(f"Invalid or duplicate match in {path}: {key}")
            matches[key] = row
    if not matches:
        raise ValueError(f"No matches in {path}")
    return matches


def matched(reference, candidate):
    if reference.keys() != candidate.keys():
        raise ValueError("Competitors played different schedules")
    by_size = defaultdict(dict)
    for (size, seed, slot), row in reference.items():
        if slot != 0:
            if slot != 1 or (size, seed, 0) not in reference:
                raise ValueError(f"Incomplete fixture {seed}")
            continue
        keys = [(size, seed, 0), (size, seed, 1)]
        for k in keys:
            if (k not in reference or identity(reference[k]) != identity(row)
                    or identity(candidate[k]) != identity(row)
                    or reference[k]["spec_b"] != candidate[k]["spec_b"]
                    or reference[k]["spec_b"] != row["spec_b"]):
                raise ValueError(f"Roster, spawns, clock or opponent differ for {seed}")
        by_size[size][seed] = (fmean(reference[k]["result"] == "win" for k in keys),
                               fmean(candidate[k]["result"] == "win" for k in keys))
    return by_size


def summary(pairs, resamples):
    # The same draw indexes both pilots. A draw awards neither pilot an outright win.
    changes = [new - old for old, new in pairs]
    rng = random.Random(782123)
    boot = sorted(fmean(rng.choices(changes, k=len(changes))) for _ in range(resamples))
    return (len(pairs), 100 * fmean(old for old, new in pairs),
            100 * fmean(new for old, new in pairs), 100 * fmean(changes),
            100 * quantile(boot, .025), 100 * quantile(boot, .975))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--opponent", nargs=3, action="append", required=True,
                        metavar=("LABEL", "REFERENCE_CSV", "CANDIDATE_CSV"))
    parser.add_argument("--resamples", type=int, default=4000)
    args = parser.parse_args()
    if args.resamples < 1:
        parser.error("--resamples must be positive")
    panel = {}
    for label, ref, candidate in args.opponent:
        if label in panel:
            parser.error(f"Duplicate opponent {label}")
        panel[label] = matched(read_games(Path(ref)), read_games(Path(candidate)))
    print("| Opponent | Size | Fixture pairs | Reference wins % | Candidate wins % | Change, pp (95% CI) |")
    print("|---|---:|---:|---:|---:|---:|")
    def emit(label, size, pairs):
        n, old, new, diff, low, high = summary(pairs, args.resamples)
        print(f"| {label} | {size}v{size} | {n} | {old:.1f} | {new:.1f} | {diff:+.1f} ({low:+.1f}, {high:+.1f}) |")
    first = next(iter(panel.values()))
    for size, schedule in sorted(first.items()):
        for label, data in panel.items():
            if data.keys() != first.keys() or data[size].keys() != schedule.keys():
                raise ValueError("Fixed opponents have different fixture schedules")
            emit(label, size, list(data[size].values()))
        if len(panel) > 1:
            pooled = [tuple(fmean(data[size][seed][i] for data in panel.values())
                            for i in (0, 1)) for seed in schedule]
            emit("Equal-weight fixed panel", size, pooled)


if __name__ == "__main__":
    main()
