#!/usr/bin/env python3
"""Explain a native Canyon match seat-by-seat with chronological episodes and evidence.

    python3 tools/mech-ai/canyon_wingmate_account.py MATCH.log[.gz] [--seat N] [--json] [-o OUT]

Reads native Unreal Canyon logs (plain or gzipped), combining existing engine streams
(`CanyonBattle`, `CanyonPilot`, `CanyonMovement`) with additive `CanyonWingmate` JSON
records (`header`, `decision`, `maneuver`, `tick`, `outcome`, `end`) when present.

Produces per-seat chronological episode accounts covering:
  - recorded intent/maneuver, controller owner, and reason (never invented when absent),
  - commanded controls vs. actual movement,
  - known legal context (sight, spots, muzzle lane, cover, heat/readiness, ally/human state),
  - observed outcomes (episode `out`, `h4`/`h12` decision outcomes, native combat events),
  - specific surprising stretches with exact source line references,
  - explicit accounting of missing or unhooked telemetry streams.
"""
from __future__ import annotations

import argparse
import collections
import gzip
import json
import math
import re
import sys
from pathlib import Path
from typing import Any

_THIS_DIR = Path(__file__).resolve().parent
if str(_THIS_DIR) not in sys.path:
    sys.path.insert(0, str(_THIS_DIR))

import canyon_native_match as native  # noqa: E402

FIRE_CHOICE_LABELS = {
    0: "hold_cool",
    1: "standard",
    2: "max_alpha",
    3: "poke_twist",
    4: "escape_sprint",
}

WEIGHT_CLASS_LABELS = {
    0: "light",
    1: "medium",
    2: "heavy",
    3: "assault",
}

WINGMATE_KINDS = {"header", "decision", "lane", "maneuver", "tick", "outcome", "end"}

_LOG_LINE_RE = re.compile(
    r"LogTemp: (?:Display|Warning|Error): (Canyon(?:Wingmate|Pilot|Battle|Movement).*?)\s*$"
)
_VEC_RE = re.compile(r"V\(X=([+-]?[\d.]+),\s*Y=([+-]?[\d.]+),\s*Z=([+-]?[\d.]+)\)")


def _finite(val: Any) -> float | None:
    if isinstance(val, bool) or not isinstance(val, (int, float)):
        return None
    f = float(val)
    return f if math.isfinite(f) else None


def _known_num(val: Any) -> float | None:
    """Decode numeric fields where -1 denotes unknown / not evaluated."""
    f = _finite(val)
    return None if f is None or f < 0 else f


def _opt_int(val: Any) -> int | None:
    if isinstance(val, bool):
        return None
    if isinstance(val, int):
        return val
    if isinstance(val, float) and math.isfinite(val) and val.is_integer():
        return int(val)
    return None


def _known_seat(val: Any) -> int | None:
    i = _opt_int(val)
    return None if i is None or i < 0 else i


def _opt_bool(val: Any) -> bool | None:
    if isinstance(val, bool):
        return val
    if isinstance(val, int) and val in (0, 1):
        return bool(val)
    return None


def _nonempty_str(val: Any) -> str | None:
    if isinstance(val, str):
        s = val.strip()
        if s:
            return s
    return None


def _fmt_opt(val: float | None, fmt: str = ".2f", suffix: str = "") -> str:
    return "n/a" if val is None else f"{val:{fmt}}{suffix}"


def _dist2d_m(a: list[float], b: list[float]) -> float:
    return math.hypot(a[0] - b[0], a[1] - b[1]) / 100.0


def _dist3d_m(a: list[float], b: list[float]) -> float:
    return math.dist(a, b) / 100.0


def _as_pct(val: float | None) -> float | None:
    if val is None:
        return None
    return val * 100.0 if val <= 1.5 else val


def parse_line(text: str, line: int) -> dict[str, Any] | None:
    """Parse one engine log line, extending canyon_native_match with CanyonWingmate JSON."""
    match = _LOG_LINE_RE.search(text)
    if not match:
        return None
    msg = match[1]

    if msg.startswith("CanyonWingmate"):
        rest = msg[len("CanyonWingmate") :].strip()
        if rest.startswith("|"):
            rest = rest[1:].strip()
        if not rest.startswith("{"):
            raise ValueError(f"Line {line}: expected JSON object after CanyonWingmate prefix")
        try:
            payload = json.loads(rest)
        except json.JSONDecodeError as exc:
            raise ValueError(f"Line {line}: malformed CanyonWingmate JSON: {exc.msg}") from exc
        if not isinstance(payload, dict):
            raise ValueError(f"Line {line}: CanyonWingmate payload must be a JSON object")

        wm_kind = payload.get("k")
        if not isinstance(wm_kind, str) or wm_kind not in WINGMATE_KINDS:
            raise ValueError(f"Line {line}: unknown or missing CanyonWingmate record kind 'k': {wm_kind!r}")
        wm_ver = _opt_int(payload.get("v"))
        if wm_ver != 1:
            raise ValueError(f"Line {line}: unsupported CanyonWingmate schema version 'v': {payload.get('v')!r}")
        if wm_kind == "header" and "schema" in payload and payload["schema"] != "canyon-wingmate-trace":
            raise ValueError(f"Line {line}: unexpected CanyonWingmate schema {payload['schema']!r}")

        rec: dict[str, Any] = dict(payload)
        rec["type"] = "wingmate"
        rec["wm_kind"] = wm_kind
        rec["line"] = line
        rec["message"] = msg
        if "t" not in payload or _finite(payload.get("t")) is None:
            raise ValueError(f"Line {line}: missing or invalid CanyonWingmate timestamp 't'")
        rec["t"] = float(payload["t"])
        if "seat" in payload and payload["seat"] is not None:
            seat_val = _opt_int(payload["seat"])
            if seat_val is None:
                raise ValueError(f"Line {line}: invalid CanyonWingmate seat")
            rec["seat"] = seat_val
        return rec

    parsed = native.parse(text, line)
    if parsed is None:
        return None

    parts = msg.split(" | ")
    head = parts[0]

    if parsed["type"] == "spawn":
        vec = _VEC_RE.search(msg)
        if vec:
            parsed["spawn_pos_cm"] = [float(vec[1]), float(vec[2]), float(vec[3])]
    elif parsed["type"] == "decision":
        search_m = re.search(r"\| search ([^|]+?)(?:\s*\||$)", msg)
        if search_m:
            parsed["search"] = search_m[1].strip()
        sight_m = re.search(r"\| selected sight (\d+)", msg)
        if sight_m:
            parsed["selected_sight"] = bool(int(sight_m[1]))
        nav_m = re.search(r"\| nav (-?\d+)", msg)
        if nav_m:
            parsed["nav"] = int(nav_m[1])
        jets_m = re.search(r"jets policy (\d+) assist (\d+) peeks (\d+)", msg)
        if jets_m:
            parsed["jets_policy"] = int(jets_m[1])
            parsed["jets_assist"] = int(jets_m[2])
            parsed["jets_peeks"] = int(jets_m[3])
    elif parsed["type"] == "detour":
        lane_m = re.search(r"lane ([+-]?[\d.]+) cm", msg)
        hdg_m = re.search(r"heading ([+-]?[\d.]+)", msg)
        if lane_m:
            parsed["lane_cm"] = float(lane_m[1])
        if hdg_m:
            parsed["heading_deg"] = float(hdg_m[1])
    elif head.startswith("CanyonPilot seat ") and len(parts) >= 6:
        parsed["type"] = "pilot_seat"
        parsed["team"] = int(parts[1].split()[1])
        role = parts[2].strip().lower()
        parsed["seat_role"] = role
        parsed["is_human"] = role == "observed"
        parsed["fit"] = parts[3].strip()
        jp = re.search(r"jets (\d+) poptart (\d+)", parts[4])
        if jp:
            parsed["jets_capable"] = bool(int(jp[1]))
            parsed["poptart_capable"] = bool(int(jp[2]))
        fl = re.search(r"map floor ([+-]?[\d.]+) cm", parts[5])
        if fl:
            parsed["map_floor_delta_cm"] = float(fl[1])
    elif head == "CanyonPilot control":
        parsed["type"] = "pilot_control"
        pm = re.search(r"pilot ([^|]+)", msg)
        tm = re.search(r"tactics v(\d+)", msg)
        if pm:
            parsed["pilot"] = pm[1].strip()
        if tm:
            parsed["tactics_version"] = int(tm[1])
    elif head == "CanyonPilot profile" and len(parts) >= 4:
        parsed["type"] = "pilot_profile"
        parsed["fit"] = parts[2].strip()
        parsed["profile_status"] = parts[3].strip()
    elif head == "CanyonBattle recording path" and len(parts) >= 2:
        parsed["type"] = "recording_path"
        parsed["recording_path"] = parts[1].strip()
    elif head == "CanyonBattle takeoff":
        parsed["type"] = "takeoff"
    elif head == "CanyonBattle landing":
        parsed["type"] = "landing"
    elif head == "CanyonPilot peek":
        parsed["type"] = "peek"
        parsed["peek_action"] = parts[3].strip() if len(parts) >= 4 else ""
        if len(parts) >= 5:
            tm = re.search(r"target (-?\d+) mount (-?\d+) rise ([+-]?[\d.]+)", parts[4])
            if tm:
                parsed["target"] = int(tm[1])
                parsed["mount"] = int(tm[2])
                parsed["rise_cm"] = float(tm[3])
    elif head == "CanyonPilot jets":
        parsed["type"] = "jets"
        parsed["jets_reason"] = parts[3].strip() if len(parts) >= 4 else ""
    elif head == "CanyonPilot first contact":
        parsed["type"] = "first_contact"
        tm = re.search(r"team (\d+)", msg)
        if tm:
            parsed["team"] = int(tm[1])
    elif head == "CanyonPilot search waypoint":
        parsed["type"] = "search_waypoint"
        tm = re.search(r"team (\d+)", msg)
        lm = re.search(r"leg (\d+)", msg)
        if tm:
            parsed["team"] = int(tm[1])
        if lm:
            parsed["leg"] = int(lm[1])
    return parsed


def iter_records(path: Path):
    opener = gzip.open if path.suffix.lower() == ".gz" else open
    with opener(path, "rt", encoding="utf-8-sig", errors="replace") as handle:
        for line_no, text in enumerate(handle, 1):
            rec = parse_line(text, line_no)
            if rec is not None:
                yield rec


def _nearest_motion(samples: list[dict[str, Any]], t: float, max_gap_s: float = 0.6) -> dict[str, Any] | None:
    if not samples:
        return None
    best = None
    best_dt = max_gap_s + 1e-9
    for s in samples:
        dt = abs(s["t"] - t)
        if dt < best_dt:
            best = s
            best_dt = dt
    return best


def _motion_in_window(samples: list[dict[str, Any]], t0: float, t1: float, pad_s: float = 0.13) -> list[dict[str, Any]]:
    return [s for s in samples if (t0 - pad_s) <= s["t"] <= (t1 + pad_s)]


def _summarize_motion_window(
    samples: list[dict[str, Any]],
    t0: float,
    t1: float,
    ally_samples: list[dict[str, Any]] | None = None,
) -> dict[str, Any]:
    win = _motion_in_window(samples, t0, t1)
    if not win:
        return {"recorded": False, "sample_count": 0}
    path_m = 0.0
    for prev, cur in zip(win, win[1:]):
        if prev["alive"] and cur["alive"] and 0.0 < cur["t"] - prev["t"] <= 0.6:
            path_m += _dist3d_m(prev["position_cm"], cur["position_cm"])
    net_m = _dist3d_m(win[0]["position_cm"], win[-1]["position_cm"])
    net_2d_m = _dist2d_m(win[0]["position_cm"], win[-1]["position_cm"])
    dz_m = (win[-1]["position_cm"][2] - win[0]["position_cm"][2]) / 100.0
    speeds = [abs(s["speed_cm_s"]) / 100.0 for s in win]
    throttles = [abs(s["throttle"]) for s in win]
    signed_throttles = [s["throttle"] for s in win]
    grounded_frac = sum(1 for s in win if s["grounded"]) / len(win)
    out: dict[str, Any] = {
        "recorded": True,
        "sample_count": len(win),
        "start_pos_cm": win[0]["position_cm"],
        "end_pos_cm": win[-1]["position_cm"],
        "path_m": round(path_m, 2),
        "net_displacement_m": round(net_m, 2),
        "net_2d_m": round(net_2d_m, 2),
        "elevation_delta_m": round(dz_m, 2),
        "mean_speed_mps": round(sum(speeds) / len(speeds), 2),
        "max_speed_mps": round(max(speeds), 2),
        "mean_abs_throttle": round(sum(throttles) / len(throttles), 3),
        "mean_throttle": round(sum(signed_throttles) / len(signed_throttles), 3),
        "grounded_frac": round(grounded_frac, 3),
    }
    if all("fuel" in s for s in win):
        out["fuel_start"] = round(win[0]["fuel"], 3)
        out["fuel_end"] = round(win[-1]["fuel"], 3)
    if len(win) >= 2 and all("supported_substep_seconds" in s and "powered_substep_seconds" in s for s in win[1:]):
        out["supported_s"] = round(sum(s["supported_substep_seconds"] for s in win[1:]), 4)
        out["powered_jet_s"] = round(sum(s["powered_substep_seconds"] for s in win[1:]), 4)
    if ally_samples:
        dists = []
        ally_alive_any = False
        for s in win:
            ally = _nearest_motion(ally_samples, s["t"], max_gap_s=0.35)
            if ally is not None:
                if ally["alive"]:
                    ally_alive_any = True
                dists.append(_dist2d_m(s["position_cm"], ally["position_cm"]))
        if dists:
            out["ally_dist_start_m"] = round(dists[0], 1)
            out["ally_dist_end_m"] = round(dists[-1], 1)
            out["ally_dist_min_m"] = round(min(dists), 1)
            out["ally_dist_max_m"] = round(max(dists), 1)
            out["ally_alive_during"] = ally_alive_any
    return out


