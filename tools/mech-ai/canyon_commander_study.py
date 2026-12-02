"""Tune only the Canyon commander, with both shipped policy families frozen."""

import argparse
from collections import defaultdict
import csv
import json
import random
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

from canyon_ai import (
    GAME_AI, NATIVE_DEFAULT_GEOMETRY, NATIVE_DEFAULT_MAP, ROOT, arena_pilot,
    game_tool, load_runtime, sha256_file,
)

FIT_FIELDS = ("size", "fixture", "seed", "start", "fixture_hash", "a_slot")
SCORE = {"win": 1, "draw": .5, "loss": 0}


def run_trial(inputs, output, name, fixtures, seed, seconds, threads, a, b):
    table = output / f"{name}.csv"
    command = [
        *map(str, inputs), "8,12", str(fixtures), str(seed), str(threads), a, b,
        f"--seconds={seconds}", "--behavior", f"--csv={table}",
    ]
    (output / f"{name}.command.json").write_text(json.dumps(command) + "\n")
    with (output / f"{name}.log").open("w") as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True, cwd=ROOT)
    with table.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    pairs = defaultdict(set)
    for row in rows:
        pairs[tuple(row[k] for k in FIT_FIELDS[:-1])].add(row["a_slot"])
    if len(rows) != 4 * fixtures or len(pairs) != 2 * fixtures or any(sides != {"0", "1"} for sides in pairs.values()):
        raise ValueError(f"{name} did not produce the expected side-swapped fixtures")
    print(f"{name}: {sum(SCORE[r['result']] for r in rows):g}/{len(rows)}", flush=True)
    return rows


def interval(rows):
    pairs = defaultdict(list)
    for r in rows:
        pairs[(r["size"], r["fixture"])].append(SCORE[r["result"]])
    strata = defaultdict(list)
    for (size, _), pair in pairs.items():
        strata[size].append(mean(pair))
    rng = random.Random(1867)
    draws = sorted(sum(sum(rng.choices(values, k=len(values))) for values in strata.values()) / len(pairs)
                   for _ in range(10000))
    return [round(draws[i], 4) for i in (250, 9749)]


def summarize(rows):
    def total(field):
        return sum(float(r[field]) for r in rows)

    stats = {
        "games": len(rows),
        "wins": sum(r["result"] == "win" for r in rows),
        "draws": sum(r["result"] == "draw" for r in rows),
        "score": mean(SCORE[r["result"]] for r in rows),
        "score_ci95": interval(rows),
        "timeouts": int(total("timeout")),
    }
    for side in "ab":
        team = {}
        for col in ("damage", "friendly", "alive", "spot", "focus"):
            team[f"mean_{col}"] = round(total(f"{side}_{col}") / len(rows), 3)
        for col in ("rally_orders", "press_orders", "focus_orders"):
            team[col] = int(total(f"{side}_{col}"))
        advances = total(f"{side}_advance_n")
        team["unsupported_share"] = round(total(f"{side}_unsupported_n") / advances, 4) if advances else 0
        stats[f"team_{side}"] = team
    return stats


def panels(rows):
    return {"all": summarize(rows), **{size: summarize([r for r in rows if r["size"] == size]) for size in ("8", "12")}}



# The first four values retain the original commander interface. Engagement variants
# add cover-wing count, horizontal angle, press floor, and unsupported forward cap.
CANDIDATES = {
    "legacy-press": "0,175,-1,0",
    "legacy-rally": ".85,150,12,0",
    "legacy-cautious": ".80,185,2,3",
    "guard": "0,200,0,0,1,0,0,.24",
    "guard-rally": ".82,185,0,0,1,0,0,.34",
    "ready-focus": "0,210,0,2,1,0,0,1",
    "covered-press": "0,235,-1,0,1,0,.38,1",
    "covered-guard": "0,205,-1,0,1,0,.42,.30",
    "angle-press": "0,260,-1,0,1,15,.48,1",
    "angle-guard": "0,250,0,0,1,12,.42,.32",
    "covered-focus": ".66,235,0,2,1,0,.38,.32",
    "two-wings": ".60,260,1,0,2,0,.48,.38",
}
EXTRA = ("hold_orders", "rally_ticks", "press_ticks", "hold_ticks", "focus_ticks")


def with_commander(actor, name):
    return f"{actor}|commander={CANDIDATES[name]}"


def diagnostics(rows):
    stats = panels(rows)
    for size, metrics in stats.items():
        games = rows if size == "all" else [r for r in rows if r["size"] == size]
        for side in "ab":
            metrics[f"team_{side}"].update({
                column: sum(int(row[f"{side}_{column}"]) for row in games) for column in EXTRA
            })
    return stats


def key_for(name, data, families):
    four_cells = [data[f"{family}-{name}"][size] for family in families for size in ("8", "12")]
    scores = [cell["score"] for cell in four_cells]
    friendly = mean(cell["team_b"]["mean_friendly"] - cell["team_a"]["mean_friendly"] for cell in four_cells)
    # A penalty for fragile gains makes a result across both pilot families and team sizes preferable.
    robust_score = mean(scores) - .25 * (max(scores) - min(scores))
    return robust_score, mean(scores), friendly


def active_panel(names, families):
    return {
        f"{family}-{name}": (with_commander(actor, name), actor)
        for name in names for family, actor in families.items()
    }


