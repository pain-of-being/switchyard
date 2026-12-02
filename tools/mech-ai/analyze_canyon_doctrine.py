"""Summarize a --behavior arena CSV, optionally with a matched symmetric control."""
import argparse
import csv
import random
import statistics
from collections import defaultdict


def load(path):
    groups = defaultdict(lambda: defaultdict(list))
    with open(path, newline="") as file:
        for row in csv.DictReader(file):
            groups[int(row["size"])][int(row["fixture"])].append(row)
    if not groups:
        raise ValueError(f"Empty CSV: {path}")
    for fixtures in groups.values():
        for pair in fixtures.values():
            pair.sort(key=lambda row: int(row["a_slot"]))
            if [r["a_slot"] for r in pair] != ["0", "1"] or identity(pair[0]) != identity(pair[1]):
                raise ValueError(f"Bad side swap: {pair[0]}")
    return groups


def identity(row):
    return row["seed"], row["start"], row["fixture_hash"], row.get("time_limit_s")


def quantile(sorted_values, p):
    k = (len(sorted_values) - 1) * p
    lo = int(k)
    return sorted_values[lo] + (sorted_values[min(lo + 1, len(sorted_values) - 1)] - sorted_values[lo]) * (k - lo)


def interval(values):
    if len(values) < 2:
        return "n/a"
    values.sort()
    return f"[{quantile(values, 0.025):.2f}, {quantile(values, 0.975):.2f}]"


# Each observation is (numerator, denominator), summed within a fixture before resampling.
def sum_pair(pair, numerator, denominator=None):
    return (sum(float(numerator(r)) for r in pair),
            sum(float(denominator(r)) for r in pair) if denominator else len(pair))


def ratios(data, draws, scale):
    def ratio(ns, ds):
        return scale * ns / ds if ds else None

    return (ratio(sum(x[0] for x in data), sum(x[1] for x in data)),
            [ratio(sum(data[i][0] for i in draw), sum(data[i][1] for i in draw)) for draw in draws])


def render(x):
    return f"{x:.2f}" if x is not None else "n/a"


# Only resamples with a denominator on both arms can contribute to a conditional difference.
def compare(label, data_a, data_b, draws, scale, show_opportunities=False):
    a, reps_a = ratios(data_a, draws, scale)
    b, reps_b = ratios(data_b, draws, scale)
    diff = a - b if a is not None and b is not None else None
    enough_fixtures = min(sum(d > 0 for _, d in side) for side in (data_a, data_b)) >= 2
    ci = (interval([x - y for x, y in zip(reps_a, reps_b) if x is not None and y is not None])
          if enough_fixtures else "n/a")
    exposure = (f" ({sum(x[1] for x in data_a):g} / {sum(x[1] for x in data_b):g})"
                if show_opportunities else "")
    print(f"| {label}{exposure} | {render(a)} | {render(b)} | {render(diff)} {ci} |")


