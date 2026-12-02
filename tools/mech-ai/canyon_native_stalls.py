"""Screen native Canyon movement logs for sustained low displacement."""
import argparse
import collections
import json
import math
from pathlib import Path

from canyon_native_match import events


KINDS = ("unsupported_1m", "driving_1m", "driving_4m", "low_throttle_1m")


def living_runs(samples):
    run = []
    for sample in samples:
        # The recorder samples at 4 Hz. Split missing ticks, deaths and clock resets.
        if run and (not sample["alive"] or not 0 < sample["t"] - run[-1]["t"] <= 0.4):
            yield run
            run = []
        if sample["alive"]:
            run.append(sample)
    if run:
        yield run


def intervals(run, seconds):
    spans = {kind: [] for kind in KINDS}
    end = 0
    for start, first in enumerate(run):
        # Timestamps are printed to milliseconds. Allow their rounding at the boundary.
        while end < len(run) and run[end]["t"] - first["t"] < seconds - 0.001:
            end += 1
        if end == len(run):
            break
        if math.dist(first["position_cm"], run[end]["position_cm"]) > 400:
            continue
        window = run[start:end + 1]
        radius = max(math.dist(first["position_cm"], sample["position_cm"]) for sample in window)
        if radius > 400:
            continue
        active = sum(abs(sample["throttle"]) >= 0.35 for sample in window) / len(window)
        matches = []
        if active >= 0.8:
            matches.append("driving_4m")
            if radius <= 100:
                matches.append("driving_1m")
        elif radius <= 100 and active <= 0.2:
            matches.append("low_throttle_1m")
        # Each substep total describes the time since the preceding position sample.
        if radius <= 100 and all(sample.get("supported_substep_seconds") == 0
                                 and sample.get("powered_substep_seconds") == 0 for sample in window[1:]):
            matches.append("unsupported_1m")
        for kind in matches:
            if spans[kind] and start <= spans[kind][-1][1]:
                spans[kind][-1][1] = end
            else:
                spans[kind].append([start, end])

    for kind, bounds in spans.items():
        for start, end in bounds:
            samples = run[start:end + 1]
            first, last = samples[0], samples[-1]
            result = {
                "kind": kind, "start_s": first["t"], "end_s": last["t"],
                "duration_s": round(last["t"] - first["t"], 3),
                "start_line": first["line"], "end_line": last["line"],
                "max_distance_from_start_m": round(max(
                    math.dist(first["position_cm"], s["position_cm"]) for s in samples
                ) / 100, 3),
                "mean_abs_throttle": round(sum(abs(s["throttle"]) for s in samples) / len(samples), 3),
            }
            for field, key in (("supported_s", "supported_substep_seconds"), ("jet_thrust_s", "powered_substep_seconds")):
                result[field] = (round(sum(s[key] for s in samples[1:]), 4)
                                 if all(key in s for s in samples[1:]) else None)
            yield result


def screen(records, seconds=10.0):
    seats = collections.defaultdict(list)
    spawns, controllers = {}, {}
    for record in records:
        if record["type"] == "motion":
            seats[record["seat"]].append(record)
        elif record["type"] == "spawn":
            spawns[record["seat"]] = record
        elif record["type"] == "decision_source":
            controllers[record["team"]] = record["source"]
    if not seats:
        raise ValueError("no CanyonMovement samples; enable -CanyonBattleMoveLog")
    incidents = []
    exposure = 0
    for seat, samples in sorted(seats.items()):
        spawn = spawns.get(seat, {})
        for run in living_runs(samples):
            exposure += run[-1]["t"] - run[0]["t"]
            for incident in intervals(run, seconds):
                incidents.append(dict(seat=seat, fit=spawn.get("fit"), controller=controllers.get(spawn.get("team")),
                                      **incident))
    counts = dict.fromkeys(KINDS, 0)
    for incident in incidents:
        counts[incident["kind"]] += 1
    return {"window_s": seconds, "living_pilot_s": round(exposure, 3),
            "complete_substep_telemetry": all("supported_substep_seconds" in s and "powered_substep_seconds" in s
                                              for samples in seats.values() for s in samples),
            "counts": counts, "intervals": incidents}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path, help="native .log or .log.gz files")
    parser.add_argument("--seconds", type=float, default=10.0, help="minimum detection window (default 10 seconds)")
    args = parser.parse_args()
    if not math.isfinite(args.seconds) or args.seconds < 0.25:
        parser.error("--seconds must cover at least one 0.25 s movement tick")
    for path in args.logs:
        try:
            print(json.dumps({"log": str(path), **screen(events(path), args.seconds)}))
        except (OSError, ValueError) as error:
            parser.exit(1, f"{path}: {error}\n")


if __name__ == "__main__":
    main()
