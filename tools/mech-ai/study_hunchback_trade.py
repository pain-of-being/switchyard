#!/usr/bin/env python3
"""Run matched Hunchback continuation panels and fit a site-balanced one-split policy."""
import argparse
import concurrent.futures
import csv
import gzip
import itertools
import json
import random
import statistics
import subprocess
from collections import Counter, defaultdict
from pathlib import Path

ARMS = {1: "stock", 2: "stand", 3: "pocket", 4: "survey_cycle", 5: "remembered_cycle", 6: "one_cycle"}
ACTIVE = (1, 5, 6)
GRID = {"remembered_m": (8, 15, 22, 30), "range_m": (225, 275, 325, 375), "heat": (.20, .35, .55), "ready": (.5,)}
TEXT_KEYS = {"site", "split", "enemy", "motor_exit"}
METRICS = ("dealt", "taken", "exposed", "seen", "alive", "starts", "personal_legal", "ray_on_enemy", "friendly",
           "group_frames", "max_group", "beam_s", "peak_heat", "returns", "repeeks", "covered_recycle_s", "ally_guard_frames",
           "ally_hazard_frames", "first_bank_gap_s", "elapsed", "score")
IDENTITY = ("site", "seed", "warm", "enemy", "mobile", "wing", "horizon", "heatgate", "readygate")


def read_rows(path):
    if path.is_dir():
        for file in sorted(path.glob("*.csv")):
            yield from read_rows(file)
        return
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt") as stream:
        for row in csv.DictReader(stream):
            converted = {key: value if key in TEXT_KEYS else float(value) for key, value in row.items()}
            converted["score"] = converted["dealt"] - converted["taken"] - converted["exposed"]
            yield converted


def cells(path):
    by_start = defaultdict(dict)
    for row in read_rows(path):
        key = tuple(row[k] for k in IDENTITY)
        arm = int(row["arm"])
        if arm in by_start[key]:
            raise ValueError(f"Duplicate continuation for {key}, arm {arm}")
        by_start[key][arm] = row
    if not by_start or any(set(start) != set(ARMS) for start in by_start.values()):
        raise ValueError("Incomplete matched continuation data")
    return list(by_start.values())


def site_mean(pairs):
    groups = defaultdict(list)
    for site, value in pairs:
        groups[site].append(value)
    return statistics.mean(statistics.mean(values) for values in groups.values())


def choose(model, start):
    return model["lower"] if not model["feature"] or start[5][model["feature"]] <= model["threshold"] else model["upper"]


def fit(starts):
    # Only the history controller's own heat, readiness, track range and visited cover distance are available.
    models = [dict(feature="", threshold=0, lower=arm, upper=arm) for arm in ACTIVE]
    for feature, thresholds in GRID.items():
        for threshold in thresholds:
            for low, high in itertools.permutations(ACTIVE, 2):
                # Every numerical branch must contain at least six distinct physical training locations.
                sets = [{s[1]["site"] for s in starts if (s[5][feature] <= threshold) == side} for side in (True, False)]
                if min(map(len, sets)) >= 6:
                    models.append(dict(feature=feature, threshold=threshold, lower=low, upper=high))
    def value(model):
        return site_mean((s[1]["site"], s[choose(model, s)]["score"]) for s in starts)
    best_constant = max(models[:len(ACTIVE)], key=value)
    best = max(models, key=value)
    # Demand two HP of training-set gain before adding a threshold.
    if value(best) < value(best_constant) + 2:
        best = best_constant
    return best


