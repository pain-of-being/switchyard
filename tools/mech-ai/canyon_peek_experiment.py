#!/usr/bin/env python3
"""Offline 2v2 tactical-choice pilot study on real native side-swapped Canyon logs.

Reuses `canyon_native_match.parse` for native engine events and `scikit-learn`
(`StandardScaler`, `Ridge`, `LogisticRegression`, `LeaveOneGroupOut`, metrics)
to extract compact pre-commit decision rows, measure whole-cycle exposure/HP/
wingmate and fixed-horizon outcomes, audit unsupported choices, overlap,
censoring and confounding, and evaluate one return predictor and one
ridge-release predictor on disjoint seed groups.

Observational study only: makes NO causal claims from observational actions.
"""

from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import csv
import gzip
import json
from pathlib import Path
import re
from statistics import mean
import sys
from typing import Any

import numpy as np
from sklearn.linear_model import LogisticRegression, Ridge
from sklearn.metrics import (
    brier_score_loss,
    log_loss,
    mean_absolute_error,
    r2_score,
    roc_auc_score,
    root_mean_squared_error,
)
from sklearn.model_selection import LeaveOneGroupOut
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler

_THIS_DIR = Path(__file__).resolve().parent
if str(_THIS_DIR) not in sys.path:
    sys.path.insert(0, str(_THIS_DIR))

import canyon_native_match as native  # noqa: E402

DEFAULT_INPUT_DIR = _THIS_DIR.parents[1] / "Saved/CanyonAI2017/experiments/wingmate-alpha"
DEFAULT_OUTPUT_DIR = Path(__file__).resolve().parents[2] / "Saved" / "Training" / "canyon-peek-pilot"
DEFAULT_ARMS = ("public-panel", "control-public")
DEFAULT_HOLDOUT_SEEDS = (2436958, 2447563, 2515224)

CHOICE_MAP = {
    "cool_cover": "hold_cover",
    "late_hold": "hold_cover",
    "ridge_volley": "verified_ridge",
    "trade": "open_trade",
}
PRIMARY_CHOICES = ("hold_cover", "verified_ridge", "open_trade")
FIT_BUCKETS = ("VTR-DS", "CTF-3D", "TBR")
STANCES = ("early", "lead", "even", "trail")
BASE_INTENTS = (
    "work_firing_lane",
    "seek_reported_lane",
    "give_ground_under_pressure",
    "recover_heat",
    "search_with_wing",
)

SHARED_CTX_FEATURES = (
    "hull", "hp", "heat", "ready", "ready_in", "loaded", "fuel", "spd", "eff_m",
    "sees", "spots", "tgt_seen", "tgt_m", "tgt_m_known", "tgt_age", "tgt_age_known",
    "lane_ok", "lane_known", "threats", "nearby", "exposed_yes", "exposed_known",
    "ally_alive", "ally_m", "ally_hull", "ally_drop3", "ally_tgt_known",
    "ally_lane_yes", "ally_lane_known", "clock_left", "own_alive", "enemy_alive",
    "quiet_s", "tons", "has_jets",
    *(f"fit_{b}" for b in FIT_BUCKETS),
    *(f"stance_{s}" for s in STANCES),
    *(f"intent_{i}" for i in BASE_INTENTS),
)
RIDGE_PLAN_FEATURES = ("plan_goal_m", "plan_rise_m", "plan_goal_le6", "plan_rise_le8")
ALL_PLAN_KEYS = (
    "plan_goal_m", "plan_rise_m", "plan_goal_le6", "plan_rise_le8",
    "plan_in_place", "plan_lanes", "plan_brake", "plan_n_exposers", "plan_ally_moving",
)

WM_LINE_RE = re.compile(r"LogTemp: (?:Display|Warning|Error): CanyonWingmate (\{.*\})\s*$")
ARM_FILE_RE = re.compile(r"^(.+)-(\d+)-([01])\.log$")


def _fit_bucket(fit_name: str) -> str:
    upper = (fit_name or "").upper()
    return next((b for b in FIT_BUCKETS if b in upper), "OTHER")


def _expected_ppcs(fit_name: str) -> int:
    upper = (fit_name or "").upper()
    if any(tok in upper for tok in ("2XPPC", "2XERPPC", "2XCERPPC")):
        return 2
    return 1 if "PPC" in upper else 0


def parse_match_log(path: Path, arm: str, seed: int, side: int) -> dict[str, Any]:
    """Parse one native match log reusing `canyon_native_match.parse` + CanyonWingmate JSON."""
    header: dict[str, Any] | None = None
    end_ev: dict[str, Any] | None = None
    decisions: list[dict[str, Any]] = []
    outcomes: dict[int, dict[str, Any]] = {}
    man_starts: dict[int, dict[str, Any]] = {}
    man_ends: dict[int, dict[str, Any]] = {}
    ridge_events: dict[int, list[dict[str, Any]]] = defaultdict(list)
    fires: list[dict[str, Any]] = []
    hits: list[dict[str, Any]] = []
    motions: dict[int, list[tuple[float, bool, bool]]] = defaultdict(list)

    with path.open("r", encoding="utf-8", errors="replace") as fh:
        for lineno, line in enumerate(fh, 1):
            wm = WM_LINE_RE.search(line)
            if wm:
                ev = json.loads(wm.group(1))
                k = ev.get("k")
                if k == "header":
                    header = ev
                elif k == "end":
                    end_ev = ev
                elif k == "decision":
                    decisions.append(ev)
                elif k == "outcome":
                    outcomes[int(ev["dec"])] = ev
                elif k == "maneuver":
                    ep = int(ev["ep"])
                    phase = ev.get("phase")
                    if phase == "start":
                        man_starts[ep] = ev
                    elif phase == "end":
                        man_ends[ep] = ev
                    # Ignore non-terminal phases (e.g. cool_cover "replan") as episode ends.
                elif k == "ridge":
                    ridge_events[int(ev["ep"])].append(ev)
                continue
            parsed = native.parse(line, lineno)
            if not parsed:
                continue
            ptype = parsed["type"]
            if ptype == "motion":
                motions[parsed["seat"]].append((parsed["t"], parsed["grounded"], parsed["alive"]))
            elif ptype == "fire":
                fires.append(parsed)
            elif ptype == "hit":
                hits.append(parsed)

    if header is None:
        raise ValueError(f"{path}: missing CanyonWingmate header")

    seats = {int(s["seat"]): s for s in header.get("seats", [])}
    ctrl = header.get("control_teams", [0, 0])
    wm_team = 0 if ctrl[0] else (1 if ctrl[1] else side)
    dealt = sum(
        h["damage"] for h in hits
        if not h["friendly"] and seats.get(h["seat"], {}).get("team") == wm_team
        and seats.get(h["victim"], {}).get("team") != wm_team
    )
    taken = sum(
        h["damage"] for h in hits
        if not h["friendly"] and seats.get(h["victim"], {}).get("team") == wm_team
        and seats.get(h["seat"], {}).get("team") != wm_team
    )
    winner = end_ev.get("winner") if end_ev else None
    return {
        "arm": arm, "seed": seed, "side": side, "filename": path.name,
        "complete": end_ev is not None, "wingmate_team": wm_team,
        "wingmate_win": (1 if winner == wm_team else 0) if winner in (0, 1) else None,
        "wm_dmg_net": round(dealt - taken, 2),
        "seats": seats, "decisions": decisions, "outcomes": outcomes,
        "man_starts": man_starts, "man_ends": man_ends, "ridge_events": ridge_events,
        "fires": fires, "motions": motions,
    }


