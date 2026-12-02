"""Measure release grouping and post-shot movement in single-match native Canyon recordings."""
import argparse
from bisect import bisect_left, bisect_right
from collections import defaultdict
import gzip
import json
from pathlib import Path
import statistics

from canyon_native_match import parse

# A short interval covers adjacent simulation frames, without joining consecutive weapon cycles.
SALVO_WINDOW = 0.10


def read_match(path):
    opener = gzip.open if path.suffix.lower() == ".gz" else open
    header = None
    build = None
    enabled = False
    motion = defaultdict(list)
    fire = defaultdict(list)
    cockpit = defaultdict(list)
    with opener(path, "rt", encoding="utf-8-sig", errors="replace") as stream:
        for number, line in enumerate(stream, 1):
            if 'CanyonWingmate {"k":"header"' in line:
                if header is not None:
                    raise ValueError(f"{path} contains multiple matches")
                header = json.loads(line.partition("CanyonWingmate ")[2])
            elif any(tag in line for tag in ('CanyonWingmate {"k":"human_view"', 'CanyonWingmate {"k":"pilot_view"')):
                sample = json.loads(line.partition("CanyonWingmate ")[2])
                cockpit[sample["seat"]].append(dict(t=sample["t"], line=number, **sample["cockpit"]))
            elif "CanyonBattle recording build | " in line:
                build = line.partition("CanyonBattle recording build | ")[2].strip()
            elif any(tag in line for tag in ("CanyonMovement,", "CanyonBattle fire |", "CanyonBattle event recording |")):
                row = parse(line, number)
                if row and row["type"] == "motion":
                    motion[row["seat"]].append(row)
                elif row and row["type"] == "fire":
                    fire[row["seat"]].append(row)
                elif row and row["type"] == "event_recording":
                    enabled = row["enabled"]
    if not header or not enabled or not motion:
        raise ValueError(f"{path} needs one match header, enabled fire events and movement samples")
    seats = []
    for pilot in header["seats"]:
        seat = pilot["seat"]
        facts = release_windows(fire[seat], motion[seat], cockpit[seat])
        seats.append(dict(seat=seat, fit=pilot["fit"], controller=pilot["ctl"], **facts))
    return dict(file=str(path), seed=header["seed"], team_size=header["team_size"], build=build, seats=seats)


def release_windows(fire, motion, cockpit=()):
    """Fixed windows anchored at their first release. An individual mount cannot start two cycles in one window."""
    groups = []
    mounts = set()
    for row in sorted(fire, key=lambda e: (e["t"], e["line"])):
        if not groups or row["t"] - groups[-1][0]["t"] > SALVO_WINDOW + 1e-6 or row["mount"] in mounts:
            groups.append([])
            mounts = set()
        groups[-1].append(row)
        mounts.add(row["mount"])

    motion = sorted(motion, key=lambda e: e["t"])
    times = [e["t"] for e in motion]
    cockpit = sorted(cockpit, key=lambda row: (row["t"], row["line"]))
    view_keys = [(row["t"], row["line"]) for row in cockpit]
    salvos = []
    for group in groups:
        first = group[0]
        start = first["t"]
        airborne = bool(first["airborne"])
        sample_index = bisect_right(times, start) - 1
        before = motion[sample_index] if sample_index >= 0 else None
        speed = None
        if before and before["alive"] and start - before["t"] <= .5:
            speed = round(abs(before["speed_cm_s"]) / 100, 2)
        landing = None
        if airborne:
            # Right-censor gaps, death and match end. The release flag is authoritative even if the
            # previous 4 Hz movement sample was still grounded. Landing time is an upper bound.
            previous = start
            for index in range(bisect_left(times, start), len(motion)):
                sample = motion[index]
                if not sample["alive"] or sample["t"] - previous > .5:
                    break
                if sample["grounded"]:
                    landing = round(sample["t"] - start, 3)
                    break
                previous = sample["t"]
        # Precision fit grouping uses the same fixed window and actual mounted emissions.
        gauss = sum("GAUSS" in r["weapon"].upper() for r in group)
        ppc = sum("PPC" in r["weapon"].upper() for r in group)
        # Follow the recent, continuous observation stream backward. A sightless chassis can
        # still be exposed to someone behind it, so this labels what the firing pilot saw.
        before_view = None
        setup = None
        cutoff = bisect_left(view_keys, (start, first["line"]))
        gauss_mask = sum(1 << r["mount"] for r in group if "GAUSS" in r["weapon"].upper())
        previous = start
        for index in range(cutoff - 1, -1, -1):
            sample = cockpit[index]
            if start - sample["t"] > 1.5 or previous - sample["t"] > .35:
                break
            if before_view is None:
                before_view = sample
            if gauss_mask & sample["charging"] and sample["grounded"] and sample["sight"] == 0:
                setup = dict(t=sample["t"], line=sample["line"])
                break
            previous = sample["t"]
        salvos.append(dict(t=start, line=first["line"], mounts=[r["mount"] for r in group],
                           weapons=[r["weapon"] for r in group], airborne=airborne,
                           last_speed_m_s=speed, landing_upper_s=landing, gauss=gauss, ppc=ppc,
                           prior_cockpit=before_view, grounded_charge_without_direct_sight=setup))
    return dict(release_count=len(fire), cockpit_samples=len(cockpit), salvos=salvos)


def median(values):
    values = [v for v in values if v is not None]
    return round(statistics.median(values), 2) if values else None


def summaries(matches):
    cohorts = defaultdict(list)
    for match in matches:
        human_fits = {s["fit"] for s in match["seats"] if s["controller"] == "human"}
        for seat in match["seats"]:
            role = ("human" if seat["controller"] == "human" else
                    "AI in same match and fit" if seat["fit"] in human_fits else "other AI")
            cohorts[match["team_size"], seat["fit"], role].append(seat)
    out = []
    for (size, fit, role), seats in sorted(cohorts.items()):
        salvos = [s for seat in seats for s in seat["salvos"]]
        air = [s for s in salvos if s["airborne"]]
        gauss = [s for s in salvos if s["gauss"]]
        out.append(dict(team_size=size, fit=fit, role=role, seats=len(seats), salvos=len(salvos),
                        median_mounts=median(len(s["mounts"]) for s in salvos),
                        gauss_salvos=len(gauss), gauss_with_two_ppc=sum(s["ppc"] >= 2 for s in gauss),
                        airborne=len(air), measured_landings=sum(s["landing_upper_s"] is not None for s in air),
                        median_landing_upper_s=median(s["landing_upper_s"] for s in air),
                        median_speed_m_s=median(s["last_speed_m_s"] for s in salvos)))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recordings", nargs="+", type=Path)
    parser.add_argument("--json", type=Path, help="Include each timestamp and source line for replay review")
    args = parser.parse_args()
    matches = [read_match(p) for p in dict.fromkeys(p.resolve() for p in args.recordings)]
    summaries_by_fit = summaries(matches)
    if args.json:
        args.json.write_text(json.dumps(dict(window_s=SALVO_WINDOW, matches=matches, cohorts=summaries_by_fit), indent=2) + "\n")
    for row in summaries_by_fit:
        print(f'{row["team_size"]}v{row["team_size"]}  {row["fit"]}  {row["role"]}  '
              f'{row["seats"]} seats, {row["salvos"]} firing windows, {row["median_mounts"]} median mounts, '
              f'{row["gauss_with_two_ppc"]}/{row["gauss_salvos"]} Gauss with two PPCs, '
              f'{row["measured_landings"]}/{row["airborne"]} airborne windows with a recorded landing')


if __name__ == "__main__":
    main()