def describe(chosen):
    result = {}
    for key in METRICS:
        values = [r[key] for r in chosen if key in r and (key != "first_bank_gap_s" or r[key] >= 0)]
        if values:
            result[key] = statistics.mean(values)
    result["mean_exposure_fraction"] = statistics.mean(r["exposed"] / r["elapsed"] for r in chosen)
    result["laser_starts"] = sum(int(r["starts"]) for r in chosen)
    result["personally_legal_starts"] = sum(int(r["personal_legal"]) for r in chosen)
    result["on_target_first_ray"] = sum(int(r["ray_on_enemy"]) for r in chosen)
    result["friendly_damage_total"] = sum(r["friendly"] for r in chosen)
    result["alive_at_end"] = sum(int(r["alive"]) for r in chosen)
    result["motor_exit"] = dict(Counter(r["motor_exit"] for r in chosen))
    result["selected"] = dict(Counter(ARMS[int(r["arm"])] for r in chosen))
    return result


def contrasts(starts, policy):
    sites = defaultdict(list)
    for start in starts:
        chosen = start[choose(policy, start)]
        sites[chosen["site"]].append({k: chosen[k] - start[1][k] for k in ("dealt", "taken", "exposed", "score", "alive")})
    site_effects = {site: {k: statistics.mean(r[k] for r in values) for k in values[0]} for site, values in sorted(sites.items())}
    keys = list(site_effects)
    rng = random.Random(802413)
    draws = []
    for _ in range(5000):
        draws.append(statistics.mean(site_effects[k]["score"] for k in rng.choices(keys, k=len(keys))))
    draws.sort()
    return {"by_site": site_effects, "site_mean_score_gain": statistics.mean(v["score"] for v in site_effects.values()),
            "site_bootstrap_95": [draws[125], draws[4874]],
            "gain_sites": sum(v["score"] > 0 for v in site_effects.values()), "site_count": len(keys)}


def summary(starts, policy):
    result = {"starts": len(starts), "sites": sorted({s[1]["site"] for s in starts}), "panel": {}}
    for name, panel in [("all", starts), ("stationary", [s for s in starts if not s[1]["mobile"]]),
                        ("mobile", [s for s in starts if s[1]["mobile"]]), ("crossing_ally", [s for s in starts if s[1]["wing"]])]:
        if not panel:
            continue
        raw = {label: describe([s[a] for s in panel]) for a, label in ARMS.items()}
        raw["selector"] = describe([s[choose(policy, s)] for s in panel])
        raw["selector_vs_stock"] = contrasts(panel, policy)
        result["panel"][name] = raw
    return result


def natural_windows(paths):
    """Compare only the first takeover in a seed/side pair. Subsequent states have already diverged."""
    output = []
    for path in paths:
        events = defaultdict(lambda: defaultdict(list))
        with path.open() as stream:
            for row in csv.DictReader(stream):
                events[(int(row["seed"]), int(row["side"]))][int(row["enabled"])].append(row)
        for (seed, side), arms in events.items():
            first = next((e for e in arms[1] if e["event"] == "begin"), None)
            if first is None:
                continue
            start = float(first["t"])
            def combat_before(rows):
                return [(e["t"], e["event"], e["x_m"], e["y_m"], e["amount"]) for e in rows
                        if e["event"] in ("taken", "dealt", "laser_start") and float(e["t"]) < start]
            if combat_before(arms[0]) != combat_before(arms[1]):
                raise ValueError(f"Pre-commitment combat diverged for seed {seed} side {side}")
            end = next((e for e in arms[1] if e["event"] in ("end", "yield") and float(e["t"]) >= start), None)
            pressure = [e for e in arms[1] if e["event"] == "taken" and float(e["t"]) <= start and float(e["amount"]) > 0]
            result = {"seed": seed, "side": side, "t": start, "pocket_m": float(first["pocket_m"]), "entry_heat": float(first["heat"]),
                      "time_since_own_damage": None if not pressure else start - float(pressure[-1]["t"]),
                      "duration": None if end is None else float(end["t"]) - start, "exit": None if end is None else end["reason"]}
            for arm, label in ((0, "stock"), (1, "candidate")):
                window = [e for e in arms[arm] if start <= float(e["t"]) < start + 12.]
                result[label] = {"dealt": sum(float(e["amount"]) for e in window if e["event"] == "dealt" and e["reason"] == "enemy"),
                                 "friendly": sum(float(e["amount"]) for e in window if e["event"] == "dealt" and e["reason"] == "friendly"),
                                 "taken": sum(float(e["amount"]) for e in window if e["event"] == "taken"),
                                 "starts": sum(e["event"] == "laser_start" for e in window)}
            output.append(result)
    return output