def extract_precommit_ctx(decision: dict[str, Any], seat_info: dict[str, Any]) -> dict[str, float]:
    """Extract strictly pre-commit features from `decision.ctx`, `base_intent`, and static seat info."""
    ctx = decision.get("ctx", {})
    fit = _fit_bucket(str(seat_info.get("fit", "")))
    stance = str(ctx.get("stance", "early"))
    intent = str(decision.get("base_intent", ""))

    def _num(key: str, default: float = -1.0) -> float:
        return float(ctx.get(key, default))

    tgt_m, tgt_age = _num("tgt_m"), _num("tgt_age")
    lane, exposed = int(ctx.get("lane", -1)), int(ctx.get("exposed", -1))
    ally_m, ally_hull = _num("ally_m"), _num("ally_hull")
    ally_lane = int(ctx.get("ally_lane", -1))
    ready_in, fuel, quiet_s, clock = _num("ready_in"), _num("fuel"), _num("quiet_s"), _num("clock_left")

    feats: dict[str, float] = {
        "hull": _num("hull", 0.0), "hp": _num("hp", 0.0), "heat": _num("heat", 0.0),
        "ready": _num("ready", 0.0), "ready_in": max(0.0, ready_in) if ready_in >= 0.0 else 5.0,
        "loaded": float(ctx.get("loaded", 0)), "fuel": max(0.0, fuel) if fuel >= 0.0 else 0.0,
        "spd": _num("spd", 0.0), "eff_m": _num("eff_m", 0.0),
        "sees": float(ctx.get("sees", 0)), "spots": float(ctx.get("spots", 0)),
        "tgt_seen": float(ctx.get("tgt_seen", 0)),
        "tgt_m": tgt_m if tgt_m >= 0.0 else 0.0, "tgt_m_known": float(tgt_m >= 0.0),
        "tgt_age": min(tgt_age, 12.0) if tgt_age >= 0.0 else 12.0, "tgt_age_known": float(tgt_age >= 0.0),
        "lane_ok": float(lane == 1), "lane_known": float(lane >= 0),
        "threats": float(ctx.get("threats", 0)), "nearby": float(ctx.get("nearby", 0)),
        "exposed_yes": float(exposed == 1), "exposed_known": float(exposed >= 0),
        "ally_alive": float(ctx.get("ally_alive", 0)),
        "ally_m": ally_m if ally_m >= 0.0 else 0.0, "ally_hull": ally_hull if ally_hull >= 0.0 else 0.0,
        "ally_drop3": _num("ally_drop3", 0.0), "ally_tgt_known": float(ctx.get("ally_tgt_known", 0)),
        "ally_lane_yes": float(ally_lane == 1), "ally_lane_known": float(ally_lane >= 0),
        "clock_left": clock if clock >= 0.0 else 0.0,
        "own_alive": float(ctx.get("own_alive", 0)), "enemy_alive": float(ctx.get("enemy_alive", 0)),
        "quiet_s": min(quiet_s, 20.0) if quiet_s >= 0.0 else 20.0,
        "tons": float(seat_info.get("tons", 0.0)), "has_jets": float(bool(seat_info.get("jets"))),
    }
    for b in FIT_BUCKETS:
        feats[f"fit_{b}"] = float(fit == b)
    for st in STANCES:
        feats[f"stance_{st}"] = float(stance == st)
    for bi in BASE_INTENTS:
        feats[f"intent_{bi}"] = float(intent == bi)
    return feats


def _count_window_alpha(fires: list[dict[str, Any]], seat: int, t0: float, t1: float, need_ppcs: int) -> tuple[int, int]:
    by_frame: dict[int, list[str]] = defaultdict(list)
    for f in fires:
        if f["seat"] == seat and t0 - 1e-4 <= f["t"] <= t1 + 1e-4:
            by_frame[int(round(f["t"] * 10000.0))].append(str(f["weapon"]).upper())
    gauss = sum(1 for ws in by_frame.values() if any("GAUSS" in w for w in ws))
    full = sum(
        1 for ws in by_frame.values()
        if any("GAUSS" in w for w in ws) and need_ppcs > 0 and sum("PPC" in w for w in ws) >= need_ppcs
    )
    return gauss, full