def _segment_wingmate_schema_episodes(
    seat: int,
    seat_ctl: str,
    wm_decisions: list[dict[str, Any]],
    wm_maneuvers: list[dict[str, Any]],
    wm_ticks: list[dict[str, Any]],
    wm_outcomes_by_dec: dict[int, dict[str, Any]],
    match_end_t: float,
    death_t: float | None,
) -> list[dict[str, Any]]:
    """Build chronological episodes from Claude's CanyonWingmate 6-record JSON trace."""
    maneuver_eps: dict[int, dict[str, Any]] = {}
    ep_order: list[int] = []

    for m in wm_maneuvers:
        ep_id = _opt_int(m.get("ep"))
        if ep_id is None:
            continue
        phase = str(m.get("phase", "")).lower()
        if phase == "start":
            ep_order.append(ep_id)
            exposers_raw = m.get("exposers")
            exposers = [int(x) for x in exposers_raw if _opt_int(x) is not None] if isinstance(exposers_raw, list) else []
            step_m = _known_num(m.get("step_m"))
            maneuver_eps[ep_id] = {
                "source": "wingmate_maneuver",
                "ep_id": ep_id,
                "start_dec": _opt_int(m.get("dec")),
                "controller": "wingmate",
                "owner": "wingmate",
                "intent": str(m.get("name") or "unspecified"),
                "base_intent": None,
                "start_reason": str(m.get("why")) if m.get("why") is not None else None,
                "preempts": None if m.get("preempts") in (None, "", "none") else str(m.get("preempts")),
                "goal_cm": m.get("goal"),
                "goal_start_m": _known_num(m.get("goal_m")),
                "route_n": _opt_int(m.get("route_n")),
                "maneuver_target": _known_seat(m.get("target")),
                "maneuver_ally": _known_seat(m.get("ally")),
                "maneuver_ally_h": _opt_bool(m.get("ally_h")),
                "in_place": _opt_bool(m.get("in_place")),
                "lanes": _opt_int(m.get("lanes")),
                "choice": _opt_int(m.get("choice")),
                "stance": _nonempty_str(m.get("stance")),
                "shooting": _known_seat(m.get("shooting")),
                "support": _nonempty_str(m.get("support")),
                "ally_lane": _opt_int(m.get("ally_lane")) if "ally_lane" in m else None,
                "exposers": exposers,
                "step_m": step_m if (step_m is not None and step_m > 0.0) else None,
                "step_yaw": _finite(m.get("step_yaw")) if (step_m is not None and step_m > 0.0) else None,
                "role": _nonempty_str(m.get("role")),
                "anchor": _known_seat(m.get("anchor")),
                "quiet_s": _known_num(m.get("quiet_s")),
                "clock_left_start": _known_num(m.get("clock_left")),
                "replans": [],
                "end_result": None,
                "end_reason": None,
                "recorded_dur": None,
                "maneuver_out": None,
                "t_start": m["t"],
                "t_end": m["t"],
                "line_start": m["line"],
                "line_end": m["line"],
                "wm_decisions": [],
                "wm_ticks": [],
                "wm_outcomes": [],
                "decisions": [],
            }
        elif phase == "replan":
            ep = maneuver_eps.get(ep_id)
            if ep is not None:
                ep.setdefault("replans", []).append(
                    {
                        "t": round(m["t"], 3),
                        "line": m["line"],
                        "reason": _nonempty_str(m.get("reason")),
                        "replans": _opt_int(m.get("replans")),
                        "goal_m": _known_num(m.get("goal_m")),
                    }
                )
                if ep["end_result"] is None:
                    ep["t_end"] = max(ep["t_end"], m["t"])
                    ep["line_end"] = max(ep["line_end"], m["line"])
        elif phase == "end":
            ep = maneuver_eps.get(ep_id)
            if ep is None:
                ep_order.append(ep_id)
                dur = _finite(m.get("dur")) or 0.0
                ep = {
                    "source": "wingmate_maneuver",
                    "ep_id": ep_id,
                    "start_dec": None,
                    "controller": "wingmate",
                    "owner": "wingmate",
                    "intent": str(m.get("name") or "unspecified"),
                    "base_intent": None,
                    "start_reason": "start record missing",
                    "preempts": None,
                    "goal_cm": None,
                    "goal_start_m": None,
                    "route_n": None,
                    "maneuver_target": None,
                    "maneuver_ally": None,
                    "replans": [],
                    "t_start": max(0.0, m["t"] - dur),
                    "t_end": m["t"],
                    "line_start": m["line"],
                    "line_end": m["line"],
                    "wm_decisions": [],
                    "wm_ticks": [],
                    "wm_outcomes": [],
                    "decisions": [],
                }
                maneuver_eps[ep_id] = ep
            ep["t_end"] = max(ep["t_start"], m["t"])
            ep["line_end"] = m["line"]
            ep["end_result"] = m.get("result")
            ep["end_reason"] = m.get("reason")
            ep["recorded_dur"] = _finite(m.get("dur"))
            ep["maneuver_out"] = m.get("out") if isinstance(m.get("out"), dict) else None
            if isinstance(ep["maneuver_out"], dict):
                if ep.get("role") is None:
                    ep["role"] = _nonempty_str(ep["maneuver_out"].get("role"))
                if ep.get("anchor") is None:
                    ep["anchor"] = _known_seat(ep["maneuver_out"].get("anchor"))

    # Attach 1 Hz ticks to their episode ID; retain ep == -1 ticks for baseline-control spans.
    baseline_ticks: list[dict[str, Any]] = []
    for tk in wm_ticks:
        ep_id = _opt_int(tk.get("ep"))
        if ep_id is not None and ep_id in maneuver_eps:
            ep = maneuver_eps[ep_id]
            ep["wm_ticks"].append(tk)
            if ep["end_result"] is None:
                ep["t_end"] = max(ep["t_end"], tk["t"])
                ep["line_end"] = max(ep["line_end"], tk["line"])
        else:
            baseline_ticks.append(tk)

    # Close any open maneuver episodes cleanly.
    for ep in maneuver_eps.values():
        if ep["end_result"] is None:
            ep["end_reason"] = "destroyed" if (death_t is not None and death_t >= ep["t_start"]) else "unclosed (missing maneuver end record)"
            ep["t_end"] = death_t if (death_t is not None and death_t >= ep["t_start"]) else max(ep["t_end"], match_end_t)

    # Attach wingmate decisions either to their active maneuver episode or to baseline-control spans.
    baseline_decs: list[dict[str, Any]] = []
    for dec in wm_decisions:
        ep_id = _opt_int(dec.get("ep"))
        dec_id = _opt_int(dec.get("id"))
        if ep_id is not None and ep_id in maneuver_eps:
            ep = maneuver_eps[ep_id]
            ep["wm_decisions"].append(dec)
            if dec_id is not None and dec_id in wm_outcomes_by_dec:
                ep["wm_outcomes"].append(wm_outcomes_by_dec[dec_id])
        else:
            # Also attach start decision if dec matches ep.start_dec even if ep field was 0 pre-start.
            matched_start = next((e for e in maneuver_eps.values() if dec_id is not None and e.get("start_dec") == dec_id), None)
            if matched_start is not None:
                matched_start["wm_decisions"].append(dec)
                if dec_id in wm_outcomes_by_dec:
                    matched_start["wm_outcomes"].append(wm_outcomes_by_dec[dec_id])
            else:
                baseline_decs.append(dec)

    # Partition [0, seat_end_t] around maneuver episodes into disjoint non-maneuver gaps.
    seat_end_t = death_t if death_t is not None else match_end_t
    man_list = sorted(maneuver_eps.values(), key=lambda e: (e["t_start"], e["line_start"]))
    gaps: list[tuple[float, float]] = []
    cursor = 0.0
    for ep in man_list:
        if ep["t_start"] > cursor + 1e-6:
            gaps.append((cursor, ep["t_start"]))
        cursor = max(cursor, ep["t_end"])
    if seat_end_t > cursor + 1e-6 or (not man_list and not gaps):
        gaps.append((cursor, max(cursor, seat_end_t)))

    def _tick_base_intents(ticks: list[dict[str, Any]]) -> list[str]:
        if seat_ctl != "wingmate":
            return []
        seen: list[str] = []
        for tk in ticks:
            bi = _nonempty_str(tk.get("base_intent"))
            if bi and bi not in seen:
                seen.append(bi)
        return seen

    baseline_spans: list[dict[str, Any]] = []
    for g0, g1 in gaps:
        g_decs = [d for d in baseline_decs if g0 - 0.05 <= d["t"] < g1 - 1e-6 or (g1 >= seat_end_t - 1e-6 and g0 - 0.05 <= d["t"] <= g1 + 0.05)]
        g_ticks = [tk for tk in baseline_ticks if g0 - 1e-6 <= tk["t"] < g1 - 1e-6 or (g1 >= seat_end_t - 1e-6 and g0 - 1e-6 <= tk["t"] <= g1 + 0.05)]

        if not g_decs:
            # Keep an opening pre-eval span or any gap that recorded ticks.
            tk_intents = _tick_base_intents(g_ticks)
            if g0 == 0.0 and (g1 > 0.01 or g_ticks):
                l0 = g_ticks[0]["line"] if g_ticks else (man_list[0]["line_start"] if man_list else 1)
                l1 = g_ticks[-1]["line"] if g_ticks else l0
                gap_intent = " -> ".join(tk_intents) if tk_intents else "baseline_control"
                baseline_spans.append(
                    {
                        "source": "opening_pre_eval",
                        "ep_id": None,
                        "start_dec": None,
                        "controller": seat_ctl,
                        "owner": "wingmate" if tk_intents else "baseline",
                        "intent": gap_intent,
                        "base_intent": tk_intents[-1] if tk_intents else None,
                        "counterfactual_best": "none",
                        "start_reason": (
                            f"before first wingmate evaluation (base_intent={gap_intent})"
                            if tk_intents
                            else "before first wingmate evaluation"
                        ),
                        "preempts": None,
                        "goal_cm": None,
                        "goal_start_m": None,
                        "route_n": None,
                        "maneuver_target": None,
                        "maneuver_ally": None,
                        "end_result": None,
                        "end_reason": "first_eval",
                        "recorded_dur": None,
                        "maneuver_out": None,
                        "t_start": g0,
                        "t_end": g1,
                        "line_start": l0,
                        "line_end": l1,
                        "wm_decisions": [],
                        "wm_ticks": g_ticks,
                        "wm_outcomes": [],
                        "decisions": [],
                    }
                )
            elif g_ticks or (g1 - g0 > 0.05):
                prev_ep = next((e for e in reversed(man_list) if e["t_end"] <= g0 + 1e-6), None)
                if not g_ticks and prev_ep is not None and prev_ep.get("end_reason") == "match_end" and (g1 - g0) < 0.1:
                    continue
                l0 = (
                    g_ticks[0]["line"]
                    if g_ticks
                    else (prev_ep["line_end"] if prev_ep is not None else (man_list[0]["line_start"] if man_list else 1))
                )
                l1 = g_ticks[-1]["line"] if g_ticks else l0
                gap_intent = " -> ".join(tk_intents) if tk_intents else "baseline_control"
                baseline_spans.append(
                    {
                        "source": "wingmate_tick_span" if g_ticks else "baseline_gap",
                        "ep_id": None,
                        "start_dec": None,
                        "controller": seat_ctl,
                        "owner": "wingmate" if tk_intents else "baseline",
                        "intent": gap_intent,
                        "base_intent": tk_intents[-1] if tk_intents else None,
                        "counterfactual_best": "none",
                        "start_reason": (
                            f"between maneuvers (ticks only; base_intent={gap_intent})"
                            if tk_intents
                            else ("between maneuvers (ticks only)" if g_ticks else "between maneuvers (no decision/tick in gap)")
                        ),
                        "preempts": None,
                        "goal_cm": None,
                        "goal_start_m": None,
                        "route_n": None,
                        "maneuver_target": None,
                        "maneuver_ally": None,
                        "end_result": None,
                        "end_reason": "destroyed" if (death_t is not None and abs(g1 - death_t) < 0.1) else "gap_end",
                        "recorded_dur": None,
                        "maneuver_out": None,
                        "t_start": g0,
                        "t_end": g1,
                        "line_start": l0,
                        "line_end": l1,
                        "wm_decisions": [],
                        "wm_ticks": g_ticks,
                        "wm_outcomes": [],
                        "decisions": [],
                    }
                )
            continue

        # If this is the opening gap [0, g1) and the first decision occurs after t=0.05 s,
        # prepend a bounded opening pre-eval span [0, first_dec_t) so early fire/tick events are captured.
        gap_spans: list[dict[str, Any]] = []
        if g0 == 0.0 and g_decs[0]["t"] > 0.05:
            first_t = g_decs[0]["t"]
            pre_ticks = [tk for tk in g_ticks if tk["t"] < first_t - 1e-6]
            pre_intents = _tick_base_intents(pre_ticks)
            pre_intent_lbl = " -> ".join(pre_intents) if pre_intents else "baseline_control"
            l0 = pre_ticks[0]["line"] if pre_ticks else g_decs[0]["line"]
            l1 = pre_ticks[-1]["line"] if pre_ticks else g_decs[0]["line"]
            gap_spans.append(
                {
                    "source": "opening_pre_eval",
                    "ep_id": None,
                    "start_dec": None,
                    "controller": seat_ctl,
                    "owner": "wingmate" if pre_intents else "baseline",
                    "intent": pre_intent_lbl,
                    "base_intent": pre_intents[-1] if pre_intents else None,
                    "counterfactual_best": "none",
                    "start_reason": (
                        f"before first wingmate evaluation (base_intent={pre_intent_lbl})"
                        if pre_intents
                        else "before first wingmate evaluation"
                    ),
                    "preempts": None,
                    "goal_cm": None,
                    "goal_start_m": None,
                    "route_n": None,
                    "maneuver_target": None,
                    "maneuver_ally": None,
                    "end_result": None,
                    "end_reason": "first_eval",
                    "recorded_dur": None,
                    "maneuver_out": None,
                    "t_start": 0.0,
                    "t_end": first_t,
                    "line_start": l0,
                    "line_end": l1,
                    "wm_decisions": [],
                    "wm_ticks": pre_ticks,
                    "wm_outcomes": [],
                    "decisions": [],
                }
            )
            g_ticks = [tk for tk in g_ticks if tk["t"] >= first_t - 1e-6]

        cur_span: dict[str, Any] | None = None
        cur_key: tuple[str, str | None, str, int | None] | None = None
        for dec in g_decs:
            t = dec["t"]
            owner = str(dec.get("owner") or seat_ctl or "baseline")
            base_intent = _nonempty_str(dec.get("base_intent"))
            best = str(dec.get("best") or "none")
            ctx = dec.get("ctx") if isinstance(dec.get("ctx"), dict) else {}
            tgt = _known_seat(ctx.get("tgt"))
            key = (owner, base_intent, best, tgt)
            if cur_span is None or key != cur_key:
                if cur_span is not None:
                    cur_span["t_end"] = max(cur_span["t_start"], t)
                    gap_spans.append(cur_span)
                cur_key = key
                if owner == "wingmate" and base_intent is not None:
                    span_intent = base_intent
                    span_reason = (
                        f"owner=wingmate; base_intent={base_intent} (best eligible={best})"
                        if best != "none"
                        else f"owner=wingmate; base_intent={base_intent}"
                    )
                elif owner == "wingmate":
                    span_intent = f"wingmate_ordinary (best eligible: {best})" if best != "none" else "wingmate_ordinary"
                    span_reason = (
                        f"owner=wingmate; base_intent unrecorded (best eligible={best})"
                        if best != "none"
                        else "owner=wingmate; base_intent unrecorded"
                    )
                else:
                    span_intent = f"baseline_control (best eligible: {best})" if best != "none" else "baseline_control"
                    span_reason = (
                        f"owner={owner}; wingmate best eligible={best}"
                        if best != "none"
                        else f"owner={owner}; no maneuver eligible"
                    )
                cur_span = {
                    "source": "wingmate_decision_span",
                    "ep_id": None,
                    "start_dec": _opt_int(dec.get("id")),
                    "controller": seat_ctl,
                    "owner": owner,
                    "intent": span_intent,
                    "base_intent": base_intent,
                    "counterfactual_best": best,
                    "start_reason": span_reason,
                    "preempts": None,
                    "goal_cm": None,
                    "goal_start_m": None,
                    "route_n": None,
                    "maneuver_target": tgt,
                    "maneuver_ally": _known_seat(ctx.get("ally")),
                    "end_result": None,
                    "end_reason": None,
                    "recorded_dur": None,
                    "maneuver_out": None,
                    "t_start": t,
                    "t_end": t,
                    "line_start": dec["line"],
                    "line_end": dec["line"],
                    "wm_decisions": [dec],
                    "wm_ticks": [],
                    "wm_outcomes": [wm_outcomes_by_dec[dec["id"]]] if _opt_int(dec.get("id")) in wm_outcomes_by_dec else [],
                    "decisions": [],
                }
            else:
                cur_span["t_end"] = t
                cur_span["line_end"] = dec["line"]
                cur_span["wm_decisions"].append(dec)
                dec_id = _opt_int(dec.get("id"))
                if dec_id is not None and dec_id in wm_outcomes_by_dec:
                    cur_span["wm_outcomes"].append(wm_outcomes_by_dec[dec_id])

        if cur_span is not None:
            cur_span["t_end"] = max(cur_span["t_start"], g1)
            cur_span["end_reason"] = (
                "destroyed" if (death_t is not None and abs(g1 - death_t) < 0.1) else "span_end"
            )
            gap_spans.append(cur_span)

        # Attach gap's ep == -1 ticks strictly to the enclosing span inside this gap.
        for tk in g_ticks:
            for i_sp, sp in enumerate(gap_spans):
                if sp["source"] == "opening_pre_eval":
                    continue
                is_last_sp = i_sp == len(gap_spans) - 1
                if sp["t_start"] - 1e-6 <= tk["t"] < sp["t_end"] - 1e-6 or (is_last_sp and sp["t_start"] - 1e-6 <= tk["t"] <= sp["t_end"] + 0.05):
                    sp["wm_ticks"].append(tk)
                    sp["line_end"] = max(sp["line_end"], tk["line"])
                    break
        baseline_spans.extend(gap_spans)

    combined = man_list + baseline_spans
    combined.sort(key=lambda e: (e["t_start"], e["line_start"]))
    return combined