def run_panel(opts):
    directory = opts.out
    directory.mkdir(parents=True, exist_ok=False)
    def run_one(spec):
        seed, warm, mobility, wing = spec
        stub = directory / f"s{seed}-w{warm}-{mobility}-wing{wing}"
        cmd = [str(opts.bin.resolve()), str(opts.sites.resolve()), opts.split, str(seed), str(warm), opts.enemy,
               str(opts.heatgate), str(opts.readygate), str(opts.horizon), mobility, "wing" if wing else "solo"]
        with stub.with_suffix(".csv").open("w") as data, stub.with_suffix(".log").open("w") as log:
            subprocess.run(cmd, stdout=data, stderr=log, check=True)
    jobs = itertools.product(opts.seeds, opts.warms, opts.mobility, opts.wings)
    with concurrent.futures.ThreadPoolExecutor(opts.workers) as pool:
        list(pool.map(run_one, jobs))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="task", required=True)
    natural = sub.add_parser("natural")
    natural.add_argument("--events", type=Path, nargs="+", required=True)
    natural.add_argument("--out", type=Path, required=True)
    run = sub.add_parser("run")
    run.add_argument("--bin", type=Path, required=True)
    run.add_argument("--sites", type=Path, default=Path("docs/experiments/hunchback-cover-trade/sites.csv"))
    run.add_argument("--split", choices=("train", "test"), required=True)
    run.add_argument("--seeds", type=int, nargs="+", default=[7231, 19203])
    run.add_argument("--warms", type=int, nargs="+", default=[0, 1, 3])
    run.add_argument("--mobility", choices=("still", "mobile"), nargs="+", default=["still", "mobile"])
    run.add_argument("--wings", type=int, choices=(0, 1), nargs="+", default=[0])
    run.add_argument("--enemy", default="JM6-DD 3xUAC5")
    run.add_argument("--heatgate", type=float, default=.6)
    run.add_argument("--readygate", type=float, default=.5)
    run.add_argument("--horizon", type=float, default=12.)
    run.add_argument("--workers", type=int, choices=(1, 2, 3), default=3)
    run.add_argument("--out", type=Path, required=True)
    for task in ("fit", "eval"):
        action = sub.add_parser(task)
        action.add_argument("data", type=Path)
        action.add_argument("model", type=Path)
        action.add_argument("summary", type=Path)
    opts = parser.parse_args()
    if opts.task == "natural":
        opts.out.write_text(json.dumps(natural_windows(opts.events), indent=2) + "\n")
        return
    if opts.task == "run":
        run_panel(opts)
        return
    starts = cells(opts.data)
    if opts.task == "fit":
        if any(s[1]["split"] != "train" for s in starts):
            raise ValueError("Fitting accepts training sites only")
        policy = fit(starts)
        opts.model.write_text(json.dumps(policy, indent=2) + "\n")
    else:
        policy = json.loads(opts.model.read_text())
    results = summary(starts, policy)
    if opts.task == "fit":
        # Refit the complete model on each leave-one-site-out fold before scoring that site's starts.
        cvs = []
        for site in results["sites"]:
            model = fit([s for s in starts if s[1]["site"] != site])
            fold = [s for s in starts if s[1]["site"] == site]
            cvs.append({"site": site, "model": model, "gain": statistics.mean(s[choose(model, s)]["score"] - s[1]["score"] for s in fold)})
        results["training_cross_validation"] = cvs
    opts.summary.write_text(json.dumps(results, indent=2) + "\n")

if __name__ == "__main__":
    main()