def build_decision_rows(match: dict[str, Any], holdout_seeds: set[int]) -> tuple[list[dict[str, Any]], dict[str, Any]]:
    """Extract Wingmate maneuver episode rows plus decision-level overlap/censoring audit."""
    decs_by_id = {int(d["id"]): d for d in match["decisions"] if d.get("ctl") == "wingmate"}
    decs_by_seat: dict[int, list[dict[str, Any]]] = defaultdict(list)
    for d in decs_by_id.values():
        decs_by_seat[int(d["seat"])].append(d)

    overlap_cells: Counter[tuple[int, int, int, int]] = Counter()
    overlap_actions: dict[tuple[int, int, int, int], Counter[str]] = defaultdict(Counter)
    passive_covered: Counter[tuple[str, str, str]] = Counter()
    all_trunc: Counter[tuple[int, int, int]] = Counter()

    for d in decs_by_id.values():
        o = match["outcomes"].get(int(d["id"]))
        if o is not None:
            all_trunc[(int(o.get("trunc", 0)), int(o.get("h4") is not None), int(o.get("h12") is not None))] += 1
        act, st, elig = str(d.get("active", "none")), str(d.get("start", "none")), d.get("elig", {})
        exp = int(d.get("ctx", {}).get("exposed", -1))
        if act == "none" or st != "none":
            cell = (
                int(elig.get("cool_cover") == "ok" or elig.get("late_hold") == "ok"),
                int(elig.get("ridge_volley") == "ok"),
                int(elig.get("trade") == "ok"),
                exp if exp in (0, 1) else -1,
            )
            overlap_cells[cell] += 1
            label = CHOICE_MAP.get(st, f"other:{st}" if st != "none" else f"none:{d.get('base_intent', '')}")
            overlap_actions[cell][label] += 1
        if act == "none" and st == "none" and exp == 0:
            passive_covered[(str(d.get("base_intent", "")), str(elig.get("ridge_volley", "")), str(elig.get("trade", "")))] += 1

    intervals: dict[int, list[tuple[float, float, str]]] = defaultdict(list)
    for ep_id, ms in match["man_starts"].items():
        if ep_id in match["man_ends"]:
            intervals[int(ms["seat"])].append((float(ms["t"]), float(match["man_ends"][ep_id]["t"]), str(ms["name"])))

    rows: list[dict[str, Any]] = []
    split_label = "holdout" if match["seed"] in holdout_seeds else "train"
    for ep_id, ms in sorted(match["man_starts"].items()):
        me = match["man_ends"].get(ep_id)
        d = decs_by_id.get(int(ms["dec"]))
        if d is None or me is None:
            continue
        seat = int(ms["seat"])
        sinfo = match["seats"].get(seat, {})
        ally = int(ms.get("ally", sinfo.get("ally", -1)))
        raw_opt = str(ms["name"])
        t0, t1 = float(ms["t"]), float(me["t"])
        dur = float(me.get("dur", max(0.0, t1 - t0)))
        result, reason, out = str(me.get("result", "")), str(me.get("reason", "")), me.get("out", {})
        elig = d.get("elig", {})

        ctx_feats = extract_precommit_ctx(d, sinfo)
        goal_m, rise_m = float(ms.get("goal_m", -1.0)), float(ms.get("rise_m", -1.0))
        plan_feats = {
            "plan_goal_m": max(0.0, goal_m),
            "plan_rise_m": max(0.0, rise_m),
            "plan_goal_le6": float(0.0 <= goal_m <= 6.0),
            "plan_rise_le8": float(0.0 <= rise_m <= 8.0),
            "plan_in_place": float(int(ms.get("in_place", 0))),
            "plan_lanes": float(int(ms.get("lanes", 0))),
            "plan_brake": float(int(ms.get("brake", 0))),
            "plan_n_exposers": float(len(ms.get("exposers", []) or [])),
            "plan_ally_moving": float(int(ms.get("ally_moving", 0))),
        }

        exp_vals = [int(x["ctx"]["exposed"]) for x in decs_by_seat[seat] if t0 - 1e-4 <= float(x["t"]) <= t1 + 1e-4 and int(x.get("ctx", {}).get("exposed", -1)) >= 0]
        ally_exp_vals = [int(x["ctx"]["exposed"]) for x in decs_by_seat.get(ally, []) if t0 - 1e-4 <= float(x["t"]) <= t1 + 1e-4 and int(x.get("ctx", {}).get("exposed", -1)) >= 0] if ally >= 0 else []
        mot = [g for (mt, g, alive) in match["motions"].get(seat, []) if t0 - 1e-4 <= mt <= t1 + 1e-4 and alive]
        air_n = sum(not g for g in mot)
        ally_conc = any(min(t1, at1) > max(t0, at0) and an in ("ridge_volley", "cool_cover") for (at0, at1, an) in intervals.get(ally, [])) if ally >= 0 else False

        gauss_n, full_n = _count_window_alpha(match["fires"], seat, t0, t1, _expected_ppcs(str(sinfo.get("fit", ""))))
        r_evs = match["ridge_events"].get(ep_id, [])
        r_phases = {str(r.get("phase", "")) for r in r_evs}
        r_emitted = int(any(r.get("phase") == "drop" and r.get("why") == "volley_emitted" for r in r_evs))

        hp_lost, dealt = float(out.get("hp_lost", 0.0)), float(out.get("dealt", 0.0))
        ally_hp_lost, enemy_hp_lost = float(out.get("ally_hp_lost", 0.0)), float(out.get("enemy_hp_lost", 0.0))
        ally_m0, ally_m1 = float(out.get("ally_m0", -1.0)), float(out.get("ally_m1", -1.0))

        o = match["outcomes"].get(int(ms["dec"]))
        h4 = o.get("h4") if o else None
        h12 = o.get("h12") if o else None
        rows.append(
            {
                "arm": match["arm"], "seed": match["seed"], "side": match["side"], "split": split_label,
                "filename": match["filename"], "ep": ep_id, "dec": int(ms["dec"]), "seat": seat,
                "fit": _fit_bucket(str(sinfo.get("fit", ""))),
                "choice": CHOICE_MAP.get(raw_opt, f"other:{raw_opt}"), "raw_option": raw_opt,
                "t_start": round(t0, 3), "t_end": round(t1, 3), "dur": round(dur, 3),
                "result": result, "reason": reason, "preempts": str(ms.get("preempts", "none")),
                "elig_hold_cover": int(elig.get("cool_cover") == "ok" or elig.get("late_hold") == "ok"),
                "elig_verified_ridge": int(elig.get("ridge_volley") == "ok"),
                "elig_open_trade": int(elig.get("trade") == "ok"),
                "exposed0": int(d.get("ctx", {}).get("exposed", -1)),
                "exposed_dec_frac": round(sum(exp_vals) / len(exp_vals), 4) if exp_vals else None,
                "airborne_s": round(air_n * 0.25, 3),
                "airborne_frac": round(air_n / len(mot), 4) if mot else 0.0,
                "exposure_abort": int(reason in ("approach_exposed", "landing_exposed", "cover_open")),
                "heat_delta": round(float(out.get("heat1", ctx_feats["heat"])) - float(out.get("heat0", ctx_feats["heat"])), 4),
                "volley": int(out.get("volley", 0)), "gauss_frames": gauss_n, "full_alpha_frames": full_n,
                "ridge_reached_charge": int("charge" in r_phases), "ridge_reached_lift": int("lift" in r_phases),
                "ridge_emitted_volley": r_emitted,
                "hp_lost": round(hp_lost, 2), "dealt": round(dealt, 2), "own_net_hp": round(dealt - hp_lost, 2),
                "enemy_hp_lost": round(enemy_hp_lost, 2), "ally_hp_lost": round(ally_hp_lost, 2),
                "team_net_hp": round(enemy_hp_lost - hp_lost - ally_hp_lost, 2),
                "died": int(out.get("died", 0)), "ally_died": int(out.get("ally_died", 0)),
                "ally_dist_delta": round(ally_m1 - ally_m0, 2) if (ally_m0 >= 0 and ally_m1 >= 0) else None,
                "ally_exposed_frac": round(sum(ally_exp_vals) / len(ally_exp_vals), 4) if ally_exp_vals else None,
                "ally_concurrent_ridge_or_cover": int(ally_conc),
                "outcome_trunc": int(o.get("trunc", 1)) if o else 1,
                "h4_avail": int(h4 is not None), "h12_avail": int(h12 is not None),
                "h4_own_net_hp": round(float(h4["dealt"]) - float(h4["hp_lost"]), 2) if h4 else None,
                "h4_team_net_hp": round(float(h4["enemy_hp_lost"]) - float(h4["hp_lost"]) - float(h4["ally_hp_lost"]), 2) if h4 else None,
                "h12_own_net_hp": round(float(h12["dealt"]) - float(h12["hp_lost"]), 2) if h12 else None,
                "h12_team_net_hp": round(float(h12["enemy_hp_lost"]) - float(h12["hp_lost"]) - float(h12["ally_hp_lost"]), 2) if h12 else None,
                "censored_match_end": int(reason == "match_end"),
                "censored_preempt": int(reason.startswith("preempt:")),
                "censored_dead": int(reason == "dead" or int(out.get("died", 0)) == 1),
                "ctx_features": ctx_feats,
                "plan_features": plan_feats,
            }
        )
    return rows, {"cells": overlap_cells, "actions": overlap_actions, "passive_covered": passive_covered, "trunc": all_trunc}