def summarize(size, fixtures, controls, resamples):
    ids = sorted(fixtures)
    if controls is not None:
        # A control may be a prespecified smaller subset of the independent fixtures.
        common = sorted(fixtures.keys() & controls.keys())
        if not common:
            raise ValueError(f"No matching control fixtures, {size}v{size}")
        for key in common:
            if any(r["spec_a"] != r["spec_b"] for r in controls[key]):
                raise ValueError(f"Reference pilot specs differ, fixture {key}")
            if identity(controls[key][0]) != identity(fixtures[key][0]):
                raise ValueError(f"Control time limit, spawns, seed or fits disagree, fixture {key}, {size}v{size}")

    rng = random.Random(418101 + size)
    def bootstrap(n):
        return [rng.choices(range(n), k=n) for _ in range(resamples)]
    draws = bootstrap(len(ids))
    pairs = [fixtures[i] for i in ids]
    rows = [r for pair in pairs for r in pair]
    w, d, l = (sum(r["result"] == s for r in rows) for s in ("win", "draw", "loss"))
    print(f"\n## {size}v{size}\n")
    print(f"{len(pairs)} paired fixtures, {w} A wins, {d} draws, {l} B wins.")
    def wins(p, outcome):
        return sum_pair(p, lambda r: r["result"] == outcome)
    a_wins = [wins(p, "win") for p in pairs]
    b_wins = [wins(p, "loss") for p in pairs]
    a, reps = ratios(a_wins, draws, 100)
    print(f"A win rate {render(a)}%, paired-fixture bootstrap 95% interval {interval(reps)}%.\n")
    print("| Measure | A | B | A minus B and 95% interval |\n|---|---:|---:|---:|")
    compare("Team wins (%)", a_wins, b_wins, draws, 100)
    metrics = [
        ("Damage per match", "damage", "", 1),
        ("Spotting assist damage per match", "spot", "", 1),
        ("Friendly damage per match", "friendly", "", 1),
        ("Survivors per match", "alive", "", 1),
        ("Higher ground (% of pilot samples)", "high_ground_n", "spatial_n", 100),
        ("Slow slope clusters (% of slope samples)", "slow_cluster_n", "slope_n", 100),
        ("Unsupported approach (% of nonlight advances)", "unsupported_n", "advance_n", 100),
        ("Nonlight engagement drought (% of combat pilot-seconds)", "nonlight_dry_s", "nonlight_combat_s", 100),
        ("Jager dry peeks (% of completed brief exposures)", "jager_dry_peeks", "jager_peeks", 100),
        ("Returned fire (% of directed enemy bursts)", "replies", "reply_windows", 100),
    ]
    if "a_group_advance_n" in rows[0]:
        metrics.extend([
            ("Unsupported approach with teammates alive (%)", "unsupported_group_n", "group_advance_n", 100),
            ("Advanced on a fresh track while leading (%)", "lead_advance_n", "lead_track_n", 100),
        ])
    for label, num, den, scale in metrics:
        def observations(prefix):
            return [sum_pair(p, lambda r: r[prefix + num],
                             (lambda r: r[prefix + den]) if den else None) for p in pairs]
        compare(label, observations("a_"), observations("b_"), draws, scale, bool(den))

    duels = sum(int(r["reached_duel"]) for r in rows)
    duel_timeout = sum(int(r["timeout"]) for r in rows if r["reached_duel"] == "1")
    timeouts = sum(int(r["timeout"]) for r in rows)
    print(f"\n{timeouts}/{len(rows)} matches timed out. {duels} reached 1v1, including {duel_timeout} that timed out.")
    if duels:
        durations = [float(r["duel_s"]) for r in rows if r["reached_duel"] == "1"]
        print(f"Observed 1v1 duration averaged {statistics.mean(durations):.2f} s (median {statistics.median(durations):.2f} s).")
    if controls is not None:
        ctrl_draws = bootstrap(len(common))
        print(f"\nMatched symmetric control covers {len(common)} fixtures.\n")
        print("| Match measure | Candidate matchup | Control matchup | Difference and 95% interval |\n|---|---:|---:|---:|")
        for name, key, den, scale in [
            ("Timeout (%)", "timeout", "", 100),
            ("Reached 1v1 (%)", "reached_duel", "", 100),
            ("1v1 seconds per match, including zero", "duel_s", "", 1),
            ("Observed seconds per match reaching 1v1", "duel_s", "reached_duel", 1),
        ]:
            def values(lookup):
                return [sum_pair(lookup[i], lambda r: r[key], (lambda r: r[den]) if den else None) for i in common]
            compare(name, values(fixtures), values(controls), ctrl_draws, scale, bool(den))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv")
    parser.add_argument("--reference", help="symmetric control CSV with the same schedule and time limit")
    parser.add_argument("--resamples", type=int, default=2000)
    args = parser.parse_args()
    if args.resamples < 2:
        parser.error("--resamples must be >= 2")
    groups = load(args.csv)
    controls = load(args.reference) if args.reference else {}
    print("Intervals resample side-swapped fixture pairs. Rate differences are percentage points. "
          "Parentheses show denominators for A / B. Counts of pilot samples and shots are descriptive. "
          "Duel durations include time on the clock through elimination or timeout.")
    for size in sorted(groups):
        if args.reference and size not in controls:
            parser.error(f"missing {size}v{size} in reference")
        summarize(size, groups[size], controls.get(size), args.resamples)


if __name__ == "__main__":
    main()
