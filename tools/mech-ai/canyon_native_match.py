"""Read a private Unreal Canyon battle log as a compact account or source-linked JSONL."""

import argparse
import collections
import gzip
import json
import re
from pathlib import Path


def parse(text, line):
    # Accept an actual engine log entry. Command-line echoes also contain Canyon strings.
    match = re.search(
        r"LogTemp: (?:Display|Warning|Error): (Canyon(?:Pilot|Battle|Movement).*?)\s*$",
        text,
    )
    if not match:
        return None
    msg = match[1]
    if msg.startswith("CanyonMovement,"):
        fields = msg.split(",")
        if len(fields) not in (11, 15, 17):
            raise ValueError(f"Line {line}: invalid CanyonMovement record")
        _, t, seat, x, y, z, yaw, throttle, speed, grounded, alive = fields[:11]
        details = {}
        if len(fields) >= 15:
            keys = ("vertical_speed_cm_s", "fuel", "supported_seconds", "powered_seconds",
                    "supported_substep_seconds", "powered_substep_seconds")
            details = dict(zip(keys, map(float, fields[11:])))
        return dict(
            type="motion",
            line=line,
            t=float(t),
            seat=int(seat),
            position_cm=list(map(float, [x, y, z])),
            yaw_deg=float(yaw),
            throttle=float(throttle),
            speed_cm_s=float(speed),
            grounded=bool(int(grounded)),
            alive=bool(int(alive)),
            **details,
        )
    parts = msg.split(" | ")
    name = parts[0]
    if len(parts) < 2:
        return None
    e = dict(type=name, line=line, message=msg)
    t = re.search(r"(?:^| \| )t ([\d.]+)", msg)
    seat = re.search(r"(?:^| \| |CanyonBattle |CanyonPilot )seat (\d+)", msg)
    if t:
        e["t"] = float(t[1])
    if seat:
        e["seat"] = int(seat[1])
    if name.startswith("CanyonBattle seat "):
        e.update(
            type="spawn",
            team=int(parts[1].split()[1]),
            weight_class=int(parts[2].split()[1]),
            fit=parts[3],
        )
    elif name == "CanyonPilot decision source":
        if len(parts) != 3 or parts[1] not in {"team 0", "team 1"} or not parts[2].strip():
            raise ValueError(f"Line {line}: invalid native decision source")
        e.update(type="decision_source", team=int(parts[1].split()[1]), source=parts[2].strip())
    elif name == "CanyonPilot":
        e["type"] = "decision"
        for key, value in re.findall(
            r"\b(move|strafe|twist|jet|target|aim|fire|intent|selected|sees|spots|heat|fuel) ([+-]?[\d.]+)",
            msg,
        ):
            e[key] = (
                float(value)
                if key in {"move", "strafe", "twist", "jet"}
                else int(value)
            )
    elif name == "CanyonPilot mutual yield":
        record = re.fullmatch(r"CanyonPilot mutual yield \| t ([\d.]+) \| seat (\d+) \| peer (\d+) \| lane ([-\d.]+),([-\d.]+)", msg)
        if not record:
            raise ValueError(f"Line {line}: invalid mutual-yield start")
        e.update(type="mutual_yield", t=float(record[1]), seat=int(record[2]), peer=int(record[3]),
                 lane_xy=[float(record[4]), float(record[5])])
    elif name == "CanyonPilot mutual yield end":
        record = re.fullmatch(r"CanyonPilot mutual yield end \| t ([\d.]+) \| seat (\d+) \| peer (\d+) \| travelled_cm ([\d.]+) \| separation_cm ([\d.]+)", msg)
        if not record:
            raise ValueError(f"Line {line}: invalid mutual-yield end")
        e.update(type="mutual_yield_end", t=float(record[1]), seat=int(record[2]), peer=int(record[3]),
                 travelled_cm=float(record[4]), separation_cm=float(record[5]))
    elif name == "CanyonPilot mutual yield no exit":
        record = re.fullmatch(r"CanyonPilot mutual yield no exit \| t ([\d.]+) \| seats (\d+),(\d+)", msg)
        if not record:
            raise ValueError(f"Line {line}: invalid mutual-yield clearance check")
        e.update(type="mutual_yield_no_exit", t=float(record[1]), seats=[int(record[2]), int(record[3])])
    elif name == "CanyonBattle sweep recording":
        marker = re.fullmatch(r"CanyonBattle sweep recording \| from ([\d.]+) \| to ([\d.]+) \| seats (all|\d+(?:,\d+)*)", msg)
        if not marker:
            raise ValueError(f"Line {line}: invalid blocking sweep recording marker")
        e.update(type="sweep_recording", start_s=float(marker[1]), end_s=float(marker[2]),
                 seats=None if marker[3] == "all" else list(map(int, marker[3].split(","))))
    elif name == "CanyonBattle blocked sweep":
        fields = dict(p.split(" ", 1) for p in parts[1:] if " " in p)
        required = {"t", "seat", "phase", "category", "blocker", "component", "delta", "normal", "surface", "fraction", "penetrating"}
        if len(parts) != len(required) + 1 or fields.keys() != required or fields["penetrating"] not in {"0", "1"}:
            raise ValueError(f"Line {line}: malformed blocking sweep")
        try:
            vectors = [list(map(float, fields[key].split(","))) for key in ("delta", "normal", "surface")]
            if any(len(v) != 3 for v in vectors) or not 0 <= float(fields["fraction"]) <= 1:
                raise ValueError
            blocker = int(fields["blocker"])
            e.update(type="blocked_sweep", t=float(fields["t"]), seat=int(fields["seat"]),
                     phase=fields["phase"], category=fields["category"], component=fields["component"],
                     blocker_seat=blocker if blocker >= 0 else None, attempted_cm=vectors[0],
                     sweep_normal=vectors[1], surface_normal=vectors[2], fraction=float(fields["fraction"]),
                     start_penetrating=fields["penetrating"] == "1")
        except ValueError as error:
            raise ValueError(f"Line {line}: invalid blocking sweep value") from error
    elif name == "CanyonBattle event recording":
        if len(parts) != 2 or parts[1] not in ("enabled 0", "enabled 1"):
            raise ValueError(f"Line {line}: invalid combat recording marker")
        e.update(type="event_recording", enabled=parts[1] == "enabled 1")
    elif name in {"CanyonBattle fire", "CanyonBattle hit"}:
        # The engine provides the weapon and region as display names which may contain spaces.
        is_hit = name == "CanyonBattle hit"
        keys = (["t", "seat", "victim", "mount", None, "region", "armor", "structure", "friendly", "killed"]
                if is_hit else ["t", "seat", "mount", None, "count", "airborne"])
        if not is_hit and parts[-1].startswith("designated "):
            keys.append("designated")
        if len(parts) != len(keys) + 1:
            raise ValueError(f"Line {line}: malformed {name}")
        e["type"] = "hit" if is_hit else "fire"
        for key, part in zip(keys, parts[1:]):
            if key is None:
                e["weapon"] = part
                continue
            label, _, value = part.partition(" ")
            if label != key or not value:
                raise ValueError(f"Line {line}: expected {key} in {name}")
            if key in {"t", "armor", "structure"}:
                e[key] = float(value)
            elif key == "region":
                e[key] = value
            elif key in {"friendly", "killed", "airborne"}:
                if value not in {"0", "1"}:
                    raise ValueError(f"Line {line}: invalid {key} in {name}")
                e[key] = value == "1"
            else:
                e[key] = int(value)
        if is_hit:
            e["damage"] = e["armor"] + e["structure"]
    elif name == "CanyonBattle airborne release":
        e.update(
            type="airborne_release",
            height_cm=float(parts[3].split()[1]),
            weapon=parts[4],
            count=int(parts[5].split()[1]),
            assisted=bool(int(parts[6].split()[1])),
            jet_flight=bool(int(parts[7].split()[-1])),
        )
    elif name == "CanyonPilot detour":
        e.update(
            type="detour",
            stalled_s=float(parts[3].split()[1]),
            blind_idle_s=float(parts[4].split()[-1]),
        )
    elif name == "CanyonBattle complete":
        alive = parts[3].split()[1].split(":")
        e.update(
            type="result",
            winner=parts[1],
            seed=int(parts[2].split()[1]),
            alive=list(map(int, alive)),
            releases=int(parts[5].split()[1]),
            airborne=int(parts[6].split()[1]),
        )
    elif name == "CanyonBattle enemy damage":
        e.update(type="enemy_damage", damage=[float(x.split()[1]) for x in parts[1:3]])
    elif name == "CanyonBattle started":
        e.update(
            type="start",
            format=parts[1],
            seed=int(parts[2].split()[1]),
            limit_s=float(parts[3].split()[1]),
        )
    return e