def _safe_mean(vals: list[float]) -> float | None:
    return round(float(np.mean(vals)), 3) if vals else None


def summarize_group(rows: list[dict[str, Any]]) -> dict[str, Any]:
    n = len(rows)
    if n == 0:
        return {"n": 0}
    h4 = [r for r in rows if r["h4_avail"]]
    h12 = [r for r in rows if r["h12_avail"]]
    return {
        "n": n, "seeds": len({r["seed"] for r in rows}),
        "raw_options": dict(Counter(r["raw_option"] for r in rows)),
        "complete_rate": round(sum(r["result"] == "complete" for r in rows) / n, 4),
        "top_reasons": dict(Counter(f"{r['result']}/{r['reason']}" for r in rows).most_common(6)),
        "mean_dur_s": _safe_mean([r["dur"] for r in rows]),
        "exposed0_rate": round(sum(r["exposed0"] == 1 for r in rows) / n, 4),
        "mean_exposed_dec_frac": _safe_mean([r["exposed_dec_frac"] for r in rows if r["exposed_dec_frac"] is not None]),
        "mean_airborne_s": _safe_mean([r["airborne_s"] for r in rows]),
        "exposure_abort_rate": round(sum(r["exposure_abort"] for r in rows) / n, 4),
        "volley_rate": round(sum(r["volley"] for r in rows) / n, 4),
        "gauss_frames": sum(r["gauss_frames"] for r in rows),
        "full_alpha_frames": sum(r["full_alpha_frames"] for r in rows),
        "ridge_lift_rate": round(sum(r["ridge_reached_lift"] for r in rows) / n, 4),
        "ridge_emitted_rate": round(sum(r["ridge_emitted_volley"] for r in rows) / n, 4),
        "cycle_hp_lost": _safe_mean([r["hp_lost"] for r in rows]),
        "cycle_dealt": _safe_mean([r["dealt"] for r in rows]),
        "cycle_own_net_hp": _safe_mean([r["own_net_hp"] for r in rows]),
        "cycle_ally_hp_lost": _safe_mean([r["ally_hp_lost"] for r in rows]),
        "cycle_team_net_hp": _safe_mean([r["team_net_hp"] for r in rows]),
        "ally_exposed_frac": _safe_mean([r["ally_exposed_frac"] for r in rows if r["ally_exposed_frac"] is not None]),
        "ally_concurrent_ridge_or_cover_rate": round(sum(r["ally_concurrent_ridge_or_cover"] for r in rows) / n, 4),
        "h4_n": len(h4), "h4_own_net_hp": _safe_mean([r["h4_own_net_hp"] for r in h4]),
        "h4_team_net_hp": _safe_mean([r["h4_team_net_hp"] for r in h4]),
        "h12_n": len(h12), "h12_team_net_hp": _safe_mean([r["h12_team_net_hp"] for r in h12]),
        "censored": {
            "match_end": sum(r["censored_match_end"] for r in rows),
            "preempted": sum(r["censored_preempt"] for r in rows),
            "died": sum(r["censored_dead"] for r in rows),
            "h4_missing": n - len(h4), "h12_missing": n - len(h12),
        },
    }


def paired_arm_summary(matches: list[dict[str, Any]], arm_a: str, arm_b: str) -> dict[str, Any] | None:
    by_as: dict[tuple[str, int], list[dict[str, Any]]] = defaultdict(list)
    for m in matches:
        if m["complete"]:
            by_as[(m["arm"], m["seed"])].append(m)
    common = sorted({m["seed"] for m in matches if m["arm"] == arm_a} & {m["seed"] for m in matches if m["arm"] == arm_b})
    common = [seed for seed in common if all(
        sorted(m["side"] for m in by_as[arm, seed]) == [0, 1] for arm in (arm_a, arm_b))]
    if not common:
        return None
    win_d, dmg_d, per_seed = [], [], []
    for s in common:
        ma, mb = by_as[(arm_a, s)], by_as[(arm_b, s)]
        wa, wb = mean(x["wingmate_win"] or 0 for x in ma), mean(x["wingmate_win"] or 0 for x in mb)
        da, db = mean(x["wm_dmg_net"] for x in ma), mean(x["wm_dmg_net"] for x in mb)
        win_d.append(wa - wb)
        dmg_d.append(da - db)
        per_seed.append({"seed": s, f"{arm_a}_wins": sum(x["wingmate_win"] or 0 for x in ma), f"{arm_b}_wins": sum(x["wingmate_win"] or 0 for x in mb), "win_delta": round(wa - wb, 3), "dmg_delta": round(da - db, 1)})
    rng = np.random.default_rng(20261126)
    boot_w = np.mean(rng.choice(win_d, size=(4000, len(common)), replace=True), axis=1) if common else np.array([])
    boot_d = np.mean(rng.choice(dmg_d, size=(4000, len(common)), replace=True), axis=1) if common else np.array([])
    return {
        "arm_a": arm_a, "arm_b": arm_b, "paired_seeds": len(common),
        f"{arm_a}_wins": sum(row[f"{arm_a}_wins"] for row in per_seed),
        f"{arm_b}_wins": sum(row[f"{arm_b}_wins"] for row in per_seed),
        "games_per_arm": 2 * len(common),
        "mean_seed_win_delta": round(float(np.mean(win_d)), 4) if win_d else None,
        "win_delta_ci95": [round(float(np.quantile(boot_w, 0.025)), 4), round(float(np.quantile(boot_w, 0.975)), 4)] if len(boot_w) else None,
        "mean_seed_dmg_delta": round(float(np.mean(dmg_d)), 2) if dmg_d else None,
        "dmg_delta_ci95": [round(float(np.quantile(boot_d, 0.025)), 2), round(float(np.quantile(boot_d, 0.975)), 2)] if len(boot_d) else None,
        "per_seed": per_seed,
    }