def dump(path, obj):
    path.write_text(json.dumps(obj, indent=2) + "\n")


def pooled_holdout(directory, names, families):
    """Keep both pilot families and both sides together in the fixture bootstrap."""
    combined = {}
    for name in names:
        rows = []
        for family in families:
            with (directory / f"{family}-{name}.csv").open(newline="") as stream:
                rows.extend(csv.DictReader(stream))
        combined[name] = diagnostics(rows)
    dump(directory / "pooled.json", combined)
    return combined


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--runtime", type=Path, help="use a validated Canyon freeze")
    parser.add_argument("--threads", type=int, default=12)
    parser.add_argument("--fixtures", type=int, nargs=3, metavar=("SCREEN", "REFINE", "HOLDOUT"), default=(4, 12, 24))
    parser.add_argument("--seconds", type=int, default=270)
    args = parser.parse_args()
    if min(args.threads, args.seconds, *args.fixtures) < 1:
        parser.error("seconds, threads, and fixture counts must be positive")
    output = args.output.resolve()
    output.mkdir(parents=True)
    workers = min(4, args.threads)
    threads = args.threads // workers
    screen_count, refine_count, holdout_count = args.fixtures
    runtime = load_runtime(args.runtime) if args.runtime else None
    executable = game_tool("teacher_arena", "arena", runtime)
    inputs = (executable, runtime["map"] if runtime else NATIVE_DEFAULT_MAP,
              runtime["geometry"] if runtime else NATIVE_DEFAULT_GEOMETRY)
    families = {"generalist": arena_pilot(runtime, "current"), "hybrid": arena_pilot(runtime, "hybrid")}
    pilot_dir = runtime["pilots"] if runtime else GAME_AI
    phase_seeds = {"screen": 410292007, "refine": 612407219, "holdout": 751632079, "head-to-head": 824558989}
    seen_layout_seeds = set()
    dump(output / "inputs.json", {
        "candidates": CANDIDATES, "pilot_families": families, "phase_seeds": phase_seeds,
        "fixtures_per_size": args.fixtures, "seconds": args.seconds, "threads": args.threads,
        "runtime_id": runtime["id"] if runtime else None,
        "hashes": {path.name: sha256_file(path) for path in (*inputs, pilot_dir / "pilot.bin", pilot_dir / "pilot-hybrid.bin")},
    })

    def run_phase(name, comparisons, count):
        directory = output / name
        directory.mkdir()
        with ThreadPoolExecutor(max_workers=workers) as pool:
            tasks = {
                label: pool.submit(run_trial, inputs, directory, label, count, phase_seeds[name], args.seconds, threads, a, b)
                for label, (a, b) in comparisons.items()
            }
            rows = {label: task.result() for label, task in tasks.items()}
        keys = [{tuple(row[k] for k in FIT_FIELDS) for row in games} for games in rows.values()]
        if any(key != keys[0] for key in keys[1:]):
            raise RuntimeError(f"the {name} trials did not use identical fixtures")

        seeds = {row["seed"] for row in next(iter(rows.values()))}
        if seen_layout_seeds.intersection(seeds):
            raise RuntimeError(f"reused fixtures in {name}")
        seen_layout_seeds.update(seeds)
        reports = {label: diagnostics(games) for label, games in rows.items()}
        dump(directory / "summary.json", reports)
        print(f"{name} complete: {sum(len(games) for games in rows.values())} games", flush=True)
        return reports

    screen = run_phase("screen", active_panel(CANDIDATES, families), screen_count)
    ranked = sorted(CANDIDATES, key=lambda n: key_for(n, screen, families), reverse=True)
    short_list = ["legacy-press", *[n for n in ranked if n != "legacy-press"][:3]]
    if all(name.startswith("legacy-") for name in short_list):
        short_list[-1] = next(name for name in ranked if not name.startswith("legacy-"))
    dump(output / "short-list.json", {"ranking": ranked, "finalists": short_list})
    print(f"Shortlisted: {', '.join(short_list)}", flush=True)
    refine = run_phase("refine", active_panel(short_list, families), refine_count)
    finalists = sorted(short_list, key=lambda n: key_for(n, refine, families), reverse=True)
    primary = finalists[0]
    challenger = next(n for n in finalists if n != primary and not n.startswith("legacy-")) if primary.startswith("legacy-") else finalists[1]
    dump(output / "locked.json", {
        "ranking": finalists, "primary": primary, "challenger": challenger,
        "configs": {name: CANDIDATES[name] for name in (primary, challenger)},
    })
    print(f"Locked primary {primary} and challenger {challenger}", flush=True)
    run_phase("holdout", active_panel((primary, challenger), families), holdout_count)
    pooled_holdout(output / "holdout", (primary, challenger), families)

    compare = primary if primary != "legacy-press" else challenger
    head_to_head = {
        f"{family}-{compare}-vs-press": (with_commander(actor, compare), with_commander(actor, "legacy-press"))
        for family, actor in families.items() if compare != "legacy-press"
    }
    hybrid = families["hybrid"]
    head_to_head[f"hybrid-{primary}-vs-pacing"] = (
        with_commander(hybrid, primary), hybrid + ",+bTeamTempo,+bTeamRoutes",
    )
    run_phase("head-to-head", head_to_head, min(16, holdout_count))
    print("Commander optimization, independent holdout, and incumbent matches complete.", flush=True)


if __name__ == "__main__":
    main()