def events(path):
    opener = gzip.open if path.suffix.lower() == ".gz" else open
    with opener(path, "rt", encoding="utf-8-sig", errors="replace") as f:
        for line, text in enumerate(f, 1):
            e = parse(text, line)
            if e is not None:
                yield e


def hit_detail(hit):
    relation = "friendly damage" if hit["friendly"] else "enemy damage"
    return (f'{hit["t"]:.2f} s · L{hit["line"]} · seat {hit["seat"]} hit seat {hit["victim"]} '
            f'in {hit["region"]} with {hit["weapon"]} (mount {hit["mount"]}), '
            f'dealing {hit["damage"]:.4f} {relation} ({hit["armor"]:.4f} armor, {hit["structure"]:.4f} structure)')


def combat_account(data, spawns):
    markers = [e for e in data if e["type"] == "event_recording"]
    hits = sorted((e for e in data if e["type"] == "hit"), key=lambda e: (e["t"], e["line"]))
    lines = ["## Native combat events", ""]
    if markers and all(m["enabled"] for m in markers):
        sw = markers[0]
        lines += [f'The engine enabled combat-event capture at L{sw["line"]}. Damage received includes enemy and friendly hits.',
                  "",
                  "| Seat | Enemy damage dealt | Damage received | Friendly damage dealt | Enemy kills | Friendly kills | Weapon releases | Observed seat outcome |",
                  "|---:|---:|---:|---:|---:|---:|---:|---|"]
        totals = collections.defaultdict(collections.Counter)
        last_motion = {}
        killed = {}
        for e in data:
            if e["type"] == "fire":
                totals[e["seat"]]["releases"] += e["count"]
            elif e["type"] == "motion":
                last_motion[e["seat"]] = e
        for h in hits:
            totals[h["seat"]]["friendly" if h["friendly"] else "dealt"] += h["damage"]
            totals[h["victim"]]["received"] += h["damage"]
            if h["killed"]:
                killed[h["victim"]] = h
                totals[h["seat"]]["team_kills" if h["friendly"] else "kills"] += 1
        for seat in sorted(set(spawns) | set(totals)):
            c = totals[seat]
            if seat in killed:
                h = killed[seat]
                outcome = f'destroyed at {h["t"]:.2f} s, L{h["line"]}'
            elif seat in last_motion:
                m = last_motion[seat]
                what = "alive" if m["alive"] else "destroyed"
                outcome = f'{what} at motion sample {m["t"]:.2f} s, L{m["line"]}'
            else:
                outcome = "no individual outcome sample"
            lines.append(f'| {seat} | {c["dealt"]:.4f} | {c["received"]:.4f} | {c["friendly"]:.4f} | '
                         f'{c["kills"]} | {c["team_kills"]} | {c["releases"]} | {outcome} |')
        lines.append("")
    else:
        lines += ["Per-seat totals are unavailable without a continuous native combat recording marker.", ""]
    first_kill = next((h for h in hits if h["killed"]), None)
    if first_kill:
        lines.append(f'The first recorded lethal hit occurred at {hit_detail(first_kill)}.')
        earlier = hits[:hits.index(first_kill)]
        reciprocal = next((h for h in reversed(earlier) if h["seat"] == first_kill["victim"] and
                           h["victim"] == first_kill["seat"] and h["damage"] > 0), None)
        previous = reciprocal or next((h for h in reversed(earlier) if h["damage"] > 0 and
                                      h["victim"] == first_kill["victim"]), None)
        if previous:
            label = "Earlier hit in the opposite direction" if reciprocal else "Earlier damage to the eventual victim"
            lines.append(f'{label} ({first_kill["t"] - previous["t"]:.2f} s before the kill) · {hit_detail(previous)}.')
        else:
            another = next((h for h in hits if h is not first_kill and h["damage"] > 0), None)
            if another:
                lines.append(f'A separate recorded hit occurred at {hit_detail(another)}.')
        lines.append("")
    elif hits:
        lines += [f'The first recorded hit occurred at {hit_detail(hits[0])}.', ""]
    return lines