def _baseline_regime(dec: dict[str, Any]) -> tuple[str, int | None]:
    search = dec.get("search")
    fire = dec.get("fire")
    sees = dec.get("sees", 0)
    spots = dec.get("spots", 0)
    intent_tgt = dec.get("intent")
    if fire == 0:
        label = "hold_cool_request"
    elif fire == 4:
        label = "escape_sprint_request"
    elif search and search != "off":
        label = f"search_{search}"
    elif sees > 0:
        f_lbl = FIRE_CHOICE_LABELS.get(fire, f"fire_{fire}")
        label = f"direct_contact ({f_lbl})"
    elif spots > 0:
        label = "allied_spot_only"
    else:
        label = "no_contact_advance" if (dec.get("move", 0.0) >= 0.25) else "no_contact_hold"
    return label, intent_tgt if isinstance(intent_tgt, int) and intent_tgt >= 0 else None


def _segment_baseline_episodes(
    seat: int,
    controller: str,
    is_human: bool,
    decisions: list[dict[str, Any]],
    motions: list[dict[str, Any]],
    seat_events: list[dict[str, Any]],
    match_end_t: float,
    death_t: float | None,
) -> list[dict[str, Any]]:
    """Build chronological episodes from baseline native logs without inventing reasons."""
    if is_human:
        all_t = [e["t"] for e in motions + seat_events if "t" in e]
        if not all_t:
            return []
        t0 = min(all_t)
        t1 = death_t if death_t is not None else max(max(all_t), match_end_t)
        lines = [e["line"] for e in motions + seat_events if "line" in e]
        return [
            {
                "source": "human_observed",
                "controller": "human (observed)",
                "owner": "human",
                "intent": "human_controlled",
                "start_reason": "not recorded (human seat)",
                "end_reason": "destroyed" if death_t is not None else "match_end",
                "t_start": t0,
                "t_end": t1,
                "line_start": min(lines),
                "line_end": max(lines),
                "decisions": [],
                "wm_decisions": [],
                "wm_ticks": [],
                "wm_outcomes": [],
            }
        ]

    if not decisions:
        if not motions and not seat_events:
            return []
        all_t = [e["t"] for e in motions + seat_events if "t" in e]
        lines = [e["line"] for e in motions + seat_events if "line" in e]
        return [
            {
                "source": "motion_only",
                "controller": controller,
                "owner": controller,
                "intent": "unrecorded (no pilot decision log)",
                "start_reason": "not recorded",
                "end_reason": "destroyed" if death_t is not None else "match_end",
                "t_start": min(all_t),
                "t_end": death_t if death_t is not None else max(max(all_t), match_end_t),
                "line_start": min(lines),
                "line_end": max(lines),
                "decisions": [],
                "wm_decisions": [],
                "wm_ticks": [],
                "wm_outcomes": [],
            }
        ]

    episodes: list[dict[str, Any]] = []
    cur: dict[str, Any] | None = None
    cur_key: tuple[str, int | None] | None = None

    override_times = sorted(
        e["t"]
        for e in seat_events
        if e["type"] in {"detour", "mutual_yield", "mutual_yield_end"} and "t" in e
    )

    for dec in decisions:
        t = dec["t"]
        if death_t is not None and t > death_t + 0.05:
            break
        key = _baseline_regime(dec)
        split_for_override = (
            cur is not None
            and any(cur["t_end"] < ot <= t for ot in override_times)
        )
        if cur is None or key != cur_key or split_for_override:
            if cur is not None:
                cur["t_end"] = t
                cur["line_end"] = dec["line"]
                episodes.append(cur)
            cur_key = key
            cur = {
                "source": "baseline_pilot_log",
                "controller": controller,
                "owner": controller,
                "intent": key[0],
                "intent_target": key[1],
                "start_reason": "not recorded (baseline CanyonPilot log only)",
                "end_reason": None,
                "t_start": t,
                "t_end": t,
                "line_start": dec["line"],
                "line_end": dec["line"],
                "decisions": [dec],
                "wm_decisions": [],
                "wm_ticks": [],
                "wm_outcomes": [],
            }
        else:
            cur["t_end"] = t
            cur["line_end"] = dec["line"]
            cur["decisions"].append(dec)

    if cur is not None:
        cur["t_end"] = death_t if (death_t is not None and death_t >= cur["t_start"]) else max(cur["t_end"], match_end_t)
        cur["end_reason"] = "destroyed" if death_t is not None else "match_end"
        episodes.append(cur)

    return episodes


def _summarize_command_block(ep: dict[str, Any]) -> dict[str, Any]:
    ticks = ep.get("wm_ticks") or []
    wm_decs = ep.get("wm_decisions") or []
    decs = ep.get("decisions") or []

    if ticks:
        drives, base_drives, steers, jets_flags, twist_flags, fire_flags = [], [], [], [], [], []
        motor_counts: collections.Counter[str] = collections.Counter()
        over_counts: collections.Counter[str] = collections.Counter()
        assist_counts: collections.Counter[str] = collections.Counter()
        rej_counts: collections.Counter[str] = collections.Counter()
        tick_base_intents: list[str] = []
        released_ticks = 0
        fg_samples = 0
        fg_gates: collections.Counter[str] = collections.Counter()
        fg_reqs: list[int] = []
        fg_tgts: list[int] = []
        fg_fallback = 0
        fg_aim_blk_t = 0
        fg_aim_blk_mask = 0
        fg_ally_blk_t = 0
        fg_ally_blk_mask = 0
        fg_ppc_wait_t = 0
        fg_rel_chg_t = 0
        fg_rel_chg_mask = 0
        fg_pre_lane_t = 0
        fg_pre_lane_mask = 0
        fg_post_lane_t = 0
        fg_post_lane_mask = 0
        fg_post_bud_t = 0
        fg_post_bud_mask = 0
        fg_arm_err: list[float] = []
        fg_torso_err: list[float] = []
        fg_tol: list[float] = []
        for tk in ticks:
            if isinstance(tk.get("motor"), str):
                motor_counts[tk["motor"]] += 1
            if (bi := _nonempty_str(tk.get("base_intent"))) is not None and bi not in tick_base_intents:
                tick_base_intents.append(bi)
            if _opt_bool(tk.get("released")) is True:
                released_ticks += 1
            if isinstance(tk.get("fire"), dict):
                f = tk["fire"]
                fg_samples += 1
                if (g := _nonempty_str(f.get("gate"))) is not None:
                    fg_gates[g] += 1
                if (rq := _known_seat(f.get("request"))) is not None and rq not in fg_reqs:
                    fg_reqs.append(rq)
                if (tg := _known_seat(f.get("target"))) is not None and tg not in fg_tgts:
                    fg_tgts.append(tg)
                if _opt_bool(f.get("fallback")) is True:
                    fg_fallback += 1
                if (ab := _opt_int(f.get("aim_blocked_mounts"))) is not None and ab != 0:
                    fg_aim_blk_t += 1
                    fg_aim_blk_mask |= ab
                if (alb := _opt_int(f.get("ally_blocked_mounts"))) is not None and alb != 0:
                    fg_ally_blk_t += 1
                    fg_ally_blk_mask |= alb
                if (wp := _opt_int(f.get("waiting_for_ppc"))) is not None and wp != 0:
                    fg_ppc_wait_t += 1
                if (rc := _opt_int(f.get("release_charged"))) is not None and rc != 0:
                    fg_rel_chg_t += 1
                    fg_rel_chg_mask |= rc
                if (bl := _opt_int(f.get("before_lane"))) is not None and bl != 0:
                    fg_pre_lane_t += 1
                    fg_pre_lane_mask |= bl
                if (al := _opt_int(f.get("after_lane"))) is not None and al != 0:
                    fg_post_lane_t += 1
                    fg_post_lane_mask |= al
                if (abud := _opt_int(f.get("after_budget"))) is not None and abud != 0:
                    fg_post_bud_t += 1
                    fg_post_bud_mask |= abud
                if (ae := _known_num(f.get("arm_error_deg"))) is not None:
                    fg_arm_err.append(ae)
                if (te := _known_num(f.get("torso_error_deg"))) is not None:
                    fg_torso_err.append(te)
                if (tl := _known_num(f.get("tolerance_deg"))) is not None:
                    fg_tol.append(tl)
            if isinstance(tk.get("over"), list):
                for ov in tk["over"]:
                    if isinstance(ov, str) and ov:
                        over_counts[ov] += 1
            if isinstance(tk.get("assist"), str) and tk["assist"]:
                assist_counts[tk["assist"]] += 1
            if isinstance(tk.get("rej"), str) and tk["rej"] not in ("", "none"):
                rej_counts[tk["rej"]] += 1
            base = tk.get("base") if isinstance(tk.get("base"), dict) else {}
            if (bd := _finite(base.get("drive"))) is not None:
                base_drives.append(bd)
            cmd = tk.get("cmd") if isinstance(tk.get("cmd"), dict) else {}
            d = _finite(cmd.get("drive"))
            s = _finite(cmd.get("steer"))
            j = _opt_bool(cmd.get("jets"))
            tw = _opt_bool(cmd.get("twisting"))
            trig = _opt_int(cmd.get("trig"))
            taps = _opt_int(cmd.get("taps"))
            if d is not None:
                drives.append(d)
            if s is not None:
                steers.append(s)
            if j is not None:
                jets_flags.append(j)
            if tw is not None:
                twist_flags.append(tw)
            if trig is not None or taps is not None:
                fire_flags.append(bool((trig or 0) | (taps or 0)))
        out: dict[str, Any] = {
            "level": "motor_command",
            "samples": len(ticks),
            "motor_modes": dict(motor_counts),
            "mean_drive": round(sum(drives) / len(drives), 3) if drives else None,
            "mean_abs_drive": round(sum(abs(x) for x in drives) / len(drives), 3) if drives else None,
            "mean_abs_steer": round(sum(abs(x) for x in steers) / len(steers), 3) if steers else None,
            "jets_active_frac": round(sum(jets_flags) / len(jets_flags), 3) if jets_flags else None,
            "twisting_frac": round(sum(twist_flags) / len(twist_flags), 3) if twist_flags else None,
            "fire_commanded_frac": round(sum(fire_flags) / len(fire_flags), 3) if fire_flags else None,
        }
        if base_drives:
            out["base_mean_abs_drive"] = round(sum(abs(x) for x in base_drives) / len(base_drives), 3)
        if over_counts:
            out["over_layers"] = dict(over_counts)
        if assist_counts:
            out["assists"] = dict(assist_counts)
        if rej_counts:
            out["rejections"] = dict(rej_counts)
        if released_ticks:
            out["released_ticks"] = released_ticks
        if tick_base_intents:
            out["base_intents"] = tick_base_intents
        if fg_samples:
            fg_out: dict[str, Any] = {
                "samples": fg_samples,
                "gates": dict(fg_gates),
                "before_lane_mask": fg_pre_lane_mask,
                "after_lane_mask": fg_post_lane_mask,
                "after_budget_mask": fg_post_bud_mask,
            }
            if fg_reqs:
                fg_out["requested_targets"] = fg_reqs
            if fg_tgts:
                fg_out["targets"] = fg_tgts
            if fg_fallback:
                fg_out["fallback_ticks"] = fg_fallback
            if fg_aim_blk_t:
                fg_out["aim_blocked_ticks"] = fg_aim_blk_t
                fg_out["aim_blocked_mounts_mask"] = fg_aim_blk_mask
            if fg_ally_blk_t:
                fg_out["ally_blocked_ticks"] = fg_ally_blk_t
                fg_out["ally_blocked_mounts_mask"] = fg_ally_blk_mask
            if fg_ppc_wait_t:
                fg_out["waiting_for_ppc_ticks"] = fg_ppc_wait_t
            if fg_rel_chg_t:
                fg_out["release_charged_ticks"] = fg_rel_chg_t
                fg_out["release_charged_mask"] = fg_rel_chg_mask
            if fg_pre_lane_t:
                fg_out["before_lane_ticks"] = fg_pre_lane_t
            if fg_post_lane_t:
                fg_out["after_lane_ticks"] = fg_post_lane_t
            if fg_post_bud_t:
                fg_out["after_budget_ticks"] = fg_post_bud_t
            if fg_arm_err:
                fg_out["arm_error_deg_range"] = [round(min(fg_arm_err), 2), round(max(fg_arm_err), 2)]
            if fg_torso_err:
                fg_out["torso_error_deg_range"] = [round(min(fg_torso_err), 2), round(max(fg_torso_err), 2)]
            if fg_tol:
                fg_out["tolerance_deg_range"] = [round(min(fg_tol), 2), round(max(fg_tol), 2)]
            out["fire_gate"] = fg_out
        if ep.get("goal_start_m") is not None:
            out["goal_start_m"] = round(ep["goal_start_m"], 1)
        m_out = ep.get("maneuver_out")
        if isinstance(m_out, dict) and _known_num(m_out.get("goal_m1")) is not None:
            out["goal_end_m"] = round(_known_num(m_out.get("goal_m1")), 1)
        elif ticks:
            g_last = _known_num(ticks[-1].get("goal_m"))
            if g_last is not None:
                out["goal_end_m"] = round(g_last, 1)
        return out

    if wm_decs:
        fwds, strs, twists, jets, fires = [], [], [], [], set()
        dec_motor_counts: collections.Counter[str] = collections.Counter()
        for r in wm_decs:
            if isinstance(r.get("motor"), str) and r["motor"]:
                dec_motor_counts[r["motor"]] += 1
            act = r.get("act") if isinstance(r.get("act"), dict) else {}
            if (v := _finite(act.get("fwd"))) is not None:
                fwds.append(v)
            if (v := _finite(act.get("str"))) is not None:
                strs.append(v)
            if (v := _finite(act.get("twist"))) is not None:
                twists.append(v)
            if (v := _finite(act.get("jet"))) is not None:
                jets.append(v)
            if (f := _opt_int(act.get("fire"))) is not None:
                fires.add(f)
        out = {
            "level": "tactical_action",
            "samples": len(wm_decs),
            "mean_move": round(sum(fwds) / len(fwds), 3) if fwds else None,
            "mean_abs_move": round(sum(abs(x) for x in fwds) / len(fwds), 3) if fwds else None,
            "mean_abs_strafe": round(sum(abs(x) for x in strs) / len(strs), 3) if strs else None,
            "mean_abs_twist": round(sum(abs(x) for x in twists) / len(twists), 3) if twists else None,
            "max_jet_request": round(max(jets), 3) if jets else None,
            "fire_choices": [FIRE_CHOICE_LABELS.get(f, str(f)) for f in sorted(fires)],
        }
        if dec_motor_counts:
            out["decision_motor_modes"] = dict(dec_motor_counts)
        if ep.get("goal_start_m") is not None:
            out["goal_start_m"] = round(ep["goal_start_m"], 1)
        m_out = ep.get("maneuver_out")
        if isinstance(m_out, dict) and _known_num(m_out.get("goal_m1")) is not None:
            out["goal_end_m"] = round(_known_num(m_out.get("goal_m1")), 1)
        return out

    if decs:
        moves = [d["move"] for d in decs if "move" in d]
        strafes = [d["strafe"] for d in decs if "strafe" in d]
        twists = [d["twist"] for d in decs if "twist" in d]
        jets = [d["jet"] for d in decs if "jet" in d]
        fires = sorted({d["fire"] for d in decs if "fire" in d})
        return {
            "level": "pre_motor_request",
            "samples": len(decs),
            "mean_move": round(sum(moves) / len(moves), 3) if moves else None,
            "mean_abs_move": round(sum(abs(x) for x in moves) / len(moves), 3) if moves else None,
            "mean_abs_strafe": round(sum(abs(x) for x in strafes) / len(strafes), 3) if strafes else None,
            "mean_abs_twist": round(sum(abs(x) for x in twists) / len(twists), 3) if twists else None,
            "max_jet_request": round(max(jets), 3) if jets else None,
            "fire_choices": [FIRE_CHOICE_LABELS.get(f, str(f)) for f in fires],
        }
    return {"level": "unrecorded", "samples": 0}