def _build_X(rows: list[dict[str, Any]], feature_names: tuple[str, ...], include_choice: bool = False) -> np.ndarray:
    cols = []
    for r in rows:
        vec = [float(r["ctx_features"][k] if k in r["ctx_features"] else r["plan_features"][k]) for k in feature_names]
        if include_choice:
            vec.extend(float(r["choice"] == c) for c in PRIMARY_CHOICES)
        cols.append(vec)
    return np.asarray(cols, dtype=float)


def _reg_metrics(y_true: np.ndarray, y_pred: np.ndarray, ref_mean: float) -> dict[str, Any]:
    ref_mse = float(np.mean((y_true - ref_mean) ** 2))
    mse = float(np.mean((y_true - y_pred) ** 2))
    r2_ref = 1.0 - mse / ref_mse if ref_mse > 1e-12 else None
    corr = float(np.corrcoef(y_true, y_pred)[0, 1]) if (np.std(y_true) > 1e-12 and np.std(y_pred) > 1e-12) else None
    return {
        "n": int(len(y_true)),
        "rmse": round(float(root_mean_squared_error(y_true, y_pred)), 3),
        "mae": round(float(mean_absolute_error(y_true, y_pred)), 3),
        "r2_vs_train_mean": round(r2_ref, 4) if r2_ref is not None else None,
        "r2_test": round(float(r2_score(y_true, y_pred)), 4) if len(y_true) > 1 else None,
        "pearson_r": round(corr, 4) if corr is not None else None,
    }


def _clf_metrics(y_true: np.ndarray, p_pred: np.ndarray) -> dict[str, Any]:
    has_both = len(np.unique(y_true)) == 2
    p_clip = np.clip(p_pred, 1e-7, 1.0 - 1e-7)
    return {
        "n": int(len(y_true)), "pos": int(np.sum(y_true)), "base_rate": round(float(np.mean(y_true)), 4),
        "brier": round(float(brier_score_loss(y_true, p_clip)), 4),
        "log_loss": round(float(log_loss(y_true, p_clip, labels=[0, 1])), 4),
        "roc_auc": round(float(roc_auc_score(y_true, p_clip)), 4) if has_both else None,
    }


def _tune_ridge(X: np.ndarray, y: np.ndarray, groups: np.ndarray, alphas=(5.0, 20.0, 80.0, 250.0)) -> float:
    if len(np.unique(groups)) < 2:
        return 20.0
    logo = LeaveOneGroupOut()
    best_a, best_mse = alphas[0], float("inf")
    for a in alphas:
        errs = []
        for tr, va in logo.split(X, y, groups):
            mdl = make_pipeline(StandardScaler(), Ridge(alpha=a)).fit(X[tr], y[tr])
            errs.append(np.mean((y[va] - mdl.predict(X[va])) ** 2))
        if float(np.mean(errs)) < best_mse:
            best_mse, best_a = float(np.mean(errs)), a
    return best_a


def _tune_logistic(X: np.ndarray, y: np.ndarray, groups: np.ndarray, cs=(0.01, 0.05, 0.2, 1.0)) -> float:
    if len(np.unique(groups)) < 2:
        return 0.1
    logo = LeaveOneGroupOut()
    best_c, best_brier = cs[0], float("inf")
    for c in cs:
        scores = []
        for tr, va in logo.split(X, y, groups):
            if len(np.unique(y[tr])) < 2:
                p = np.full(len(va), float(np.mean(y[tr])))
            else:
                mdl = make_pipeline(StandardScaler(), LogisticRegression(C=c, max_iter=500)).fit(X[tr], y[tr])
                p = mdl.predict_proba(X[va])[:, 1]
            scores.append(brier_score_loss(y[va], np.clip(p, 1e-7, 1.0 - 1e-7)))
        if float(np.mean(scores)) < best_brier:
            best_brier, best_c = float(np.mean(scores)), c
    return best_c


def evaluate_return_predictor(rows: list[dict[str, Any]], holdout_seeds: set[int], target: str = "h4_team_net_hp") -> dict[str, Any]:
    """One return predictor (`StandardScaler + Ridge`) on pre-commit ctx + choice vs baselines."""
    usable = [r for r in rows if r["choice"] in PRIMARY_CHOICES and r.get(target) is not None]
    tr_rows = [r for r in usable if r["seed"] not in holdout_seeds]
    te_rows = [r for r in usable if r["seed"] in holdout_seeds]
    if not tr_rows or not te_rows:
        return {"error": "insufficient rows", "n_usable": len(usable)}

    def _fit_eval(tr: list[dict[str, Any]], te: list[dict[str, Any]]) -> tuple[dict[str, np.ndarray], dict[str, Any]]:
        y_tr = np.asarray([float(r[target]) for r in tr])
        g_tr = np.asarray([r["seed"] for r in tr])
        tr_mean = float(np.mean(y_tr))
        c_means = {c: float(np.mean([float(r[target]) for r in tr if r["choice"] == c])) if any(r["choice"] == c for r in tr) else tr_mean for c in PRIMARY_CHOICES}

        X_tr_ctx, X_te_ctx = _build_X(tr, SHARED_CTX_FEATURES, False), _build_X(te, SHARED_CTX_FEATURES, False)
        X_tr_add, X_te_add = _build_X(tr, SHARED_CTX_FEATURES, True), _build_X(te, SHARED_CTX_FEATURES, True)
        a_ctx = _tune_ridge(X_tr_ctx, y_tr, g_tr)
        a_add = _tune_ridge(X_tr_add, y_tr, g_tr)
        m_ctx = make_pipeline(StandardScaler(), Ridge(alpha=a_ctx)).fit(X_tr_ctx, y_tr)
        m_add = make_pipeline(StandardScaler(), Ridge(alpha=a_add)).fit(X_tr_add, y_tr)
        preds = {
            "train_mean": np.full(len(te), tr_mean),
            "choice_mean": np.asarray([c_means[r["choice"]] for r in te]),
            "ridge_ctx_only": m_ctx.predict(X_te_ctx),
            "ridge_ctx_plus_choice": m_add.predict(X_te_add),
        }
        names = list(SHARED_CTX_FEATURES) + [f"choice_{c}" for c in PRIMARY_CHOICES]
        coefs = m_add.named_steps["ridge"].coef_
        top_w = sorted(zip(names, coefs), key=lambda kv: abs(kv[1]), reverse=True)[:8]
        return preds, {"train_mean": round(tr_mean, 3), "alphas": {"ctx_only": a_ctx, "ctx_plus_choice": a_add}, "top_weights": [(k, round(float(v), 3)) for k, v in top_w]}

    ho_preds, ho_meta = _fit_eval(tr_rows, te_rows)
    y_ho = np.asarray([float(r[target]) for r in te_rows])
    ho_metrics = {k: _reg_metrics(y_ho, p, ho_meta["train_mean"]) for k, p in ho_preds.items()}

    # 8-fold Leave-One-Seed-Out CV
    all_y = np.asarray([float(r[target]) for r in usable])
    groups = np.asarray([r["seed"] for r in usable])
    loso_p = {k: np.zeros(len(usable)) for k in ("train_mean", "choice_mean", "ridge_ctx_only", "ridge_ctx_plus_choice")}
    for tr_idx, va_idx in LeaveOneGroupOut().split(usable, all_y, groups):
        p_fold, _ = _fit_eval([usable[i] for i in tr_idx], [usable[i] for i in va_idx])
        for k, vals in p_fold.items():
            loso_p[k][va_idx] = vals
    ref_m = float(np.mean(all_y))
    return {
        "target": target, "n_usable": len(usable), "n_train": len(tr_rows), "n_holdout": len(te_rows),
        "holdout": {**ho_meta, "models": ho_metrics},
        "loso_cv": {"folds": int(len(np.unique(groups))), "models": {k: _reg_metrics(all_y, p, ref_m) for k, p in loso_p.items()}},
    }