def account(path, data):
    start = [e for e in data if e["type"] == "start"]
    end = [e for e in data if e["type"] == "result"]
    if len(start) != 1 or len(end) != 1 or start[0]["seed"] != end[0]["seed"]:
        raise ValueError(
            "Expected one complete native match with matching start and end seeds"
        )
    a, b = start[0], end[0]
    mode = "time limit" if min(b["alive"]) > 0 else "elimination"
    lines = [
        f"# Native Canyon {a['format']} · seed {b['seed']}",
        "",
        f"{b['winner']} by {mode} at {b['t']:.2f} s. Survivors were {b['alive'][0]} to {b['alive'][1]}. "
        f"The engine counted {b['releases']} weapon releases, including {b['airborne']} above its height threshold (L{b['line']}).",
        "",
    ]
    sources = [e for e in data if e["type"] == "decision_source"]
    if sources:
        for e in sorted(sources, key=lambda row: (row["team"], row["line"])):
            lines.append(f'Physical team {["A", "B"][e["team"]]} (team {e["team"]}) used decision source `{e["source"]}` (L{e["line"]}).')
        lines.append("")
    sweep_marker = next((e for e in data if e["type"] == "sweep_recording"), None)
    if sweep_marker:
        subjects = "all seats" if sweep_marker["seats"] is None else "seats " + ", ".join(map(str, sweep_marker["seats"]))
        blocked = [e for e in data if e["type"] == "blocked_sweep"]
        walker_hits = sum(e["category"] == "walker" for e in blocked)
        lines += [f'Blocking movement sweeps were recorded for {subjects}, {sweep_marker["start_s"]:.2f}–'
                  f'{sweep_marker["end_s"]:.2f} s (L{sweep_marker["line"]}). The engine logged {len(blocked)} '
                  f'blocking sweep returns, including {walker_hits} against walkers. A pair can generate many returns.', ""]
    damage = next((e for e in data if e["type"] == "enemy_damage"), None)
    if damage:
        lines += [
            f"Team enemy damage was {damage['damage'][0]:.1f} to {damage['damage'][1]:.1f} (L{damage['line']}).",
            "",
        ]
    lines += [
        "| Seat | Team | Fit | Decision samples | Mobility detours | Jet-flight PPC/Gauss releases |",
        "|---:|:---:|---|---:|---:|---:|",
    ]
    grouped = collections.defaultdict(list)
    for e in data:
        if "seat" in e:
            grouped[e["seat"]].append(e)
    spawns = {}
    for seat in sorted(grouped):
        samples = grouped[seat]
        spawn = next((e for e in samples if e["type"] == "spawn"), None)
        if not spawn:
            continue
        spawns[seat] = spawn
        prec = sum(
            e["count"]
            for e in samples
            if e["type"] == "airborne_release"
            and e["jet_flight"]
            and any(k in e["weapon"].upper() for k in ("PPC", "GAUSS"))
        )
        tally = collections.Counter(e["type"] for e in samples)
        lines.append(
            f"| {seat} | {['A', 'B'][spawn['team']]} | {spawn['fit']} | {tally['decision']} | {tally['detour']} | {prec} |"
        )
    yields = [e for e in data if e["type"] in {"mutual_yield", "mutual_yield_no_exit", "mutual_yield_end"}]
    if yields:
        lines += ["", "## Yielding to a blocked teammate", ""]
        for event in yields[:8]:
            if event["type"] == "mutual_yield":
                action = f'seat {event["seat"]} began yielding to seat {event["peer"]}'
            elif event["type"] == "mutual_yield_end":
                action = (f'seat {event["seat"]} ended its yield to seat {event["peer"]}, '
                          f'{event["travelled_cm"]/100:.2f} m from the starting point and '
                          f'{event["separation_cm"]/100:.2f} m from its teammate')
            else:
                first, second = event["seats"]
                action = f'seats {first} and {second} had no clear yielding lane'
            lines.append(f'- {event["t"]:.2f} s · L{event["line"]} · {action}.')
        if len(yields) > 8:
            lines.append(f'The log contains {len(yields)} yield records in total.')
    lines += ["", *combat_account(data, spawns), "## Examples from the native log", ""]
    for kind in ["detour", "airborne_release", "CanyonPilot peek", "motion"]:
        e = next((e for e in data if e["type"] == kind), None)
        if e:
            detail = (
                e.get("message")
                or f"motion at {e['position_cm']} cm, grounded {e['grounded']}, alive {e['alive']}"
            )
            lines.append(f"- {e['t']:.2f} s · L{e['line']} · {detail}")
    lines += [
        "",
        f"The source is `{path.name}`. The decision samples report requests. A detour is the mobility controller's response to a stall. "
        "A logged airborne release requires a physical shot. A protected return also requires terrain visibility evidence.",
        "",
    ]
    return "\n".join(lines)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument(
        "--jsonl",
        action="store_true",
        help="stream original-line evidence, optionally filtered",
    )
    p.add_argument("--seat", type=int, help="emitting seat or shooter")
    p.add_argument("--involves", type=int, help="emitting seat, victim, blocker or either pilot in a yield")
    p.add_argument("--from", dest="start", type=float)
    p.add_argument("--to", dest="end", type=float)
    p.add_argument("--kind", action="append")
    args = p.parse_args()
    filters = (
        args.seat is not None
        or args.involves is not None
        or args.start is not None
        or args.end is not None
        or args.kind
    )
    if filters and not args.jsonl:
        p.error("filters apply to --jsonl")
    if args.start is not None and args.end is not None and args.end < args.start:
        p.error("end precedes start")
    if args.jsonl:
        for e in events(args.log):
            if args.seat is not None and e.get("seat") != args.seat:
                continue
            if args.involves is not None:
                pair = e["seats"] if e["type"] == "mutual_yield_no_exit" else ()
                if args.involves not in (e.get("seat"), e.get("victim"), e.get("blocker_seat"), e.get("peer"), *pair):
                    continue
            if args.kind and e["type"] not in args.kind and e.get("message", "").partition(" | ")[0] not in args.kind:
                continue
            if args.start is not None and ("t" not in e or e["t"] < args.start):
                continue
            if args.end is not None and ("t" not in e or e["t"] > args.end):
                continue
            print(json.dumps(e, separators=(",", ":")))
    else:
        print(account(args.log, list(events(args.log))))


if __name__ == "__main__":
    main()