def _summarize_context_block(
    ep: dict[str, Any],
    decs_in_win: list[dict[str, Any]],
    motion_summary: dict[str, Any],
    ally_seat: int | None,
    ally_is_human: bool | None,
) -> dict[str, Any]:
    wm_decs = ep.get("wm_decisions") or []
    wm_ticks = ep.get("wm_ticks") or []
    ctx_out: dict[str, Any] = {
        "ally_seat": ally_seat,
        "ally_is_human": ally_is_human,
    }
    if motion_summary.get("recorded") and "ally_dist_start_m" in motion_summary:
        ctx_out["ally_dist_m"] = {
            "start": motion_summary["ally_dist_start_m"],
            "end": motion_summary["ally_dist_end_m"],
            "min": motion_summary["ally_dist_min_m"],
            "max": motion_summary["ally_dist_max_m"],
            "ally_alive_during": motion_summary.get("ally_alive_during"),
        }

    if wm_decs or wm_ticks or ep.get("source") == "wingmate_maneuver":
        targets: list[int] = []
        navs: list[int] = []
        sees_vals, spots_vals, ranges, tgt_ages, heats, fuels, ready_vals, loaded_vals = [], [], [], [], [], [], [], []
        hull_vals, hp_vals, spd_vals, eff_vals, nearby_vals = [], [], [], [], []
        lane_vals, cover_vals, exposed_vals, threats_vals = [], [], [], []
        ally_dists, ally_hulls, ally_drops, ally_targets, ally_alive_vals = [], [], [], [], []
        ally_lane_vals: list[int] = []
        ally_lane_unknown = 0
        last_ally_lanes: dict[str, int] | None = None
        clock_left_vals: list[float] = []
        stances: list[str] = []
        elig_last: dict[str, str] | None = None
        best_options: list[str] = []

        if ep.get("maneuver_ally_h") is not None:
            ctx_out["ally_is_human"] = ep["maneuver_ally_h"]
        if ep.get("stance"):
            stances.append(str(ep["stance"]))

        for r in wm_decs:
            best = r.get("best")
            if isinstance(best, str) and best not in best_options:
                best_options.append(best)
            if isinstance(r.get("elig"), dict):
                elig_last = {str(k): str(v) for k, v in r["elig"].items()}
            c = r.get("ctx")
            if not isinstance(c, dict):
                continue
            if (v := _known_num(c.get("hull"))) is not None:
                hull_vals.append(v)
            if (v := _known_num(c.get("hp"))) is not None:
                hp_vals.append(v)
            if (v := _known_num(c.get("spd"))) is not None:
                spd_vals.append(v)
            if (v := _known_num(c.get("eff_m"))) is not None:
                eff_vals.append(v)
            if (tgt := _known_seat(c.get("tgt"))) is not None and tgt not in targets:
                targets.append(tgt)
            if (nav := _known_seat(c.get("nav"))) is not None and nav not in navs:
                navs.append(nav)
            if (v := _opt_int(c.get("sees"))) is not None and v >= 0:
                sees_vals.append(v)
            if (v := _opt_int(c.get("spots"))) is not None and v >= 0:
                spots_vals.append(v)
            if (v := _known_num(c.get("tgt_m"))) is not None:
                ranges.append(v)
            if (v := _known_num(c.get("tgt_age"))) is not None:
                tgt_ages.append(v)
            if (v := _as_pct(_known_num(c.get("heat")))) is not None:
                heats.append(v)
            if (v := _as_pct(_known_num(c.get("fuel")))) is not None:
                fuels.append(v)
            if (v := _known_num(c.get("ready"))) is not None:
                ready_vals.append(v)
            if (v := _known_num(c.get("loaded"))) is not None:
                loaded_vals.append(v)
            if (v := _known_num(c.get("lane"))) is not None:
                lane_vals.append(v)
            if (v := _known_num(c.get("cover_m"))) is not None:
                cover_vals.append(v)
            if (b := _opt_bool(c.get("exposed"))) is not None:
                exposed_vals.append(b)
            if (v := _opt_int(c.get("threats"))) is not None and v >= 0:
                threats_vals.append(v)
            if (v := _opt_int(c.get("nearby"))) is not None and v >= 0:
                nearby_vals.append(v)
            if (v := _known_num(c.get("ally_m"))) is not None:
                ally_dists.append(v)
            if (b := _opt_bool(c.get("ally_alive"))) is not None:
                ally_alive_vals.append(b)
            if (v := _known_num(c.get("ally_hull"))) is not None:
                ally_hulls.append(v)
            if (v := _known_num(c.get("ally_drop3"))) is not None:
                ally_drops.append(v)
            if _opt_bool(c.get("ally_tgt_known")):
                if (at := _known_seat(c.get("ally_tgt"))) is not None and at not in ally_targets:
                    ally_targets.append(at)
            if _opt_bool(c.get("ally_h")) is not None:
                ctx_out["ally_is_human"] = _opt_bool(c.get("ally_h"))
            if (as_id := _known_seat(c.get("ally"))) is not None:
                ctx_out["ally_seat"] = as_id
            if "ally_lane" in c:
                al = _opt_int(c.get("ally_lane"))
                if al is not None:
                    if al >= 0:
                        ally_lane_vals.append(al)
                    else:
                        ally_lane_unknown += 1
            if isinstance(c.get("ally_lanes"), dict) and c["ally_lanes"]:
                parsed_al = {str(k): int(v) for k, v in c["ally_lanes"].items() if _opt_int(v) is not None}
                if parsed_al:
                    last_ally_lanes = parsed_al
            if (cl := _known_num(c.get("clock_left"))) is not None:
                clock_left_vals.append(cl)
            if (st := _nonempty_str(c.get("stance"))) is not None and st not in stances:
                stances.append(st)

        for tk in wm_ticks:
            if (v := _as_pct(_known_num(tk.get("heat")))) is not None:
                heats.append(v)
            if (v := _known_num(tk.get("ally_m"))) is not None:
                ally_dists.append(v)

        m_out = ep.get("maneuver_out")
        if isinstance(m_out, dict):
            if (v := _known_num(m_out.get("ally_m0"))) is not None and not ally_dists:
                ally_dists.append(v)
            if (v := _known_num(m_out.get("ally_m1"))) is not None:
                ally_dists.append(v)

        if ep.get("maneuver_target") is not None and ep["maneuver_target"] not in targets:
            targets.append(ep["maneuver_target"])
        ctx_out["targets"] = targets
        ctx_out["nav_contacts"] = navs
        if best_options:
            ctx_out["best_eligible_options"] = best_options
        if elig_last:
            ctx_out["last_eligibility"] = elig_last
        if hull_vals:
            ctx_out["hull_range"] = [round(min(hull_vals), 3), round(max(hull_vals), 3)]
        if hp_vals:
            ctx_out["hp_range"] = [round(min(hp_vals), 3), round(max(hp_vals), 3)]
        if spd_vals:
            ctx_out["ctx_speed_mps_range"] = [round(min(spd_vals), 1), round(max(spd_vals), 1)]
        if eff_vals:
            ctx_out["eff_range_m"] = round(eff_vals[-1], 0)
        if sees_vals:
            ctx_out["sees_range"] = [min(sees_vals), max(sees_vals)]
        if spots_vals:
            ctx_out["spots_range"] = [min(spots_vals), max(spots_vals)]
        if ranges:
            ctx_out["target_range_m"] = [round(min(ranges), 1), round(max(ranges), 1)]
        if tgt_ages:
            ctx_out["target_age_s_range"] = [round(min(tgt_ages), 2), round(max(tgt_ages), 2)]
        if heats:
            ctx_out["heat_pct_range"] = [round(min(heats), 1), round(max(heats), 1)]
        if fuels:
            ctx_out["fuel_pct_range"] = [round(min(fuels), 1), round(max(fuels), 1)]
        if ready_vals:
            ctx_out["ready_range"] = [round(min(ready_vals), 2), round(max(ready_vals), 2)]
        if loaded_vals:
            ctx_out["loaded_range"] = [round(min(loaded_vals), 2), round(max(loaded_vals), 2)]
        if lane_vals:
            ctx_out["muzzle_lane_range"] = [round(min(lane_vals), 2), round(max(lane_vals), 2)]
        if cover_vals:
            ctx_out["cover_m_range"] = [round(min(cover_vals), 1), round(max(cover_vals), 1)]
        if exposed_vals:
            ctx_out["exposed_frac"] = round(sum(exposed_vals) / len(exposed_vals), 2)
        if threats_vals:
            ctx_out["threats_max"] = max(threats_vals)
        if nearby_vals:
            ctx_out["nearby_allies_max"] = max(nearby_vals)
        if ally_alive_vals:
            ctx_out["ally_alive_during"] = any(ally_alive_vals)
        if ally_dists and "ally_dist_m" not in ctx_out:
            ctx_out["ally_dist_m"] = {
                "start": round(ally_dists[0], 1),
                "end": round(ally_dists[-1], 1),
                "min": round(min(ally_dists), 1),
                "max": round(max(ally_dists), 1),
            }
        if ally_hulls:
            ctx_out["ally_hull_range"] = [round(min(ally_hulls), 2), round(max(ally_hulls), 2)]
        if ally_drops:
            ctx_out["ally_drop3_max"] = round(max(ally_drops), 3)
        if ally_targets:
            ctx_out["ally_targets"] = ally_targets
        if ally_lane_vals:
            ctx_out["ally_lane_range"] = [min(ally_lane_vals), max(ally_lane_vals)]
        elif ally_lane_unknown:
            ctx_out["ally_lane_status"] = "no_legal_report"
        if last_ally_lanes:
            ctx_out["last_ally_lanes"] = last_ally_lanes
        if ep.get("support"):
            ctx_out["support"] = ep["support"]
        if ep.get("exposers"):
            ctx_out["exposers"] = ep["exposers"]
        if ep.get("ally_lane") is not None:
            ctx_out["start_ally_lane"] = ep["ally_lane"]
        if ep.get("step_m") is not None:
            ctx_out["step_m"] = round(ep["step_m"], 1)
        if ep.get("role"):
            ctx_out["role"] = ep["role"]
        if ep.get("anchor") is not None:
            ctx_out["anchor_seat"] = ep["anchor"]
        if ep.get("quiet_s") is not None:
            ctx_out["quiet_s"] = round(ep["quiet_s"], 1)
        if clock_left_vals:
            ctx_out["clock_left_s"] = {"start": round(clock_left_vals[0], 1), "end": round(clock_left_vals[-1], 1)}
        elif ep.get("clock_left_start") is not None:
            cl0 = round(ep["clock_left_start"], 1)
            ctx_out["clock_left_s"] = {"start": cl0, "end": cl0}
        if stances:
            ctx_out["stances"] = stances
        ctx_out["muzzle_geometry_recorded"] = bool(lane_vals)
        return ctx_out

    if decs_in_win:
        sees = [d["sees"] for d in decs_in_win if "sees" in d]
        spots = [d["spots"] for d in decs_in_win if "spots" in d]
        heats = [d["heat"] for d in decs_in_win if "heat" in d]
        fuels = [d["fuel"] for d in decs_in_win if "fuel" in d]
        targets = sorted({d["intent"] for d in decs_in_win if isinstance(d.get("intent"), int) and d["intent"] >= 0})
        navs = sorted({d["nav"] for d in decs_in_win if isinstance(d.get("nav"), int) and d["nav"] >= 0})
        ctx_out["targets"] = targets
        ctx_out["nav_contacts"] = navs
        if sees:
            ctx_out["sees_range"] = [min(sees), max(sees)]
        if spots:
            ctx_out["spots_range"] = [min(spots), max(spots)]
        if heats:
            ctx_out["heat_pct_range"] = [min(heats), max(heats)]
        if fuels:
            ctx_out["fuel_pct_range"] = [min(fuels), max(fuels)]
    ctx_out["muzzle_geometry_recorded"] = False
    return ctx_out


def _in_ep_window(t: float, t0: float, t1: float, inclusive_end: bool) -> bool:
    eps = 1e-6
    if inclusive_end or t1 <= t0 + eps:
        return (t0 - eps) <= t <= (t1 + eps)
    return (t0 - eps) <= t < (t1 - eps)