def evaluate_ridge_release_predictor(rows: list[dict[str, Any]], holdout_seeds: set[int]) -> dict[str, Any]:
    """One ridge-release predictor (`StandardScaler + LogisticRegression`) on pre-commit ctx + ridge plan."""
    sub = [r for r in rows if r["choice"] == "verified_ridge"]
    tr_rows = [r for r in sub if r["seed"] not in holdout_seeds]
    te_rows = [r for r in sub if r["seed"] in holdout_seeds]
    if not tr_rows or not te_rows:
        return {"error": "insufficient verified_ridge rows", "n_total": len(sub)}

    feat_plan = SHARED_CTX_FEATURES + RIDGE_PLAN_FEATURES

    def _fit_eval(tr: list[dict[str, Any]], te: list[dict[str, Any]]) -> tuple[dict[str, np.ndarray], dict[str, Any]]:
        y_tr = np.asarray([int(r["ridge_emitted_volley"]) for r in tr])
        g_tr = np.asarray([r["seed"] for r in tr])
        base_p = float(np.mean(y_tr))
        X_tr_c, X_te_c = _build_X(tr, SHARED_CTX_FEATURES), _build_X(te, SHARED_CTX_FEATURES)
        X_tr_p, X_te_p = _build_X(tr, feat_plan), _build_X(te, feat_plan)

        if len(np.unique(y_tr)) < 2:
            p_c = np.full(len(te), base_p)
            p_p = np.full(len(te), base_p)
            return {"base_rate": np.full(len(te), base_p), "logistic_ctx_only": p_c, "logistic_ctx_plus_plan": p_p}, {"C": None, "top_weights": []}

        c_ctx = _tune_logistic(X_tr_c, y_tr, g_tr)
        c_plan = _tune_logistic(X_tr_p, y_tr, g_tr)
        m_c = make_pipeline(StandardScaler(), LogisticRegression(C=c_ctx, max_iter=500)).fit(X_tr_c, y_tr)
        m_p = make_pipeline(StandardScaler(), LogisticRegression(C=c_plan, max_iter=500)).fit(X_tr_p, y_tr)
        coefs = m_p.named_steps["logisticregression"].coef_[0]
        top_w = sorted(zip(feat_plan, coefs), key=lambda kv: abs(kv[1]), reverse=True)[:8]
        return {
            "base_rate": np.full(len(te), base_p),
            "logistic_ctx_only": m_c.predict_proba(X_te_c)[:, 1],
            "logistic_ctx_plus_plan": m_p.predict_proba(X_te_p)[:, 1],
        }, {"C": {"ctx_only": c_ctx, "ctx_plus_plan": c_plan}, "top_weights": [(k, round(float(v), 3)) for k, v in top_w]}

    ho_p, ho_meta = _fit_eval(tr_rows, te_rows)
    y_ho = np.asarray([int(r["ridge_emitted_volley"]) for r in te_rows])
    ho_metrics = {k: _clf_metrics(y_ho, p) for k, p in ho_p.items()}

    all_y = np.asarray([int(r["ridge_emitted_volley"]) for r in sub])
    groups = np.asarray([r["seed"] for r in sub])
    loso_p = {k: np.zeros(len(sub)) for k in ("base_rate", "logistic_ctx_only", "logistic_ctx_plus_plan")}
    for tr_idx, va_idx in LeaveOneGroupOut().split(sub, all_y, groups):
        pf, _ = _fit_eval([sub[i] for i in tr_idx], [sub[i] for i in va_idx])
        for k, vals in pf.items():
            loso_p[k][va_idx] = vals
    return {
        "target": "ridge_emitted_volley", "n_total": len(sub), "n_train": len(tr_rows), "n_holdout": len(te_rows),
        "plan_features": list(RIDGE_PLAN_FEATURES),
        "holdout": {**ho_meta, "models": ho_metrics},
        "loso_cv": {"folds": int(len(np.unique(groups))), "models": {k: _clf_metrics(all_y, p) for k, p in loso_p.items()}},
    }


def discover_arm_logs(input_dir: Path, arms: tuple[str, ...]) -> tuple[list[tuple[str, int, int, Path]], dict[str, Any]]:
    selected, skipped = [], Counter()
    arm_seeds: dict[str, dict[int, set[int]]] = defaultdict(lambda: defaultdict(set))
    for p in sorted(input_dir.glob("*.log")):
        m = ARM_FILE_RE.match(p.name)
        if not m:
            skipped["_non_match_log"] += 1
            continue
        series, seed, side = m.group(1), int(m.group(2)), int(m.group(3))
        if series in arms:
            selected.append((series, seed, side, p))
            arm_seeds[series][seed].add(side)
        else:
            skipped[series] += 1
    inv = {
        a: {
            "logs": sum(len(v) for v in arm_seeds[a].values()),
            "side_swapped_seeds": sorted(s for s, ss in arm_seeds[a].items() if ss == {0, 1}),
            "unpaired_seeds": sorted(s for s, ss in arm_seeds[a].items() if ss != {0, 1}),
        }
        for a in arms
    }
    parity_p = input_dir / "public-parity.txt"
    return selected, {
        "input_dir": str(input_dir), "arms": list(arms), "arm_inventory": inv,
        "excluded_series": dict(sorted(skipped.items())),
        "parity_note": parity_p.read_text(encoding="utf-8", errors="replace").strip() if parity_p.exists() else None,
    }