def _summarize_outcome_block(
    seat: int,
    t0: float,
    t1: float,
    inclusive_end: bool,
    has_events: bool,
    dealt_hook_active: bool | None,
    fires: list[dict[str, Any]],
    hits: list[dict[str, Any]],
    airborne_releases: list[dict[str, Any]],
    seat_events: list[dict[str, Any]],
    ep: dict[str, Any],
) -> dict[str, Any]:
    detours = [e for e in seat_events if e["type"] == "detour" and _in_ep_window(e["t"], t0, t1, inclusive_end)]
    yields = [e for e in seat_events if e["type"] in {"mutual_yield", "mutual_yield_end", "mutual_yield_no_exit"} and _in_ep_window(e["t"], t0, t1, inclusive_end)]
    sweeps = [e for e in seat_events if e["type"] == "blocked_sweep" and _in_ep_window(e["t"], t0, t1, inclusive_end)]
    takeoffs = [e for e in seat_events if e["type"] == "takeoff" and _in_ep_window(e["t"], t0, t1, inclusive_end)]
    landings = [e for e in seat_events if e["type"] == "landing" and _in_ep_window(e["t"], t0, t1, inclusive_end)]
    air_rel = [e for e in airborne_releases if _in_ep_window(e["t"], t0, t1, inclusive_end)]

    out: dict[str, Any] = {
        "combat_events_recorded": has_events,
        "end_result": ep.get("end_result"),
        "end_reason": ep.get("end_reason"),
        "detours": len(detours),
        "yield_events": len(yields),
        "blocked_sweeps": len(sweeps),
        "takeoffs": len(takeoffs),
        "landings": len(landings),
        "airborne_releases": sum(e["count"] for e in air_rel),
    }

    if isinstance(ep.get("maneuver_out"), dict):
        mo = dict(ep["maneuver_out"])
        for neg_key in ("ally_m0", "ally_m1", "goal_m1", "volley_t", "opp_t", "window", "turn_s", "charge_s", "shooting", "ally_lane", "anchor"):
            if neg_key in mo and _known_num(mo[neg_key]) is None:
                mo[neg_key] = None
        if dealt_hook_active is False:
            mo["dealt_note"] = "unhooked (end.dealt_hook=0)"
        out["maneuver_out"] = mo
    if ep.get("replans"):
        out["replans"] = ep["replans"]

    wm_outcomes = ep.get("wm_outcomes") or []
    if wm_outcomes:
        first_out = wm_outcomes[0]
        out["decision_outcome"] = {
            "dec": first_out.get("dec"),
            "trunc": bool(first_out.get("trunc")),
            "h4": first_out.get("h4"),
            "h12": first_out.get("h12"),
            "dealt_hook_active": dealt_hook_active,
        }

    if has_events:
        w_fires = [f for f in fires if f["seat"] == seat and _in_ep_window(f["t"], t0, t1, inclusive_end)]
        w_dealt = [h for h in hits if h["seat"] == seat and not h["friendly"] and _in_ep_window(h["t"], t0, t1, inclusive_end)]
        w_ff = [h for h in hits if h["seat"] == seat and h["friendly"] and _in_ep_window(h["t"], t0, t1, inclusive_end)]
        w_recv = [h for h in hits if h["victim"] == seat and _in_ep_window(h["t"], t0, t1, inclusive_end)]
        out.update(
            {
                "weapon_releases": sum(f["count"] for f in w_fires),
                "enemy_damage_dealt": round(sum(h["damage"] for h in w_dealt), 2),
                "friendly_damage_dealt": round(sum(h["damage"] for h in w_ff), 2),
                "damage_received": round(sum(h["damage"] for h in w_recv), 2),
                "kills": sum(1 for h in w_dealt if h["killed"]),
                "destroyed": any(h["killed"] for h in w_recv),
            }
        )
    return out


def _detect_surprising_stretches(
    seats_meta: dict[int, dict[str, Any]],
    motions_by_seat: dict[int, list[dict[str, Any]]],
    decisions_by_seat: dict[int, list[dict[str, Any]]],
    wm_decs_by_seat: dict[int, list[dict[str, Any]]],
    wm_ticks_by_seat: dict[int, list[dict[str, Any]]],
    events_by_seat: dict[int, list[dict[str, Any]]],
    episodes_by_seat: dict[int, list[dict[str, Any]]],
    formatted_eps_by_seat: dict[int, list[dict[str, Any]]],
    fires: list[dict[str, Any]],
    hits: list[dict[str, Any]],
    has_events: bool,
    first_contact_t: float | None,
) -> list[dict[str, Any]]:
    stretches: list[dict[str, Any]] = []

    # 1. Command / throttle vs. actual movement mismatch (>= 4 s, <= 4 m radius) + unsupported hover.
    for seat, samples in sorted(motions_by_seat.items()):
        if not samples:
            continue
        runs: list[list[dict[str, Any]]] = []
        run: list[dict[str, Any]] = []
        for s in samples:
            if run and (not s["alive"] or not (0.0 < s["t"] - run[-1]["t"] <= 0.5)):
                runs.append(run)
                run = []
            if s["alive"]:
                run.append(s)
        if run:
            runs.append(run)

        for r in runs:
            spans_drive: list[list[int]] = []
            spans_hover: list[list[int]] = []
            end = 0
            for start, first in enumerate(r):
                while end < len(r) and r[end]["t"] - first["t"] < 4.0 - 0.001:
                    end += 1
                if end == len(r):
                    break
                if _dist3d_m(first["position_cm"], r[end]["position_cm"]) > 4.0:
                    continue
                win = r[start : end + 1]
                radius_m = max(_dist3d_m(first["position_cm"], s["position_cm"]) for s in win)
                if radius_m > 4.0:
                    continue
                active_frac = sum(abs(s["throttle"]) >= 0.35 for s in win) / len(win)
                if active_frac >= 0.8:
                    if spans_drive and start <= spans_drive[-1][1]:
                        spans_drive[-1][1] = end
                    else:
                        spans_drive.append([start, end])
                if radius_m <= 1.0 and all(
                    s.get("supported_substep_seconds") == 0.0 and s.get("powered_substep_seconds") == 0.0
                    for s in win[1:]
                ):
                    if spans_hover and start <= spans_hover[-1][1]:
                        spans_hover[-1][1] = end
                    else:
                        spans_hover.append([start, end])

            for start, stop in spans_drive:
                win = r[start : stop + 1]
                t0, t1 = win[0]["t"], win[-1]["t"]
                radius_m = max(_dist3d_m(win[0]["position_cm"], s["position_cm"]) for s in win)
                det = sum(1 for e in events_by_seat[seat] if e["type"] == "detour" and t0 - 0.5 <= e["t"] <= t1 + 0.5)
                swp = sum(1 for e in events_by_seat[seat] if e["type"] == "blocked_sweep" and t0 - 0.5 <= e["t"] <= t1 + 0.5)
                stretches.append(
                    {
                        "kind": "command_vs_movement_mismatch",
                        "seat": seat,
                        "t_start": t0,
                        "t_end": t1,
                        "line_start": win[0]["line"],
                        "line_end": win[-1]["line"],
                        "summary": (
                            f"sustained throttle (mean |throttle| {sum(abs(s['throttle']) for s in win)/len(win):.2f}) "
                            f"over {t1 - t0:.2f} s stayed within {radius_m:.2f} m of start"
                            + (f" ({det} detour(s))" if det else "")
                            + (f" ({swp} blocked sweep(s))" if swp else "")
                        ),
                    }
                )
            for start, stop in spans_hover:
                win = r[start : stop + 1]
                t0, t1 = win[0]["t"], win[-1]["t"]
                stretches.append(
                    {
                        "kind": "unsupported_hover",
                        "seat": seat,
                        "t_start": t0,
                        "t_end": t1,
                        "line_start": win[0]["line"],
                        "line_end": win[-1]["line"],
                        "summary": f"stayed within 1.0 m for {t1 - t0:.2f} s with zero foot support and zero jet thrust substeps",
                    }
                )

    # 2. Looping/pacing without net progress during a non-sight episode.
    for seat, feps in sorted(formatted_eps_by_seat.items()):
        for ep in feps:
            mov = ep["actual_movement"]
            ctx = ep["known_context"]
            sees_max = ctx["sees_range"][1] if "sees_range" in ctx else 0
            if (
                mov.get("recorded")
                and ep["duration_s"] >= 6.0
                and sees_max == 0
                and mov["path_m"] >= 60.0
                and mov["net_2d_m"] < 15.0
                and mov["net_2d_m"] < 0.15 * mov["path_m"]
            ):
                stretches.append(
                    {
                        "kind": "looping_or_pacing",
                        "seat": seat,
                        "t_start": ep["t_start"],
                        "t_end": ep["t_end"],
                        "line_start": ep["line_start"],
                        "line_end": ep["line_end"],
                        "summary": (
                            f"travelled {mov['path_m']:.1f} m path with only {mov['net_2d_m']:.1f} m net horizontal "
                            f"displacement over {ep['duration_s']:.1f} s during `{ep['intent']}` with no direct sight"
                        ),
                    }
                )

    # 3. Wingmate maneuver aborts, yield overrides, tick-level goal stalls, and churn.
    for seat, raw_eps in sorted(episodes_by_seat.items()):
        wm_man = [ep for ep in raw_eps if ep["source"] == "wingmate_maneuver"]
        for ep in wm_man:
            dur = ep["t_end"] - ep["t_start"]
            if ep.get("end_result") == "abort":
                mo = ep.get("maneuver_out") or {}
                details = []
                if ep.get("goal_start_m") is not None and _known_num(mo.get("goal_m1")) is not None:
                    details.append(f"goal {ep['goal_start_m']:.1f}→{_known_num(mo.get('goal_m1')):.1f} m")
                if _finite(mo.get("hp_lost")) is not None and mo["hp_lost"] > 0:
                    details.append(f"hp_lost {mo['hp_lost']:.1f}")
                if _finite(mo.get("ally_hp_lost")) is not None and mo["ally_hp_lost"] > 0:
                    details.append(f"ally_hp_lost {mo['ally_hp_lost']:.1f}")
                if ep.get("end_reason") == "support_lost" and _nonempty_str(mo.get("support")):
                    details.append(f"support {mo['support']}")
                if ep.get("end_reason") == "no_shot" and _known_num(mo.get("window")) is not None:
                    details.append(f"window {_known_num(mo.get('window')):.2f}s")
                if ep.get("end_reason") == "cover_open" and (_opt_int(mo.get("replans")) or 0) > 0:
                    details.append(f"replans {int(mo['replans'])}")
                suffix = f" ({', '.join(details)})" if details else ""
                stretches.append(
                    {
                        "kind": "maneuver_abort",
                        "seat": seat,
                        "t_start": ep["t_start"],
                        "t_end": ep["t_end"],
                        "line_start": ep["line_start"],
                        "line_end": ep["line_end"],
                        "summary": (
                            f"maneuver `{ep['intent']}` (ep {ep['ep_id']}) aborted after {dur:.2f} s "
                            f"for `{ep.get('end_reason') or 'unspecified'}`{suffix}"
                        ),
                    }
                )
            yield_ticks = [tk for tk in ep.get("wm_ticks", []) if tk.get("motor") == "yield"]
            if yield_ticks:
                stretches.append(
                    {
                        "kind": "yield_override",
                        "seat": seat,
                        "t_start": yield_ticks[0]["t"],
                        "t_end": yield_ticks[-1]["t"],
                        "line_start": yield_ticks[0]["line"],
                        "line_end": yield_ticks[-1]["line"],
                        "summary": (
                            f"motor switched to `yield` on {len(yield_ticks)} tick(s) during "
                            f"`{ep['intent']}` (ep {ep['ep_id']})"
                        ),
                    }
                )
            other_overrides = [tk for tk in ep.get("wm_ticks", []) if tk.get("motor") in {"recovery", "assist"}]
            if other_overrides:
                modes = sorted({str(tk["motor"]) for tk in other_overrides})
                stretches.append(
                    {
                        "kind": "motor_override",
                        "seat": seat,
                        "t_start": other_overrides[0]["t"],
                        "t_end": other_overrides[-1]["t"],
                        "line_start": other_overrides[0]["line"],
                        "line_end": other_overrides[-1]["line"],
                        "summary": (
                            f"motor override ({', '.join(modes)}) on {len(other_overrides)} tick(s) during "
                            f"`{ep['intent']}` (ep {ep['ep_id']})"
                        ),
                    }
                )
            # Tick-level command vs goal progress check when CanyonMovement is absent.
            if not motions_by_seat.get(seat) and len(ep.get("wm_ticks", [])) >= 3:
                tks = ep["wm_ticks"]
                drives = [_finite((tk.get("cmd") or {}).get("drive")) for tk in tks]
                g0, g1 = _known_num(tks[0].get("goal_m")), _known_num(tks[-1].get("goal_m"))
                valid_d = [abs(d) for d in drives if d is not None]
                if valid_d and g0 is not None and g1 is not None and (tks[-1]["t"] - tks[0]["t"] >= 2.0):
                    mean_d = sum(valid_d) / len(valid_d)
                    if mean_d >= 0.35 and (g0 - g1) < 2.0:
                        stretches.append(
                            {
                                "kind": "command_vs_movement_mismatch",
                                "seat": seat,
                                "t_start": tks[0]["t"],
                                "t_end": tks[-1]["t"],
                                "line_start": tks[0]["line"],
                                "line_end": tks[-1]["line"],
                                "summary": (
                                    f"commanded mean |drive| {mean_d:.2f} across {len(tks)} ticks during "
                                    f"`{ep['intent']}` (ep {ep['ep_id']}) with goal distance {g0:.1f}→{g1:.1f} m "
                                    "(CanyonMovement absent)"
                                ),
                            }
                        )

        # Walker rejections (stalled / shutdown) reported on any 1 Hz tick.
        for tk in wm_ticks_by_seat.get(seat, []):
            rej = tk.get("rej")
            if isinstance(rej, str) and rej in {"stalled", "shutdown"}:
                stretches.append(
                    {
                        "kind": "walker_rejection",
                        "seat": seat,
                        "t_start": tk["t"],
                        "t_end": tk["t"],
                        "line_start": tk["line"],
                        "line_end": tk["line"],
                        "summary": f"walker reported `rej={rej}` on motor `{tk.get('motor', 'unknown')}` (name `{tk.get('name', 'none')}`, ep {tk.get('ep', -1)})",
                    }
                )

        # Maneuver churn: >= 4 maneuver starts within 6.0 s.
        i = 0
        while i + 3 < len(wm_man):
            if wm_man[i + 3]["t_start"] - wm_man[i]["t_start"] <= 6.0:
                j = i + 3
                while j + 1 < len(wm_man) and wm_man[j + 1]["t_start"] - wm_man[i]["t_start"] <= 6.0:
                    j += 1
                names = " -> ".join(e["intent"] for e in wm_man[i : j + 1])
                stretches.append(
                    {
                        "kind": "maneuver_churn",
                        "seat": seat,
                        "t_start": wm_man[i]["t_start"],
                        "t_end": wm_man[j]["t_end"],
                        "line_start": wm_man[i]["line_start"],
                        "line_end": wm_man[j]["line_end"],
                        "summary": f"{j - i + 1} maneuver starts in {wm_man[j]['t_start'] - wm_man[i]['t_start']:.2f} s ({names})",
                    }
                )
                i = j + 1
            else:
                i += 1

    # 4. Friendly fire (requires continuous combat event log; coalesce same-weapon beam ticks within 1.0 s).
    if has_events:
        ff_hits = sorted(
            (h for h in hits if h["friendly"] and h["damage"] > 0),
            key=lambda h: (h["seat"], h["victim"], h["weapon"], h["t"], h["line"]),
        )
        bursts: list[dict[str, Any]] = []
        for h in ff_hits:
            if (
                bursts
                and bursts[-1]["seat"] == h["seat"]
                and bursts[-1]["victim"] == h["victim"]
                and bursts[-1]["weapon"] == h["weapon"]
                and h["t"] - bursts[-1]["t_end"] <= 1.0
            ):
                b = bursts[-1]
                b["t_end"] = h["t"]
                b["line_end"] = max(b["line_end"], h["line"])
                b["damage"] += h["damage"]
                b["ticks"] += 1
                b["regions"].add(h["region"])
                b["killed"] = b["killed"] or h["killed"]
            else:
                bursts.append(
                    {
                        "seat": h["seat"],
                        "victim": h["victim"],
                        "weapon": h["weapon"],
                        "t_start": h["t"],
                        "t_end": h["t"],
                        "line_start": h["line"],
                        "line_end": h["line"],
                        "damage": h["damage"],
                        "ticks": 1,
                        "regions": {h["region"]},
                        "killed": bool(h["killed"]),
                    }
                )
        for b in bursts:
            reg_txt = ", ".join(sorted(b["regions"]))
            tick_txt = f" across {b['ticks']} hit ticks" if b["ticks"] > 1 else ""
            stretches.append(
                {
                    "kind": "friendly_fire",
                    "seat": b["seat"],
                    "t_start": b["t_start"],
                    "t_end": b["t_end"],
                    "line_start": b["line_start"],
                    "line_end": b["line_end"],
                    "summary": (
                        f"hit teammate seat {b['victim']} ({reg_txt}) with {b['weapon']} "
                        f"for {b['damage']:.2f} damage{tick_txt}" + (" (lethal)" if b["killed"] else "")
                    ),
                }
            )

    # 5. Direct sight with cool heat and zero weapon releases (>= 4 s, requires combat events).
    if has_events:
        for seat in sorted(set(decisions_by_seat) | set(wm_decs_by_seat)):
            # Prefer CanyonWingmate decisions when present (they include lane & ready), else CanyonPilot.
            if wm_decs_by_seat.get(seat):
                stream = []
                for r in wm_decs_by_seat[seat]:
                    c = r.get("ctx") if isinstance(r.get("ctx"), dict) else {}
                    act = r.get("act") if isinstance(r.get("act"), dict) else {}
                    holding_cool = r.get("active") == "cool_cover" or _opt_int(act.get("fire")) == 0
                    sees = _opt_int(c.get("sees")) or 0
                    heat_pct = _as_pct(_known_num(c.get("heat")))
                    lane = _known_num(c.get("lane"))
                    ready = _known_num(c.get("ready"))
                    stream.append(
                        {
                            "t": r["t"],
                            "line": r["line"],
                            "sees": 0 if holding_cool else sees,
                            "heat": heat_pct,
                            "lane": lane,
                            "ready": ready,
                        }
                    )
            else:
                stream = [
                    {
                        "t": d["t"],
                        "line": d["line"],
                        "sees": 0 if d.get("fire") == 0 else d.get("sees", 0),
                        "heat": float(d.get("heat", 0)),
                        "lane": None,
                        "ready": None,
                    }
                    for d in decisions_by_seat.get(seat, [])
                ]

            def _emit_dry(run_items: list[dict[str, Any]]):
                if len(run_items) < 2 or run_items[-1]["t"] - run_items[0]["t"] < 4.0:
                    return
                t0, t1 = run_items[0]["t"], run_items[-1]["t"]
                # If 1 Hz ticks exist inside [t0, t1], verify target sight was actually held rather than broken behind cover.
                win_ticks = [tk for tk in wm_ticks_by_seat.get(seat, []) if t0 < tk["t"] < t1]
                if win_ticks and sum(1 for tk in win_ticks if _opt_bool(tk.get("tgt_seen"))) < 0.5 * len(win_ticks):
                    return
                rel = sum(f["count"] for f in fires if f["seat"] == seat and t0 - 0.5 <= f["t"] <= t1 + 0.5)
                if rel > 0:
                    return
                lanes = [x["lane"] for x in run_items if x["lane"] is not None]
                readies = [x["ready"] for x in run_items if x["ready"] is not None]
                if lanes:
                    lane_note = (
                        "all sampled muzzle lanes blocked (lane=0)"
                        if max(lanes) <= 0.0
                        else f"muzzle lane clear up to {max(lanes):.2f}"
                    )
                    if readies:
                        lane_note += f", ready {min(readies):.2f}–{max(readies):.2f}"
                else:
                    lane_note = "muzzle clearance unrecorded in baseline CanyonPilot log"
                heats = [x["heat"] for x in run_items if x["heat"] is not None]
                heat_txt = f"{min(heats):.0f}–{max(heats):.0f}%" if heats else "unknown"
                stretches.append(
                    {
                        "kind": "direct_sight_no_fire",
                        "seat": seat,
                        "t_start": t0,
                        "t_end": t1,
                        "line_start": run_items[0]["line"],
                        "line_end": run_items[-1]["line"],
                        "summary": f"direct sight for {t1 - t0:.1f} s with heat {heat_txt} and 0 logged releases ({lane_note})",
                    }
                )

            run_dry: list[dict[str, Any]] = []
            for item in stream:
                qualifies = item["sees"] > 0 and (item["heat"] is None or item["heat"] < 75.0)
                if qualifies and (not run_dry or item["t"] - run_dry[-1]["t"] <= 2.5):
                    run_dry.append(item)
                else:
                    _emit_dry(run_dry)
                    run_dry = [item] if qualifies else []
            _emit_dry(run_dry)

    # 6. Prolonged no-contact drought after match first contact (>= 15 s).
    if first_contact_t is not None:
        for seat in sorted(set(decisions_by_seat) | set(wm_decs_by_seat)):
            if wm_decs_by_seat.get(seat):
                stream = [
                    {
                        "t": r["t"],
                        "line": r["line"],
                        "sees": _opt_int((r.get("ctx") or {}).get("sees")) or 0,
                        "spots": _opt_int((r.get("ctx") or {}).get("spots")) or 0,
                    }
                    for r in wm_decs_by_seat[seat]
                ]
                max_step = 2.5
            else:
                stream = decisions_by_seat.get(seat, [])
                max_step = 1.5
            run_blind: list[dict[str, Any]] = []
            for d in stream:
                blind = d["t"] >= first_contact_t and d.get("sees", 0) == 0 and d.get("spots", 0) == 0
                if blind and (not run_blind or d["t"] - run_blind[-1]["t"] <= max_step):
                    run_blind.append(d)
                else:
                    if run_blind and run_blind[-1]["t"] - run_blind[0]["t"] >= 15.0:
                        t0, t1 = run_blind[0]["t"], run_blind[-1]["t"]
                        stretches.append(
                            {
                                "kind": "prolonged_no_contact",
                                "seat": seat,
                                "t_start": t0,
                                "t_end": t1,
                                "line_start": run_blind[0]["line"],
                                "line_end": run_blind[-1]["line"],
                                "summary": f"no direct sight or allied spot for {t1 - t0:.1f} s after match first contact ({first_contact_t:.2f} s)",
                            }
                        )
                    run_blind = [d] if blind else []
            if run_blind and run_blind[-1]["t"] - run_blind[0]["t"] >= 15.0:
                t0, t1 = run_blind[0]["t"], run_blind[-1]["t"]
                stretches.append(
                    {
                        "kind": "prolonged_no_contact",
                        "seat": seat,
                        "t_start": t0,
                        "t_end": t1,
                        "line_start": run_blind[0]["line"],
                        "line_end": run_blind[-1]["line"],
                        "summary": f"no direct sight or allied spot for {t1 - t0:.1f} s after match first contact ({first_contact_t:.2f} s)",
                    }
                )

    # 7. 2v2 teammate separation > 250 m for >= 8 s while both alive.
    teams: dict[int, list[int]] = collections.defaultdict(list)
    for seat, meta in seats_meta.items():
        if meta.get("team") is not None:
            teams[meta["team"]].append(seat)
    for _, members in sorted(teams.items()):
        if len(members) != 2:
            continue
        s0, s1 = sorted(members)
        m0, m1 = motions_by_seat.get(s0, []), motions_by_seat.get(s1, [])
        if m0 and m1:
            far_run: list[tuple[dict[str, Any], float]] = []

            def _flush_far():
                nonlocal far_run
                if far_run and far_run[-1][0]["t"] - far_run[0][0]["t"] >= 8.0:
                    t0, t1 = far_run[0][0]["t"], far_run[-1][0]["t"]
                    peak = max(d for _, d in far_run)
                    for target_seat in (s0, s1):
                        stretches.append(
                            {
                                "kind": "teammate_separation",
                                "seat": target_seat,
                                "t_start": t0,
                                "t_end": t1,
                                "line_start": far_run[0][0]["line"],
                                "line_end": far_run[-1][0]["line"],
                                "summary": f"2v2 teammates (seats {s0} and {s1}) remained >250 m apart for {t1 - t0:.2f} s (peak {peak:.1f} m)",
                            }
                        )
                far_run = []

            for sample in m0:
                if not sample["alive"]:
                    _flush_far()
                    continue
                peer = _nearest_motion(m1, sample["t"], max_gap_s=0.3)
                if peer is None or not peer["alive"]:
                    _flush_far()
                    continue
                d_m = _dist2d_m(sample["position_cm"], peer["position_cm"])
                if d_m > 250.0 and (not far_run or sample["t"] - far_run[-1][0]["t"] <= 0.5):
                    far_run.append((sample, d_m))
                else:
                    _flush_far()
                    if d_m > 250.0:
                        far_run = [(sample, d_m)]
            _flush_far()

    stretches.sort(key=lambda x: (x["seat"], x["t_start"], x["line_start"], x["kind"]))
    return stretches