def _write_decisions_csv(path: Path, rows: list[dict[str, Any]]) -> None:
    if not rows:
        path.write_text("", encoding="utf-8")
        return
    base_cols = [
        "arm", "seed", "side", "split", "filename", "ep", "dec", "seat", "fit",
        "choice", "raw_option", "t_start", "t_end", "dur", "result", "reason", "preempts",
        "elig_hold_cover", "elig_verified_ridge", "elig_open_trade",
        "exposed0", "exposed_dec_frac", "airborne_s", "airborne_frac", "exposure_abort",
        "heat_delta", "volley", "gauss_frames", "full_alpha_frames",
        "ridge_reached_charge", "ridge_reached_lift", "ridge_emitted_volley",
        "hp_lost", "dealt", "own_net_hp", "enemy_hp_lost", "ally_hp_lost", "team_net_hp",
        "died", "ally_died", "ally_dist_delta", "ally_exposed_frac", "ally_concurrent_ridge_or_cover",
        "outcome_trunc", "h4_avail", "h12_avail", "h4_own_net_hp", "h4_team_net_hp",
        "h12_own_net_hp", "h12_team_net_hp", "censored_match_end", "censored_preempt", "censored_dead",
    ]
    with path.open("w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(base_cols + [f"ctx_{k}" for k in SHARED_CTX_FEATURES] + list(ALL_PLAN_KEYS))
        for r in rows:
            w.writerow(
                [r.get(c) for c in base_cols]
                + [r["ctx_features"][k] for k in SHARED_CTX_FEATURES]
                + [r["plan_features"][k] for k in ALL_PLAN_KEYS]
            )


def run_pilot_study(
    input_dir: Path,
    output_dir: Path,
    arms: tuple[str, ...] = DEFAULT_ARMS,
    holdout_seeds: tuple[int, ...] | None = DEFAULT_HOLDOUT_SEEDS,
) -> dict[str, Any]:
    discovered, manifest = discover_arm_logs(input_dir, arms)
    if not discovered:
        raise FileNotFoundError(f"No matching logs for {arms} under {input_dir}")

    all_seeds = sorted({seed for (_, seed, _, _) in discovered})
    if holdout_seeds is not None:
        missing = sorted(set(holdout_seeds) - set(all_seeds))
        if missing:
            raise ValueError(f"Requested holdout seeds not found in corpus: {missing} (available: {all_seeds})")
        holdout_set = set(holdout_seeds)
        train_seeds = [s for s in all_seeds if s not in holdout_set]
        if not holdout_set or not train_seeds:
            raise ValueError(f"Holdout split must leave non-empty train and holdout seeds (train={train_seeds}, holdout={sorted(holdout_set)})")
    else:
        if len(all_seeds) < 2:
            raise ValueError(f"Need at least 2 seeds to split train/holdout (found {all_seeds})")
        k = max(1, len(all_seeds) // 3)
        holdout_set = set(all_seeds[-k:])
        train_seeds = all_seeds[:-k]

    matches, all_rows = [], []
    audits = {a: {"cells": Counter(), "actions": defaultdict(Counter), "passive": Counter(), "trunc": Counter()} for a in arms}
    ridge_off_decisions = Counter()
    total_wm_decisions = Counter()
    quiet_wait_behind_ridge = Counter()
    for arm, seed, side, path in discovered:
        m = parse_match_log(path, arm, seed, side)
        matches.append(m)
        for d in m["decisions"]:
            if d.get("ctl") != "wingmate":
                continue
            total_wm_decisions[arm] += 1
            elig = d.get("elig", {})
            if elig.get("ridge_volley") == "off":
                ridge_off_decisions[arm] += 1
            if (
                d.get("active") == "none"
                and d.get("start") == "none"
                and elig.get("ridge_volley") == "ok"
                and int(d.get("ctx", {}).get("exposed", -1)) == 0
            ):
                quiet_wait_behind_ridge[arm] += 1
        rows, au = build_decision_rows(m, holdout_set)
        all_rows.extend(rows)
        audits[arm]["cells"].update(au["cells"])
        for c, amap in au["actions"].items():
            audits[arm]["actions"][c].update(amap)
        audits[arm]["passive"].update(au["passive_covered"])
        audits[arm]["trunc"].update(au["trunc"])

    pub_rows = [r for r in all_rows if r["arm"] == arms[0]]
    ridge_rows = [r for r in pub_rows if r["choice"] == "verified_ridge"]
    overlap = {
        a: {
            "feasibility_cells": [
                {
                    "hold_cover_ok": c[0], "verified_ridge_ok": c[1], "open_trade_ok": c[2], "exposed": c[3],
                    "decisions": n, "actions": dict(audits[a]["actions"][c].most_common()),
                    "has_primary_overlap": sum(k in PRIMARY_CHOICES for k in audits[a]["actions"][c]) >= 2,
                }
                for c, n in audits[a]["cells"].most_common()
            ],
            "passive_covered_non_commit_count": sum(audits[a]["passive"].values()),
            "passive_covered_top": [{"base_intent": k[0], "ridge_elig": k[1], "trade_elig": k[2], "count": v} for k, v in audits[a]["passive"].most_common(6)],
            "quiet_wait_behind_eligible_ridge_decisions": quiet_wait_behind_ridge[a],
            "decision_outcome_censoring": {f"trunc={k[0]}_h4={k[1]}_h12={k[2]}": v for k, v in sorted(audits[a]["trunc"].items())},
        }
        for a in arms
    }

    # Compute corpus-derived diagnostics for caveats (no hardcoded empirical claims)
    cover_cool_ready = sum(
        1 for r in all_rows
        if r["choice"] == "hold_cover" and r["ctx_features"]["heat"] < 0.55 and r["ctx_features"]["ready"] >= 0.5
    )
    joint_cover_ridge_ok = {
        a: sum(n for c, n in audits[a]["cells"].items() if c[0] == 1 and c[1] == 1)
        for a in arms
    }
    joint_ridge_trade_actions = {
        a: dict(
            sum(
                (audits[a]["actions"][c] for c in audits[a]["cells"] if c[1] == 1 and c[2] == 1),
                Counter(),
            )
        )
        for a in arms
    }
    arms_ridge_off = [a for a in arms if total_wm_decisions[a] > 0 and ridge_off_decisions[a] == total_wm_decisions[a]]
    censoring_by_arm = {
        a: {
            "episodes": sum(r["arm"] == a for r in all_rows),
            "match_end": sum(r["censored_match_end"] for r in all_rows if r["arm"] == a),
            "preempted_total": sum(r["censored_preempt"] for r in all_rows if r["arm"] == a),
            "preempted_trade": sum(r["censored_preempt"] for r in all_rows if r["arm"] == a and r["raw_option"] == "trade"),
            "h4_missing": sum(not r["h4_avail"] for r in all_rows if r["arm"] == a),
            "h12_missing": sum(not r["h12_avail"] for r in all_rows if r["arm"] == a),
        }
        for a in arms
    }

    report = {
        "schema": "canyon-peek-offline-pilot-v2",
        "manifest": manifest,
        "split": {"train_seeds": train_seeds, "holdout_seeds": sorted(holdout_set), "all_seeds": all_seeds},
        "paired_arm_comparison": paired_arm_summary(matches, arms[0], arms[1]) if len(arms) >= 2 else None,
        "proxy_taxonomy": {
            "hold_cover": "Proxy grouping native `cool_cover` (typically a move to cover while hot/exposed) and `late_hold` (late clock/lead anchor maneuver); original `raw_option` is preserved on every row.",
            "verified_ridge": "Proxy for native `ridge_volley` (covered ridge approach/charge/lift/drop/land cycle).",
            "open_trade": "Proxy for native `trade` (includes both in-place holds and `in_place=0` step moves to a firing lane).",
        },
        "choice_summaries_by_arm": {
            a: {
                **{c: summarize_group([r for r in all_rows if r["arm"] == a and r["choice"] == c]) for c in PRIMARY_CHOICES},
                "by_raw_option": {
                    opt: summarize_group([r for r in all_rows if r["arm"] == a and r["raw_option"] == opt])
                    for opt in sorted({r["raw_option"] for r in all_rows if r["arm"] == a})
                },
                "other_maneuvers": summarize_group([r for r in all_rows if r["arm"] == a and r["choice"] not in PRIMARY_CHOICES]),
            }
            for a in arms
        },
        "stratifications": {
            "verified_ridge_exposed0": summarize_group([r for r in ridge_rows if r["exposed0"] == 0]),
            "verified_ridge_exposed1": summarize_group([r for r in ridge_rows if r["exposed0"] == 1]),
            "verified_ridge_short_low": summarize_group([r for r in ridge_rows if r["plan_features"]["plan_goal_le6"] == 1.0 and r["plan_features"]["plan_rise_le8"] == 1.0]),
            "verified_ridge_long_or_tall": summarize_group([r for r in ridge_rows if not (r["plan_features"]["plan_goal_le6"] == 1.0 and r["plan_features"]["plan_rise_le8"] == 1.0)]),
            "open_trade_pub_in_place": summarize_group([r for r in pub_rows if r["raw_option"] == "trade" and r["plan_features"]["plan_in_place"] == 1.0]),
            "open_trade_pub_step": summarize_group([r for r in pub_rows if r["raw_option"] == "trade" and r["plan_features"]["plan_in_place"] == 0.0]),
            "open_trade_pub_uncensored": summarize_group([r for r in pub_rows if r["choice"] == "open_trade" and not r["censored_preempt"] and not r["censored_match_end"]]),
        },
        "overlap_and_censoring": overlap,
        "predictors": {
            "return_predictor": evaluate_return_predictor(pub_rows, holdout_set, target="h4_team_net_hp"),
            "ridge_release_predictor": evaluate_ridge_release_predictor(pub_rows, holdout_set),
        },
        "caveats": {
            "no_causal_claims": (
                f"Observational choice comparisons are confounded by deterministic priority selection and state-gated "
                f"eligibility; only paired arm-level match deltas across the {len(all_seeds)} corpus seeds represent an intervention."
            ),
            "observed_support_counts": {
                "hold_cover_proxy_while_cool_and_ready": cover_cool_ready,
                "quiet_wait_behind_eligible_ridge_by_arm": dict(quiet_wait_behind_ridge),
                "joint_hold_cover_and_ridge_ok_decisions_by_arm": joint_cover_ridge_ok,
                "joint_ridge_and_trade_ok_actions_by_arm": joint_ridge_trade_actions,
                "arms_with_ridge_volley_disabled": arms_ridge_off,
                "censoring_by_arm": censoring_by_arm,
            },
            "proxy_and_unobserved_note": (
                "Native `cool_cover` (move to cover while hot/exposed), `late_hold` (late clock/lead hold), and `trade` "
                "(in-place or step to a lane) are imperfect proxies; a quiet choice to keep waiting behind an eligible "
                "ridge without committing may be genuinely unobserved under deterministic priority."
            ),
        },
    }

    output_dir.mkdir(parents=True, exist_ok=True)
    (output_dir / "pilot_report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    _write_decisions_csv(output_dir / "pilot_decisions.csv", all_rows)
    return report


def fit_from_archive(path: Path, arm: str) -> dict[str, Any]:
    """Repeat the fitted metrics from the published decision table and recorded split."""
    opener = gzip.open if path.suffix == ".gz" else open
    rows = []
    splits = {}
    with opener(path, "rt", newline="", encoding="utf-8") as stream:
        for record in csv.DictReader(stream):
            if record["arm"] != arm:
                continue
            seed = int(record["seed"])
            split = record["split"]
            if split not in ("train", "holdout") or splits.setdefault(seed, split) != split:
                raise ValueError(f"Inconsistent split for seed {seed}")
            rows.append({
                "seed": seed, "choice": record["choice"],
                "h4_team_net_hp": float(record["h4_team_net_hp"]) if record["h4_team_net_hp"] else None,
                "ridge_emitted_volley": int(record["ridge_emitted_volley"]),
                "ctx_features": {key: float(record["ctx_" + key]) for key in SHARED_CTX_FEATURES},
                "plan_features": {key: float(record[key]) for key in RIDGE_PLAN_FEATURES},
            })
    if set(splits.values()) != {"train", "holdout"}:
        raise ValueError(f"Missing training or holdout decisions for {arm}")
    held_out = {seed for seed, split in splits.items() if split == "holdout"}
    return {"return_predictor": evaluate_return_predictor(rows, held_out),
            "ridge_release_predictor": evaluate_ridge_release_predictor(rows, held_out)}


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__)
    source = p.add_mutually_exclusive_group()
    source.add_argument("--input-dir", type=Path, default=DEFAULT_INPUT_DIR)
    source.add_argument("--refit-csv", type=Path, help="Refit from the archived decision table and print predictor JSON")
    p.add_argument("--output-dir", type=Path, default=DEFAULT_OUTPUT_DIR)
    p.add_argument("--arms", default=",".join(DEFAULT_ARMS))
    p.add_argument("--holdout-seeds", default=",".join(map(str, DEFAULT_HOLDOUT_SEEDS)))
    args = p.parse_args(argv)
    arms = tuple(a.strip() for a in args.arms.split(",") if a.strip())
    if not arms:
        p.error("Provide at least one arm")
    if args.refit_csv:
        print(json.dumps(fit_from_archive(args.refit_csv, arms[0]), indent=2))
        return 0
    holdout = tuple(int(s.strip()) for s in args.holdout_seeds.split(",") if s.strip())
    rep = run_pilot_study(args.input_dir, args.output_dir, arms=arms, holdout_seeds=holdout)
    print(f"Wrote pilot_report.json and pilot_decisions.csv to {args.output_dir}")
    pa = rep.get("paired_arm_comparison")
    if pa:
        print(f"Paired arms ({pa['arm_a']} vs {pa['arm_b']}): {pa[pa['arm_a']+'_wins']}/{pa['games_per_arm']} vs {pa[pa['arm_b']+'_wins']}/{pa['games_per_arm']} wins (delta {pa['mean_seed_win_delta']:+.4f}, CI95 {pa['win_delta_ci95']})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