def build_account(path: Path, records: list[dict[str, Any]], seat_filter: int | None = None) -> dict[str, Any]:
    if not records:
        raise ValueError(f"{path}: no recognizable Canyon native log records found")

    starts = [r for r in records if r["type"] == "start"]
    ends = [r for r in records if r["type"] == "result"]
    enemy_dmg = next((r for r in records if r["type"] == "enemy_damage"), None)
    event_markers = [r for r in records if r["type"] == "event_recording"]
    has_events = bool(event_markers) and all(m["enabled"] for m in event_markers)
    sweep_marker = next((r for r in records if r["type"] == "sweep_recording"), None)
    control_rec = next((r for r in records if r["type"] == "pilot_control"), None)
    team_sources = {r["team"]: r["source"] for r in records if r["type"] == "decision_source"}

    wm_headers = [r for r in records if r["type"] == "wingmate" and r["wm_kind"] == "header"]
    wm_ends = [r for r in records if r["type"] == "wingmate" and r["wm_kind"] == "end"]
    wm_decisions_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    wm_lanes_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    wm_maneuvers_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    wm_ticks_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    wm_outcomes_by_seat: dict[int, dict[int, dict[str, Any]]] = collections.defaultdict(dict)

    seats_meta: dict[int, dict[str, Any]] = {}
    for wh in wm_headers:
        for s_entry in wh.get("seats") or []:
            if not isinstance(s_entry, dict) or _opt_int(s_entry.get("seat")) is None:
                continue
            sid = int(s_entry["seat"])
            ctl = str(s_entry.get("ctl", "unknown"))
            seats_meta.setdefault(sid, {"seat": sid}).update(
                {
                    "team": _opt_int(s_entry.get("team")),
                    "fit": str(s_entry.get("fit") or "unknown"),
                    "tons": _opt_int(s_entry.get("tons")),
                    "jets_capable": _opt_bool(s_entry.get("jets")),
                    "wm_ctl": ctl,
                    "is_human": ctl == "human",
                    "wm_ally": _known_seat(s_entry.get("ally")),
                }
            )

    for r in records:
        if r["type"] == "spawn":
            seats_meta.setdefault(r["seat"], {"seat": r["seat"]}).update(
                {
                    "team": r["team"],
                    "weight_class": WEIGHT_CLASS_LABELS.get(r["weight_class"], str(r["weight_class"])),
                    "fit": r["fit"],
                    "spawn_line": r["line"],
                }
            )
            if "spawn_pos_cm" in r:
                seats_meta[r["seat"]]["spawn_pos_cm"] = r["spawn_pos_cm"]
        elif r["type"] == "pilot_seat":
            seats_meta.setdefault(r["seat"], {"seat": r["seat"]}).update(
                {
                    "team": r["team"],
                    "fit": r["fit"],
                    "is_human": r["is_human"],
                    "seat_role": r["seat_role"],
                    "jets_capable": r.get("jets_capable"),
                    "poptart_capable": r.get("poptart_capable"),
                    "map_floor_delta_cm": r.get("map_floor_delta_cm"),
                }
            )
        elif "seat" in r and isinstance(r["seat"], int):
            seats_meta.setdefault(r["seat"], {"seat": r["seat"]})

    motions_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    decisions_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    events_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    airborne_by_seat: dict[int, list[dict[str, Any]]] = collections.defaultdict(list)
    fires: list[dict[str, Any]] = []
    hits: list[dict[str, Any]] = []

    for r in records:
        rtype = r["type"]
        if rtype == "motion":
            motions_by_seat[r["seat"]].append(r)
        elif rtype == "decision":
            decisions_by_seat[r["seat"]].append(r)
        elif rtype == "wingmate":
            wk = r["wm_kind"]
            if wk == "decision" and "seat" in r:
                wm_decisions_by_seat[r["seat"]].append(r)
            elif wk == "lane" and "seat" in r:
                wm_lanes_by_seat[r["seat"]].append(r)
            elif wk == "maneuver" and "seat" in r:
                wm_maneuvers_by_seat[r["seat"]].append(r)
            elif wk == "tick" and "seat" in r:
                wm_ticks_by_seat[r["seat"]].append(r)
            elif wk == "outcome" and "seat" in r and _opt_int(r.get("dec")) is not None:
                wm_outcomes_by_seat[r["seat"]][int(r["dec"])] = r
        elif rtype == "fire":
            fires.append(r)
        elif rtype == "hit":
            hits.append(r)
        elif rtype == "airborne_release":
            airborne_by_seat[r["seat"]].append(r)
        elif rtype in {"detour", "peek", "jets", "takeoff", "landing", "mutual_yield", "mutual_yield_end", "blocked_sweep"}:
            if "seat" in r:
                events_by_seat[r["seat"]].append(r)
            if rtype in {"mutual_yield", "mutual_yield_end"} and "peer" in r:
                events_by_seat[r["peer"]].append(r)
        elif rtype == "mutual_yield_no_exit":
            for s in r.get("seats", []):
                events_by_seat[s].append(r)

    for by_seat in (motions_by_seat, decisions_by_seat, wm_decisions_by_seat, wm_maneuvers_by_seat, wm_ticks_by_seat):
        for lst in by_seat.values():
            lst.sort(key=lambda r: (r["t"], r["line"]))

    all_times = [r["t"] for r in records if isinstance(r.get("t"), (int, float))]
    match_end_t = ends[0]["t"] if ends else (max(all_times) if all_times else 0.0)

    fc_candidates = [r["t"] for r in records if r["type"] == "first_contact" and "t" in r]
    if not fc_candidates:
        fc_candidates = [
            r["t"]
            for s_decs in wm_decisions_by_seat.values()
            for r in s_decs
            if (_opt_int((r.get("ctx") or {}).get("sees")) or 0) > 0
        ]
    if not fc_candidates:
        fc_candidates = [r["t"] for r in records if r["type"] == "decision" and r.get("sees", 0) > 0]
    if not fc_candidates and hits:
        fc_candidates = [h["t"] for h in hits]
    first_contact_t = min(fc_candidates) if fc_candidates else None

    death_by_seat: dict[int, dict[str, Any]] = {}
    if has_events:
        for h in sorted(hits, key=lambda x: (x["t"], x["line"])):
            if h["killed"] and h["victim"] not in death_by_seat:
                death_by_seat[h["victim"]] = {"t": h["t"], "line": h["line"], "source": "lethal_hit", "killer": h["seat"]}
    for seat, ms in motions_by_seat.items():
        if seat not in death_by_seat:
            dead = next((m for m in ms if not m["alive"]), None)
            if dead:
                death_by_seat[seat] = {"t": dead["t"], "line": dead["line"], "source": "motion_alive_false"}
    for seat, ms in wm_maneuvers_by_seat.items():
        if seat not in death_by_seat:
            dead_m = next((m for m in ms if m.get("phase") == "end" and (m.get("reason") == "dead" or (m.get("out") or {}).get("died"))), None)
            if dead_m:
                death_by_seat[seat] = {"t": dead_m["t"], "line": dead_m["line"], "source": "wingmate_maneuver_end"}

    wm_end = wm_ends[-1] if wm_ends else None
    dealt_hook_active: bool | None = None
    if wm_end is not None and "dealt_hook" in wm_end:
        dealt_hook_active = bool(wm_end["dealt_hook"])

    teams: dict[int, list[int]] = collections.defaultdict(list)
    for seat, meta in seats_meta.items():
        if meta.get("team") is not None:
            teams[meta["team"]].append(seat)

    episodes_by_seat: dict[int, list[dict[str, Any]]] = {}
    formatted_eps_by_seat: dict[int, list[dict[str, Any]]] = {}
    seat_accounts: list[dict[str, Any]] = []

    for seat in sorted(seats_meta):
        meta = seats_meta[seat]
        team = meta.get("team")
        is_human = bool(meta.get("is_human", False))
        wm_ctl = meta.get("wm_ctl")
        has_seat_wm = bool(wm_decisions_by_seat[seat] or wm_maneuvers_by_seat[seat] or wm_ticks_by_seat[seat])

        if is_human:
            controller = "human (observed)"
        elif wm_ctl:
            controller = wm_ctl
        elif has_seat_wm:
            controller = str(wm_decisions_by_seat[seat][0].get("ctl", "wingmate")) if wm_decisions_by_seat[seat] else "wingmate"
        else:
            controller = team_sources.get(team, control_rec["pilot"] if control_rec and "pilot" in control_rec else "unrecorded")
        meta["controller"] = controller

        ally_seat = meta.get("wm_ally")
        if ally_seat is None and team is not None and len(teams[team]) == 2:
            ally_seat = next(s for s in teams[team] if s != seat)
        ally_is_human = bool(seats_meta[ally_seat].get("is_human", False)) if ally_seat in seats_meta else None

        death_info = death_by_seat.get(seat)
        death_t = death_info["t"] if death_info else None

        if has_seat_wm:
            raw_eps = _segment_wingmate_schema_episodes(
                seat,
                controller,
                wm_decisions_by_seat[seat],
                wm_maneuvers_by_seat[seat],
                wm_ticks_by_seat[seat],
                wm_outcomes_by_seat[seat],
                match_end_t,
                death_t,
            )
        else:
            raw_eps = _segment_baseline_episodes(
                seat,
                controller,
                is_human,
                decisions_by_seat[seat],
                motions_by_seat[seat],
                events_by_seat[seat],
                match_end_t,
                death_t,
            )

        episodes_by_seat[seat] = raw_eps
        ally_motions = motions_by_seat.get(ally_seat) if ally_seat is not None else None

        formatted_eps = []
        for idx, ep in enumerate(raw_eps, 1):
            t0, t1 = ep["t_start"], ep["t_end"]
            inclusive_end = idx == len(raw_eps)
            decs_in_win = [d for d in decisions_by_seat[seat] if _in_ep_window(d["t"], t0, t1, inclusive_end)]
            motion_summary = _summarize_motion_window(motions_by_seat[seat], t0, t1, ally_motions)
            if not motion_summary["recorded"] and ep.get("wm_ticks"):
                acts = [tk["act"] for tk in ep["wm_ticks"] if isinstance(tk.get("act"), dict)]
                if acts:
                    moved = sum(_finite(a.get("moved_m")) or 0.0 for a in acts)
                    spds = [abs(_finite(a.get("spd")) or 0.0) for a in acts]
                    thrs = [abs(_finite(a.get("thr")) or 0.0) for a in acts]
                    gnds = [_opt_bool(a.get("grounded")) for a in acts]
                    gnds_valid = [g for g in gnds if g is not None]
                    motion_summary = {
                        "recorded": True,
                        "source": "wingmate_tick_act",
                        "sample_count": len(acts),
                        "path_m": round(moved, 2),
                        "net_displacement_m": round(moved, 2),
                        "net_2d_m": round(moved, 2),
                        "elevation_delta_m": 0.0,
                        "mean_speed_mps": round(sum(spds) / len(spds), 2),
                        "max_speed_mps": round(max(spds), 2),
                        "mean_abs_throttle": round(sum(thrs) / len(thrs), 3),
                        "grounded_frac": round(sum(gnds_valid) / len(gnds_valid), 3) if gnds_valid else 0.0,
                    }
            cmd_summary = _summarize_command_block(ep)
            ctx_summary = _summarize_context_block(ep, decs_in_win, motion_summary, ally_seat, ally_is_human)
            outcome_summary = _summarize_outcome_block(
                seat, t0, t1, inclusive_end, has_events, dealt_hook_active, fires, hits, airborne_by_seat[seat], events_by_seat[seat], ep
            )
            formatted_eps.append(
                {
                    "index": idx,
                    "ep_id": ep.get("ep_id"),
                    "source": ep["source"],
                    "controller": ep["controller"],
                    "owner": ep.get("owner", ep["controller"]),
                    "intent": ep["intent"],
                    "base_intent": ep.get("base_intent"),
                    "start_reason": ep.get("start_reason"),
                    "end_result": ep.get("end_result"),
                    "end_reason": ep.get("end_reason"),
                    "preempts": ep.get("preempts"),
                    "t_start": round(t0, 3),
                    "t_end": round(t1, 3),
                    "duration_s": round(max(0.0, t1 - t0), 3),
                    "line_start": ep["line_start"],
                    "line_end": ep["line_end"],
                    "command": cmd_summary,
                    "actual_movement": motion_summary,
                    "known_context": ctx_summary,
                    "outcome": outcome_summary,
                }
            )
        formatted_eps_by_seat[seat] = formatted_eps

        wm_rec_count = (
            len(wm_decisions_by_seat[seat])
            + len(wm_lanes_by_seat[seat])
            + len(wm_maneuvers_by_seat[seat])
            + len(wm_ticks_by_seat[seat])
            + len(wm_outcomes_by_seat[seat])
        )
        maneuver_ends = [m for m in wm_maneuvers_by_seat[seat] if m.get("phase") == "end"]
        totals: dict[str, Any] = {
            "motion_samples": len(motions_by_seat[seat]),
            "decision_samples": len(decisions_by_seat[seat]),
            "wingmate_records": wm_rec_count,
            "wingmate_decisions": len(wm_decisions_by_seat[seat]),
            "wingmate_maneuvers_completed": sum(1 for m in maneuver_ends if m.get("result") == "complete"),
            "wingmate_maneuvers_aborted": sum(1 for m in maneuver_ends if m.get("result") == "abort"),
            "detours": sum(1 for e in events_by_seat[seat] if e["type"] == "detour"),
            "takeoffs": sum(1 for e in events_by_seat[seat] if e["type"] == "takeoff"),
            "airborne_releases": sum(e["count"] for e in airborne_by_seat[seat]),
            "outcome": (
                f"destroyed at {death_info['t']:.2f} s (L{death_info['line']}, {death_info['source']})"
                if death_info
                else (
                    f"alive at {motions_by_seat[seat][-1]['t']:.2f} s (L{motions_by_seat[seat][-1]['line']})"
                    if motions_by_seat[seat]
                    else "no individual survival sample"
                )
            ),
        }
        if has_events:
            s_fires = [f for f in fires if f["seat"] == seat]
            s_dealt = [h for h in hits if h["seat"] == seat and not h["friendly"]]
            s_ff = [h for h in hits if h["seat"] == seat and h["friendly"]]
            s_recv = [h for h in hits if h["victim"] == seat]
            totals.update(
                {
                    "weapon_releases": sum(f["count"] for f in s_fires),
                    "enemy_damage_dealt": round(sum(h["damage"] for h in s_dealt), 2),
                    "friendly_damage_dealt": round(sum(h["damage"] for h in s_ff), 2),
                    "damage_received": round(sum(h["damage"] for h in s_recv), 2),
                    "kills": sum(1 for h in s_dealt if h["killed"]),
                }
            )

        seat_accounts.append(
            {
                "seat": seat,
                "team": team,
                "fit": meta.get("fit", "unknown"),
                "weight_class": meta.get("weight_class", "unknown"),
                "is_human": is_human,
                "controller": controller,
                "ally_seat": ally_seat,
                "ally_is_human": ally_is_human,
                "totals": totals,
                "episodes": formatted_eps,
            }
        )

    stretches = _detect_surprising_stretches(
        seats_meta,
        motions_by_seat,
        decisions_by_seat,
        wm_decisions_by_seat,
        wm_ticks_by_seat,
        events_by_seat,
        episodes_by_seat,
        formatted_eps_by_seat,
        fires,
        hits,
        has_events,
        first_contact_t,
    )

    if seat_filter is not None:
        seat_accounts = [s for s in seat_accounts if s["seat"] == seat_filter]
        stretches = [s for s in stretches if s["seat"] == seat_filter]

    has_motion = any(motions_by_seat.values())
    complete_substeps = has_motion and all(
        "supported_substep_seconds" in s and "powered_substep_seconds" in s
        for samples in motions_by_seat.values()
        for s in samples
    )
    has_pilot_log = any(decisions_by_seat.values())
    wm_seats = sorted(
        s
        for s in (set(wm_decisions_by_seat) | set(wm_maneuvers_by_seat) | set(wm_ticks_by_seat))
        if wm_decisions_by_seat.get(s) or wm_maneuvers_by_seat.get(s) or wm_ticks_by_seat.get(s)
    )
    has_wingmate = bool(wm_headers or wm_ends or wm_seats)
    has_wm_ticks = any(wm_ticks_by_seat.values())
    has_fire_gate = any(
        isinstance(tk.get("fire"), dict) for tks in wm_ticks_by_seat.values() for tk in tks
    )

    missing_data: list[str] = []
    if not has_wingmate:
        missing_data.append(
            "No `CanyonWingmate` trace records present: sustained maneuvers, explicit intent reasons, post-motor commands, muzzle lanes, and h4/h12 outcomes are not recorded."
        )
    else:
        if not wm_headers:
            missing_data.append("`CanyonWingmate` `header` record is missing.")
        if has_wm_ticks and not has_fire_gate:
            missing_data.append(
                "`CanyonWingmate` ticks omit optional `tick.fire` (earlier trace revision): per-tick gunnery gates, aim/ally mount rejections, and pre/post lane/budget group masks are not recorded."
            )
        if wm_end is None:
            missing_data.append("`CanyonWingmate` `end` summary record is missing (trace may be truncated).")
        else:
            if dealt_hook_active is False and not has_events:
                missing_data.append(
                    "`CanyonWingmate` `end.dealt_hook=0` (no `NoteEnemyDamage` calls recorded) and `-CanyonBattleEventLog` absent: trace `dealt` counters stay 0 by construction unless hooked, so per-seat damage dealt cannot be measured."
                )
            if wm_end.get("trunc"):
                missing_data.append(
                    f"`CanyonWingmate` reported {wm_end['trunc']} truncated decision outcome horizon(s) (`h4`/`h12` null near match end)."
                )
            if wm_end.get("reason") == "shutdown" and wm_end.get("winner") == -2:
                missing_data.append(
                    "`CanyonWingmate` closed via destructor (`reason=shutdown`, `winner=-2`); match winner was not passed via FinishWingmateTrace."
                )
            parsed_decs = sum(len(v) for v in wm_decisions_by_seat.values())
            parsed_eps = sum(1 for v in wm_maneuvers_by_seat.values() for m in v if m.get("phase") == "start")
            exp_decs = _opt_int(wm_end.get("decisions"))
            exp_eps = _opt_int(wm_end.get("episodes"))
            if exp_decs is not None and exp_decs != parsed_decs:
                missing_data.append(
                    f"`CanyonWingmate` count mismatch: `end.decisions={exp_decs}` vs {parsed_decs} parsed decision record(s)."
                )
            if exp_eps is not None and exp_eps != parsed_eps:
                missing_data.append(
                    f"`CanyonWingmate` count mismatch: `end.episodes={exp_eps}` vs {parsed_eps} parsed maneuver start record(s)."
                )
    if not has_motion:
        missing_data.append(
            "No `CanyonMovement` samples present (`-CanyonBattleMoveLog` absent): actual movement path, speed, displacement, and 4 Hz teammate distance cannot be verified."
        )
    elif not complete_substeps:
        missing_data.append(
            "Movement samples lack physics substep integrals (`supported_substep_seconds`/`powered_substep_seconds`): unsupported hovering cannot be separated from brief contact."
        )
    if not has_pilot_log and not has_wingmate:
        missing_data.append(
            "No `CanyonPilot` 1 Hz decision samples present (`-CanyonPilotLog` absent): pilot requests, sight counts, and heat/fuel snapshots are missing."
        )
    if not has_events:
        missing_data.append(
            "No continuous `CanyonBattle event recording | enabled 1` stream (`-CanyonBattleEventLog` absent): per-seat weapon releases, applied hits, friendly fire, and direct-sight dry exposures cannot be measured."
        )
    if not sweep_marker:
        missing_data.append(
            "No `CanyonBattle sweep recording` marker (`-CanyonSweepLog` absent): physical collision blockers during stalls cannot be attributed to specific actors or surfaces."
        )
    if len(ends) != 1:
        missing_data.append(
            "Match completion record (`CanyonBattle complete`) is missing or duplicated: native match result is incomplete."
        )

    wm_header = wm_headers[0] if wm_headers else None
    match_info: dict[str, Any] = {
        "source_file": path.name,
        "format": starts[0]["format"] if starts else (f"{wm_header['team_size']}v{wm_header['team_size']}" if wm_header and _opt_int(wm_header.get("team_size")) else "unknown"),
        "seed": ends[0]["seed"] if ends else (starts[0]["seed"] if starts else (wm_header.get("seed") if wm_header else None)),
        "limit_s": starts[0]["limit_s"] if starts else (wm_header.get("match_s") if wm_header else None),
        "complete": len(starts) == 1 and len(ends) == 1 and starts[0]["seed"] == ends[0]["seed"],
        "winner": ends[0]["winner"] if ends else None,
        "duration_s": ends[0]["t"] if ends else round(match_end_t, 2),
        "alive": ends[0]["alive"] if ends else (wm_end.get("alive") if wm_end else None),
        "releases": ends[0]["releases"] if ends else None,
        "airborne_releases": ends[0]["airborne"] if ends else None,
        "result_line": ends[0]["line"] if ends else None,
        "team_enemy_damage": enemy_dmg["damage"] if enemy_dmg else None,
        "team_enemy_damage_line": enemy_dmg["line"] if enemy_dmg else None,
        "first_contact_s": first_contact_t,
    }

    coverage = {
        "wingmate_trace": has_wingmate,
        "wingmate_mode": wm_header.get("mode") if wm_header else None,
        "wingmate_control_teams": wm_header.get("control_teams") if wm_header else None,
        "wingmate_source": wm_header.get("source") if wm_header else None,
        "wingmate_seats": wm_seats,
        "wingmate_header": wm_header,
        "wingmate_end": wm_end,
        "wingmate_dealt_hook": dealt_hook_active,
        "wingmate_fire_gate": (has_fire_gate if has_wm_ticks else None),
        "motion_log": has_motion,
        "complete_substep_telemetry": complete_substeps,
        "pilot_log": has_pilot_log,
        "combat_event_log": has_events,
        "sweep_log": sweep_marker is not None,
        "missing_data": missing_data,
    }

    return {
        "match": match_info,
        "coverage": coverage,
        "seats": seat_accounts,
        "surprising_stretches": stretches,
    }


def render_markdown(data: dict[str, Any]) -> str:
    m = data["match"]
    cov = data["coverage"]
    lines: list[str] = [
        f"# Native Wingmate Match Account · {m['format']} · seed {m['seed']}",
        "",
    ]
    if m["complete"]:
        mode = "time limit" if min(m["alive"]) > 0 else "elimination"
        lines.append(
            f"**Result:** {m['winner']} by {mode} at {m['duration_s']:.2f} s "
            f"(survivors {m['alive'][0]}:{m['alive'][1]}, {m['releases']} releases, "
            f"{m['airborne_releases']} airborne; L{m['result_line']})."
        )
    else:
        lines.append(
            f"**Result:** Incomplete native battle header/result (observed through {m['duration_s']:.2f} s)."
        )
    if m["team_enemy_damage"] is not None:
        lines.append(
            f"**Team enemy damage:** A {m['team_enemy_damage'][0]:.1f} vs B {m['team_enemy_damage'][1]:.1f} "
            f"(L{m['team_enemy_damage_line']})."
        )
    lines.append(f"**Source:** `{m['source_file']}`.")
    lines.append("")

    wm_status = (
        f"present (mode={cov['wingmate_mode'] or 'unknown'}, seats {', '.join(map(str, cov['wingmate_seats']))}"
        + (f", dealt_hook={int(cov['wingmate_dealt_hook'])}" if cov["wingmate_dealt_hook"] is not None else "")
        + (f", fire_gate={'yes' if cov['wingmate_fire_gate'] else 'omitted'}" if cov.get("wingmate_fire_gate") is not None else "")
        + ")"
        if cov["wingmate_trace"]
        else "missing"
    )
    lines += [
        "## Recording coverage & missing data",
        "",
        "| Stream | Status |",
        "|---|---|",
        f"| Wingmate trace (`CanyonWingmate`) | {wm_status} |",
        f"| Movement log (`CanyonMovement`) | {'present' + (' (complete substeps)' if cov['complete_substep_telemetry'] else ' (no substep integrals)') if cov['motion_log'] else 'missing'} |",
        f"| Pilot 1 Hz log (`CanyonPilot`) | {'present' if cov['pilot_log'] else 'missing'} |",
        f"| Combat event log (`CanyonBattle fire/hit`) | {'present (continuous)' if cov['combat_event_log'] else 'missing'} |",
        f"| Blocking sweep log (`CanyonBattle blocked sweep`) | {'present' if cov['sweep_log'] else 'missing'} |",
        "",
    ]
    if cov["missing_data"]:
        for note in cov["missing_data"]:
            lines.append(f"- **Missing data:** {note}")
        lines.append("")

    lines += [
        "## Seats",
        "",
        "| Seat | Team | Controller | Fit | Episodes | Maneuvers (ok/abort) | Detours | Observed outcome |",
        "|---:|:---:|---|---|---:|---:|---:|---|",
    ]
    for s in data["seats"]:
        team_lbl = ["A", "B"][s["team"]] if s["team"] in (0, 1) else "?"
        t = s["totals"]
        man_txt = (
            f"{t['wingmate_maneuvers_completed']}/{t['wingmate_maneuvers_aborted']}"
            if (t["wingmate_maneuvers_completed"] or t["wingmate_maneuvers_aborted"])
            else "0/0"
        )
        lines.append(
            f"| {s['seat']} | {team_lbl} | {s['controller']} | {s['fit']} | "
            f"{len(s['episodes'])} | {man_txt} | {t['detours']} | {t['outcome']} |"
        )
    lines.append("")

    lines += ["## Surprising stretches", ""]
    stretches = data["surprising_stretches"]
    if not stretches:
        lines.append("None flagged within the recorded streams.")
    else:
        for st in stretches:
            lines.append(
                f"- **Seat {st['seat']}** · `{st['kind']}` · {st['t_start']:.2f}–{st['t_end']:.2f} s "
                f"(L{st['line_start']}–L{st['line_end']}): {st['summary']}."
            )
    lines.append("")

    lines += ["## Per-seat chronological episodes", ""]
    for s in data["seats"]:
        team_lbl = ["A", "B"][s["team"]] if s["team"] in (0, 1) else "?"
        ally_note = ""
        if s["ally_seat"] is not None:
            ally_note = f" · ally seat {s['ally_seat']}" + (" (human)" if s["ally_is_human"] else " (bot)")
        lines.append(f"### Seat {s['seat']} (Team {team_lbl} · {s['fit']} · {s['controller']}{ally_note})")
        lines.append("")
        t = s["totals"]
        if cov["combat_event_log"]:
            lines.append(
                f"Totals: {t['weapon_releases']} releases, {t['enemy_damage_dealt']:.1f} enemy dmg, "
                f"{t['friendly_damage_dealt']:.1f} friendly dmg, {t['damage_received']:.1f} dmg received, "
                f"{t['kills']} kill(s), {t['detours']} detour(s). Outcome: {t['outcome']}."
            )
        else:
            lines.append(
                f"Totals: per-seat combat events not recorded; {t['airborne_releases']} logged airborne release(s), "
                f"{t['takeoffs']} takeoff(s), {t['detours']} detour(s). Outcome: {t['outcome']}."
            )
        lines.append("")
        if not s["episodes"]:
            lines.append("- No chronological telemetry recorded for this seat.")
            lines.append("")
            continue
        for ep in s["episodes"]:
            cmd = ep["command"]
            mov = ep["actual_movement"]
            ctx = ep["known_context"]
            out = ep["outcome"]

            if cmd["level"] == "motor_command":
                modes = ", ".join(f"{k}:{v}" for k, v in sorted(cmd.get("motor_modes", {}).items()))
                cmd_txt = (
                    f"motor [{modes or 'n/a'}] drive {_fmt_opt(cmd['mean_drive'], '+.2f')} "
                    f"(|d| {_fmt_opt(cmd['mean_abs_drive'])}), |steer| {_fmt_opt(cmd['mean_abs_steer'])}, "
                    f"jets {_fmt_opt(cmd['jets_active_frac'], '.0%')}, twist {_fmt_opt(cmd['twisting_frac'], '.0%')}"
                )
            elif cmd["level"] in {"tactical_action", "pre_motor_request"}:
                lbl = "tactical act" if cmd["level"] == "tactical_action" else "pre-motor req"
                cmd_txt = (
                    f"{lbl} move {_fmt_opt(cmd['mean_move'], '+.2f')}, "
                    f"|strafe| {_fmt_opt(cmd['mean_abs_strafe'])}, fire [{', '.join(cmd['fire_choices'])}]"
                )
            else:
                cmd_txt = "command not recorded"
            if "goal_start_m" in cmd or "goal_end_m" in cmd:
                cmd_txt += f", goal {_fmt_opt(cmd.get('goal_start_m'), '.1f')}→{_fmt_opt(cmd.get('goal_end_m'), '.1f')} m"
            if isinstance(cmd.get("fire_gate"), dict):
                fg = cmd["fire_gate"]
                fg_bits = []
                if fg.get("gates"):
                    fg_bits.append(",".join(f"{k}:{v}" for k, v in sorted(fg["gates"].items())))
                if fg.get("requested_targets") or fg.get("targets"):
                    req_s = fg.get("requested_targets", [])
                    tgt_s = fg.get("targets", [])
                    fb_s = f" fallback:{fg['fallback_ticks']}t" if fg.get("fallback_ticks") else ""
                    fg_bits.append(f"req {req_s}→tgt {tgt_s}{fb_s}")
                if fg.get("aim_blocked_ticks"):
                    fg_bits.append(f"aim_rej m{fg['aim_blocked_mounts_mask']}({fg['aim_blocked_ticks']}t)")
                if fg.get("ally_blocked_ticks"):
                    fg_bits.append(f"ally_rej m{fg['ally_blocked_mounts_mask']}({fg['ally_blocked_ticks']}t)")
                if fg.get("waiting_for_ppc_ticks"):
                    fg_bits.append(f"ppc_wait({fg['waiting_for_ppc_ticks']}t)")
                if fg.get("release_charged_ticks"):
                    fg_bits.append(f"charged_rel_cmd m{fg['release_charged_mask']}({fg['release_charged_ticks']}t)")
                if fg.get("before_lane_mask") or fg.get("after_lane_mask") or fg.get("after_budget_mask"):
                    fg_bits.append(
                        f"grp {fg['before_lane_mask']}/{fg['after_lane_mask']}/{fg['after_budget_mask']}"
                    )
                if fg_bits:
                    cmd_txt += f"; fire_gate[{'; '.join(fg_bits)}]"

            if mov["recorded"]:
                mov_txt = (
                    f"moved {mov['path_m']:.1f} m path ({mov['net_displacement_m']:.1f} m net, "
                    f"dZ {mov['elevation_delta_m']:+.1f} m), mean speed {mov['mean_speed_mps']:.1f} m/s, "
                    f"mean |thr| {mov['mean_abs_throttle']:.2f}, grounded {mov['grounded_frac']:.0%}"
                )
            else:
                mov_txt = "actual movement not recorded"

            ctx_bits = []
            if "hull_range" in ctx:
                ctx_bits.append(f"hull {ctx['hull_range'][0]:.0%}–{ctx['hull_range'][1]:.0%}")
            if "sees_range" in ctx:
                ctx_bits.append(f"sees {ctx['sees_range'][0]}–{ctx['sees_range'][1]}")
            if "spots_range" in ctx:
                ctx_bits.append(f"spots {ctx['spots_range'][0]}–{ctx['spots_range'][1]}")
            if ctx.get("targets"):
                ctx_bits.append(f"target {ctx['targets']}")
            if "target_range_m" in ctx:
                ctx_bits.append(f"range {ctx['target_range_m'][0]}–{ctx['target_range_m'][1]} m")
            if "heat_pct_range" in ctx:
                ctx_bits.append(f"heat {ctx['heat_pct_range'][0]}–{ctx['heat_pct_range'][1]}%")
            if "muzzle_lane_range" in ctx:
                ctx_bits.append(f"lane {ctx['muzzle_lane_range'][0]}–{ctx['muzzle_lane_range'][1]}")
            if "cover_m_range" in ctx:
                ctx_bits.append(f"cover {ctx['cover_m_range'][0]}–{ctx['cover_m_range'][1]} m")
            if "ally_dist_m" in ctx:
                ad = ctx["ally_dist_m"]
                ctx_bits.append(f"ally dist {ad['start']}→{ad['end']} m (min {ad['min']}, max {ad['max']})")
            if ctx.get("ally_targets"):
                ctx_bits.append(f"ally tgt {ctx['ally_targets']}")
            if "ally_lane_range" in ctx:
                ctx_bits.append(f"ally_lane {ctx['ally_lane_range'][0]}–{ctx['ally_lane_range'][1]}")
            elif ctx.get("ally_lane_status"):
                ctx_bits.append(f"ally_lane {ctx['ally_lane_status']}")
            if ctx.get("support"):
                sup_s = f"support {ctx['support']}"
                if ctx.get("exposers"):
                    sup_s += f" (exposers {ctx['exposers']})"
                ctx_bits.append(sup_s)
            if ctx.get("role") or ctx.get("anchor_seat") is not None:
                role_s = f"role {ctx['role']}" if ctx.get("role") else "late_hold"
                if ctx.get("anchor_seat") is not None:
                    role_s += f" (anchor seat {ctx['anchor_seat']})"
                if ctx.get("quiet_s") is not None:
                    role_s += f" quiet {ctx['quiet_s']} s"
                ctx_bits.append(role_s)
            if "clock_left_s" in ctx:
                cl = ctx["clock_left_s"]
                st_s = f" ({'/'.join(ctx['stances'])})" if ctx.get("stances") else ""
                ctx_bits.append(f"clock {cl['start']:.0f}→{cl['end']:.0f} s{st_s}")
            if ep["source"] == "wingmate_decision_span" and ctx.get("last_eligibility"):
                elig_s = ", ".join(f"{k}={v}" for k, v in ctx["last_eligibility"].items())
                ctx_bits.append(f"elig[{elig_s}]")
            ctx_txt = "; ".join(ctx_bits) if ctx_bits else "context not recorded"

            out_bits = []
            if out.get("end_result"):
                out_bits.append(f"{out['end_result']} ({out.get('end_reason') or 'unspecified'})")
            elif out.get("end_reason"):
                out_bits.append(f"end: {out['end_reason']}")
            if "maneuver_out" in out:
                mo = out["maneuver_out"]
                dealt_s = (
                    "dealt unhooked"
                    if mo.get("dealt_note")
                    else f"dealt {mo.get('dealt', 0):.1f}"
                )
                out_bits.append(
                    f"ep hp_lost {mo.get('hp_lost', 0):.1f}, ally_hp_lost {mo.get('ally_hp_lost', 0):.1f}, "
                    f"enemy_hp_lost {mo.get('enemy_hp_lost', 0):.1f}, {dealt_s}"
                )
                if _known_num(mo.get("released_s")) is not None and _known_num(mo.get("released_s")) > 0.0:
                    out_bits.append(
                        f"motor {_fmt_opt(_known_num(mo.get('motor_s')), '.1f')}s / released {_known_num(mo.get('released_s')):.1f}s"
                    )
                if (_opt_int(mo.get("replans")) or 0) > 0:
                    out_bits.append(f"{int(mo['replans'])} replan(s)")
            elif out.get("replans"):
                out_bits.append(f"{len(out['replans'])} replan(s)")
            if "decision_outcome" in out:
                do = out["decision_outcome"]
                for h_key in ("h4", "h12"):
                    hv = do.get(h_key)
                    if isinstance(hv, dict):
                        out_bits.append(
                            f"{h_key}[hp-{hv.get('hp_lost', 0):.1f}/ally-{hv.get('ally_hp_lost', 0):.1f}/ene-{hv.get('enemy_hp_lost', 0):.1f}]"
                        )
                    elif do.get("trunc"):
                        out_bits.append(f"{h_key}[trunc]")
            if out["combat_events_recorded"]:
                out_bits.append(
                    f"{out['weapon_releases']} rel, {out['enemy_damage_dealt']:.1f} dealt, "
                    f"{out['damage_received']:.1f} recv"
                )
                if out["friendly_damage_dealt"] > 0:
                    out_bits.append(f"{out['friendly_damage_dealt']:.1f} FF")
                if out["kills"]:
                    out_bits.append(f"{out['kills']} kill(s)")
                if out["destroyed"]:
                    out_bits.append("destroyed")
            elif "maneuver_out" not in out and "decision_outcome" not in out:
                out_bits.append("combat totals unrecorded")
            if out["detours"]:
                out_bits.append(f"{out['detours']} detour(s)")
            if out["takeoffs"]:
                out_bits.append(f"{out['takeoffs']} takeoff(s)")
            if out["airborne_releases"]:
                out_bits.append(f"{out['airborne_releases']} airborne rel")

            ep_tag = f" [ep {ep['ep_id']}]" if ep.get("ep_id") is not None else ""
            preempt_tag = f"; preempted `{ep['preempts']}`" if ep.get("preempts") else ""
            reason_txt = (ep["start_reason"] or "not recorded") + preempt_tag
            lines.append(
                f"- **{ep['index']}. {ep['t_start']:.2f}–{ep['t_end']:.2f} s ({ep['duration_s']:.2f} s, "
                f"L{ep['line_start']}–L{ep['line_end']}) · `{ep['intent']}`{ep_tag}** "
                f"(reason: {reason_txt}) — **Cmd vs actual:** {cmd_txt} | {mov_txt} — "
                f"**Context:** {ctx_txt} — **Outcome:** {', '.join(out_bits)}."
            )
        lines.append("")

    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="one native Canyon .log or .log.gz file")
    parser.add_argument("--seat", type=int, help="restrict episode and stretch output to one seat")
    parser.add_argument("--json", action="store_true", help="emit structured JSON instead of Markdown")
    parser.add_argument("-o", "--output", type=Path, help="write output to a file instead of stdout")
    args = parser.parse_args(argv)

    records = list(iter_records(args.log))
    account = build_account(args.log, records, seat_filter=args.seat)
    text = json.dumps(account, indent=2) + "\n" if args.json else render_markdown(account)
    if args.output:
        args.output.write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
