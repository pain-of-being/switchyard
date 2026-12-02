"""Focused tests for tools/mech-ai/canyon_wingmate_account.py."""
from __future__ import annotations

import gzip
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL_PATH = ROOT / "tools/mech-ai/canyon_wingmate_account.py"
NATIVE_PATH = ROOT / "tools/mech-ai/canyon_native_match.py"


def _load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(mod)
    return mod


wm_account = _load("canyon_wingmate_account", TOOL_PATH)
native = _load("canyon_native_match", NATIVE_PATH)


def _wm_line(payload: dict) -> str:
    return "LogTemp: Display: CanyonWingmate " + json.dumps(payload, separators=(",", ":"))


def _motion_line(
    t: float,
    seat: int,
    x: float,
    y: float,
    z: float = 1000.0,
    yaw: float = 0.0,
    throttle: float = 0.8,
    speed: float = 1200.0,
    grounded: int = 1,
    alive: int = 1,
    substeps: tuple[float, float] | None = (0.25, 0.0),
) -> str:
    base = f"LogTemp: Display: CanyonMovement,{t:.3f},{seat},{x:.1f},{y:.1f},{z:.1f},{yaw:.2f},{throttle:.3f},{speed:.1f},{grounded},{alive}"
    if substeps is not None:
        sup, pwr = substeps
        base += f",0.0,1.0000,{sup:.4f},{pwr:.4f},{sup:.4f},{pwr:.4f}"
    return base


def _sample_2v2_wingmate_log(dealt_hook: int = 0, include_events: bool = True) -> list[str]:
    lines = [
        "LogInit: Command Line: -CanyonBattle=2v2 -CanyonWingmateTeam=0 -CanyonPilotLog -CanyonBattleMoveLog",
        "LogTemp: Display: CanyonBattle started | 2v2 | seed 4242 | seconds 60 | spectator 0",
        "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 2 | TBR Prime | V(X=0.0, Y=0.0, Z=1000.0)",
        "LogTemp: Display: CanyonBattle seat 1 | team 0 | class 3 | VTR-DS 2xPPC + Gauss | V(X=0.0, Y=2000.0, Z=1000.0)",
        "LogTemp: Display: CanyonBattle seat 2 | team 1 | class 2 | CTF-3D Gauss + 2xERPPC | V(X=35000.0, Y=0.0, Z=1000.0)",
        "LogTemp: Display: CanyonBattle seat 3 | team 1 | class 3 | VTR-DS 2xPPC + Gauss | V(X=35000.0, Y=2000.0, Z=1000.0)",
        "LogTemp: Display: CanyonPilot seat 0 | team 0 | observed | TBR Prime | jets 1 poptart 0 | map floor +0 cm",
        "LogTemp: Display: CanyonPilot seat 1 | team 0 | bot | VTR-DS 2xPPC + Gauss | jets 1 poptart 1 | map floor +0 cm",
        "LogTemp: Display: CanyonPilot seat 2 | team 1 | bot | CTF-3D Gauss + 2xERPPC | jets 1 poptart 1 | map floor +0 cm",
        "LogTemp: Display: CanyonPilot seat 3 | team 1 | bot | VTR-DS 2xPPC + Gauss | jets 1 poptart 1 | map floor +0 cm",
        _wm_line(
            {
                "k": "header",
                "v": 1,
                "t": 0,
                "schema": "canyon-wingmate-trace",
                "prefix": "CanyonWingmate",
                "seed": 4242,
                "team_size": 2,
                "match_s": 60,
                "mode": "control",
                "control_teams": [1, 0],
                "source": "cli",
                "pilots": ["network", "network"],
                "tactics": [2, 2],
                "comms": [2, 2],
                "options": ["regroup", "crossfire", "cool_cover", "withdraw"],
                "horizons": [4, 12],
                "eval_hz": 2,
                "seats": [
                    {"seat": 0, "team": 0, "ctl": "human", "fit": "TBR Prime", "tons": 75, "jets": 1, "ally": 1},
                    {"seat": 1, "team": 0, "ctl": "wingmate", "fit": "VTR-DS 2xPPC + Gauss", "tons": 80, "jets": 1, "ally": 0},
                    {"seat": 2, "team": 1, "ctl": "baseline", "fit": "CTF-3D Gauss + 2xERPPC", "tons": 70, "jets": 1, "ally": 3},
                    {"seat": 3, "team": 1, "ctl": "baseline", "fit": "VTR-DS 2xPPC + Gauss", "tons": 80, "jets": 1, "ally": 2},
                ],
            }
        ),
    ]
    if include_events:
        lines.append("LogTemp: Display: CanyonBattle event recording | enabled 1")

    # Motion samples from t=0 to t=14s at 4 Hz for seats 0 and 1.
    for step in range(0, 57):
        t = step * 0.25
        # Human seat 0 walks forward steadily along +X.
        lines.append(_motion_line(t, 0, x=t * 1000.0, y=0.0, throttle=0.7, speed=1000.0))
        # Wingmate seat 1 moves during crossfire (2..6s), then stalls during cool_cover (7..11s).
        if t <= 6.5:
            x1, y1, thr1, spd1 = t * 900.0, 2000.0 + t * 500.0, 0.85, 1100.0
        else:
            x1, y1, thr1, spd1 = 5850.0, 5250.0, 0.90, 15.0
        lines.append(_motion_line(t, 1, x=x1, y=y1, throttle=thr1, speed=spd1))

    # Seat 1: baseline gap at t=0.5, crossfire ep 1 (2.0..6.0 complete), cool_cover ep 2 (7.0..11.0 abort stuck + yield tick).
    lines += [
        _wm_line(
            {
                "k": "decision",
                "v": 1,
                "t": 0.5,
                "id": 0,
                "seat": 1,
                "team": 0,
                "ctl": "wingmate",
                "owner": "baseline",
                "active": "none",
                "ep": -1,
                "best": "none",
                "start": "none",
                "elig": {"regroup": "near_ally", "crossfire": "no_ally_tgt", "cool_cover": "cool", "withdraw": "healthy"},
                "act": {"fwd": 0.85, "str": 0.0, "twist": 0.0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1.0},
                "ctx": {
                    "hull": 1.0, "hp": 1.0, "heat": 0.0, "ready": 1.0, "loaded": 1, "fuel": 1.0, "spd": 9.0, "eff_m": 540,
                    "tgt": -1, "nav": -1, "sees": 0, "spots": 0, "tgt_seen": 0, "tgt_m": -1, "tgt_age": -1, "lane": -1,
                    "threats": 0, "nearby": 1, "exposed": -1, "cover_m": -1, "ally": 0, "ally_h": 1, "ally_alive": 1,
                    "ally_m": 20.0, "ally_hull": 1.0, "ally_drop3": 0.0, "ally_tgt": -1, "ally_tgt_known": 0,
                },
            }
        ),
        _wm_line(
            {
                "k": "maneuver",
                "v": 1,
                "t": 2.0,
                "phase": "start",
                "ep": 1,
                "dec": 1,
                "seat": 1,
                "team": 0,
                "name": "crossfire",
                "goal": [6000, 5500, 1000],
                "goal_m": 45.0,
                "route_n": 2,
                "target": 2,
                "ally": 0,
                "ally_h": 1,
                "why": "ally_target_2_flank_52deg",
                "preempts": "none",
            }
        ),
        _wm_line(
            {
                "k": "decision",
                "v": 1,
                "t": 2.0,
                "id": 1,
                "seat": 1,
                "team": 0,
                "ctl": "wingmate",
                "owner": "wingmate",
                "active": "crossfire",
                "ep": 1,
                "best": "crossfire",
                "start": "crossfire",
                "elig": {"regroup": "near_ally", "crossfire": "ok", "cool_cover": "cool", "withdraw": "healthy"},
                "act": {"fwd": 0.8, "str": 0.2, "twist": 0.0, "fire": 1, "tgt": 1, "aim": 0, "jet": -1.0},
                "ctx": {
                    "hull": 1.0, "hp": 1.0, "heat": 0.25, "ready": 1.0, "loaded": 1, "fuel": 1.0, "spd": 11.0, "eff_m": 540,
                    "tgt": 2, "nav": 2, "sees": 1, "spots": 1, "tgt_seen": 1, "tgt_m": 310.0, "tgt_age": 0.1, "lane": 1,
                    "threats": 1, "nearby": 1, "exposed": 1, "cover_m": 22.0, "ally": 0, "ally_h": 1, "ally_alive": 1,
                    "ally_m": 32.0, "ally_hull": 0.95, "ally_drop3": 0.02, "ally_tgt": 2, "ally_tgt_known": 1,
                },
            }
        ),
        _wm_line(
            {
                "k": "tick",
                "v": 1,
                "t": 3.0,
                "ep": 1,
                "seat": 1,
                "name": "crossfire",
                "motor": "maneuver",
                "goal_m": 28.0,
                "ally_m": 38.0,
                "heat": 0.42,
                "tgt_seen": 1,
                "cmd": {"drive": 0.85, "steer": 0.12, "jets": 0, "twisting": 0, "trig": 0, "taps": 1},
            }
        ),
        _wm_line(
            {
                "k": "maneuver",
                "v": 1,
                "t": 6.0,
                "phase": "end",
                "ep": 1,
                "seat": 1,
                "team": 0,
                "name": "crossfire",
                "result": "complete",
                "reason": "sight",
                "dur": 4.0,
                "out": {
                    "hp_lost": 12.0, "ally_hp_lost": 5.0, "enemy_hp_lost": 35.0, "dealt": 25.0 if dealt_hook else 0.0,
                    "heat0": 0.25, "heat1": 0.78, "ally_m0": 32.0, "ally_m1": 51.0, "goal_m1": 4.2,
                    "reached": 1, "sight": 1, "died": 0, "ally_died": 0,
                },
            }
        ),
        _wm_line(
            {
                "k": "maneuver",
                "v": 1,
                "t": 7.0,
                "phase": "start",
                "ep": 2,
                "dec": 2,
                "seat": 1,
                "team": 0,
                "name": "cool_cover",
                "goal": [5000, 4000, 1000],
                "goal_m": 16.0,
                "route_n": 1,
                "target": 2,
                "ally": 0,
                "ally_h": 1,
                "why": "hot_exposed_pocket_16m",
                "preempts": "none",
            }
        ),
        _wm_line(
            {
                "k": "tick",
                "v": 1,
                "t": 8.0,
                "ep": 2,
                "seat": 1,
                "name": "cool_cover",
                "motor": "yield",
                "goal_m": 15.8,
                "ally_m": 58.0,
                "heat": 0.76,
                "tgt_seen": 1,
                "cmd": {"drive": -0.80, "steer": 0.25, "jets": 0, "twisting": 1, "trig": 0, "taps": 0},
            }
        ),
        _wm_line(
            {
                "k": "maneuver",
                "v": 1,
                "t": 11.0,
                "phase": "end",
                "ep": 2,
                "seat": 1,
                "team": 0,
                "name": "cool_cover",
                "result": "abort",
                "reason": "stuck",
                "dur": 4.0,
                "out": {
                    "hp_lost": 22.0, "ally_hp_lost": 0.0, "enemy_hp_lost": 0.0, "dealt": 0.0,
                    "heat0": 0.78, "heat1": 0.55, "ally_m0": 54.0, "ally_m1": 65.0, "goal_m1": 15.5,
                    "reached": 0, "sight": 1, "died": 0, "ally_died": 0,
                },
            }
        ),
        _wm_line(
            {
                "k": "outcome",
                "v": 1,
                "t": 2.0,
                "dec": 1,
                "seat": 1,
                "trunc": 0,
                "h4": {"hp_lost": 12.0, "ally_hp_lost": 5.0, "enemy_hp_lost": 35.0, "dealt": 25.0 if dealt_hook else 0.0, "died": 0, "ally_died": 0, "enemy_down": 0},
                "h12": {"hp_lost": 34.0, "ally_hp_lost": 5.0, "enemy_hp_lost": 35.0, "dealt": 25.0 if dealt_hook else 0.0, "died": 0, "ally_died": 0, "enemy_down": 0},
            }
        ),
        # Baseline opponent seat 2 with counterfactual eligible best="regroup" and -1 unknown sentinels.
        _wm_line(
            {
                "k": "decision",
                "v": 1,
                "t": 2.5,
                "id": 3,
                "seat": 2,
                "team": 1,
                "ctl": "baseline",
                "owner": "baseline",
                "active": "none",
                "ep": -1,
                "best": "regroup",
                "start": "none",
                "elig": {"regroup": "ok", "crossfire": "no_ally_tgt", "cool_cover": "cool", "withdraw": "healthy"},
                "act": {"fwd": 0.5, "str": -0.3, "twist": 0.0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1.0},
                "ctx": {
                    "hull": 0.9, "hp": 0.88, "heat": 0.15, "ready": 1.0, "loaded": 1, "fuel": 1.0, "spd": 7.0, "eff_m": 540,
                    "tgt": -1, "nav": -1, "sees": 0, "spots": 0, "tgt_seen": 0, "tgt_m": -1, "tgt_age": -1, "lane": -1,
                    "threats": 0, "nearby": 0, "exposed": -1, "cover_m": -1, "ally": 3, "ally_h": 0, "ally_alive": 1,
                    "ally_m": 240.0, "ally_hull": 1.0, "ally_drop3": 0.0, "ally_tgt": -1, "ally_tgt_known": 0,
                },
            }
        ),
        _wm_line(
            {
                "k": "outcome",
                "v": 1,
                "t": 2.5,
                "dec": 3,
                "seat": 2,
                "trunc": 1,
                "h4": {"hp_lost": 35.0, "ally_hp_lost": 0.0, "enemy_hp_lost": 12.0, "dealt": 0.0, "died": 0, "ally_died": 0, "enemy_down": 0},
                "h12": None,
            }
        ),
        _wm_line(
            {
                "k": "end",
                "v": 1,
                "t": 14.0,
                "reason": "finish",
                "winner": 0,
                "alive": [2, 2],
                "decisions": 4,
                "episodes": 2,
                "dealt_hook": dealt_hook,
                "trunc": 1,
            }
        ),
    ]
    if include_events:
        lines += [
            "LogTemp: Display: CanyonBattle fire | t 3.5000 | seat 1 | mount 0 | PPC | count 2 | airborne 0",
            "LogTemp: Display: CanyonBattle hit | t 3.7000 | seat 1 | victim 2 | mount 0 | PPC | region Center Torso | armor 20.0000 | structure 5.0000 | friendly 0 | killed 0",
        ]
    lines += [
        "LogTemp: Display: CanyonBattle complete | Team A | seed 4242 | alive 2:2 | t 14.00 | releases 2 | airborne 0",
        "LogTemp: Display: CanyonBattle enemy damage | A 25.0 | B 12.0",
    ]
    return lines


class WingmateAccountTests(unittest.TestCase):
    def test_wingmate_v1_trace_full_2v2_human_ally_and_baseline_opponent(self):
        lines = _sample_2v2_wingmate_log(dealt_hook=0, include_events=True)
        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("match.log"), recs)

        self.assertTrue(acc["match"]["complete"])
        self.assertEqual(acc["coverage"]["wingmate_mode"], "control")
        self.assertEqual(acc["coverage"]["wingmate_seats"], [1, 2])
        self.assertFalse(acc["coverage"]["wingmate_dealt_hook"])

        by_seat = {s["seat"]: s for s in acc["seats"]}
        # Seat 0 is human (observed), never given an invented reason.
        self.assertTrue(by_seat[0]["is_human"])
        self.assertEqual(by_seat[0]["controller"], "human (observed)")
        self.assertIn("human seat", by_seat[0]["episodes"][0]["start_reason"])

        # Seat 1 (wingmate) has opening pre-eval + baseline gap + crossfire (complete) + baseline gap + cool_cover (abort stuck) + tail gap.
        s1 = by_seat[1]
        self.assertTrue(s1["ally_is_human"])
        self.assertEqual(s1["ally_seat"], 0)
        self.assertEqual(
            [e["intent"] for e in s1["episodes"]],
            ["baseline_control", "baseline_control", "crossfire", "baseline_control", "cool_cover", "baseline_control"],
        )

        ep_cf = s1["episodes"][2]
        self.assertEqual(ep_cf["ep_id"], 1)
        self.assertEqual(ep_cf["start_reason"], "ally_target_2_flank_52deg")
        self.assertEqual(ep_cf["end_result"], "complete")
        self.assertEqual(ep_cf["end_reason"], "sight")
        self.assertEqual(ep_cf["command"]["level"], "motor_command")
        self.assertEqual(ep_cf["command"]["motor_modes"], {"maneuver": 1})
        self.assertEqual(ep_cf["known_context"]["ally_targets"], [2])
        self.assertEqual(ep_cf["known_context"]["muzzle_lane_range"], [1.0, 1.0])
        self.assertEqual(ep_cf["outcome"]["weapon_releases"], 2)
        self.assertEqual(ep_cf["outcome"]["enemy_damage_dealt"], 25.0)
        self.assertEqual(ep_cf["outcome"]["maneuver_out"]["dealt_note"], "unhooked (end.dealt_hook=0)")
        self.assertEqual(ep_cf["outcome"]["decision_outcome"]["h4"]["enemy_hp_lost"], 35.0)

        ep_cool = s1["episodes"][4]
        self.assertEqual(ep_cool["end_result"], "abort")
        self.assertEqual(ep_cool["end_reason"], "stuck")
        self.assertEqual(ep_cool["command"]["motor_modes"], {"yield": 1})
        self.assertEqual(ep_cool["actual_movement"]["net_displacement_m"], 0.0)

        # Seat 2 (baseline opponent) has opening pre-eval + baseline span preserving counterfactual best.
        s2 = by_seat[2]
        self.assertEqual(s2["controller"], "baseline")
        self.assertEqual(len(s2["episodes"]), 2)
        s2_span = s2["episodes"][1]
        self.assertEqual(s2_span["owner"], "baseline")
        self.assertIn("regroup", s2_span["intent"])
        self.assertNotIn("target_range_m", s2_span["known_context"])
        self.assertNotIn("cover_m_range", s2_span["known_context"])
        self.assertTrue(s2_span["outcome"]["decision_outcome"]["trunc"])
        self.assertIsNone(s2_span["outcome"]["decision_outcome"]["h12"])

        # Surprising stretches catch maneuver_abort, yield_override, and command_vs_movement_mismatch.
        kinds = {(st["seat"], st["kind"]) for st in acc["surprising_stretches"]}
        self.assertIn((1, "maneuver_abort"), kinds)
        self.assertIn((1, "yield_override"), kinds)
        self.assertIn((1, "command_vs_movement_mismatch"), kinds)

        # Markdown renders cleanly with line refs and missing-data notes (truncated horizon + sweep absent).
        md = wm_account.render_markdown(acc)
        self.assertIn("`crossfire` [ep 1]", md)
        self.assertIn("`cool_cover` [ep 2]", md)
        self.assertIn("truncated decision outcome horizon", md)
        self.assertIn("dealt unhooked", md)

    def test_baseline_only_distinguishes_missing_streams_without_inventing(self):
        lines = [
            "LogTemp: Display: CanyonBattle started | 2v2 | seed 77 | seconds 10 | spectator 1",
            "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 2 | Rifleman | bot",
            "LogTemp: Display: CanyonBattle seat 1 | team 0 | class 0 | Scout | bot",
            "LogTemp: Display: CanyonBattle seat 2 | team 1 | class 2 | Marauder | bot",
            "LogTemp: Display: CanyonBattle seat 3 | team 1 | class 3 | Atlas | bot",
            "LogTemp: Display: CanyonPilot control | pilot network | tactics v1 | skill Elite (reaction 0.19 s, aim wander 0.05 deg)",
        ]
        # Legacy motion (no substep fields), plus 6s of direct sight while cool — without event_recording!
        for k in range(25):
            lines.append(_motion_line(k * 0.25, 0, x=0.0, y=0.0, throttle=0.0, speed=0.0, substeps=None))
        for sec in range(6):
            lines.append(
                f"LogTemp: Display: CanyonPilot | t {sec:.1f} | seat 0 | move +0.10 strafe +0.00 twist +0.00 jet -1.00 | "
                f"target 0 aim 0 fire 1 | intent 2 selected 2 | sees 1 spots 0 | heat 10% fuel 100% | "
                f"jets policy 0 assist 0 peeks 0 | search off | selected sight 1 | nav 2"
            )
        lines.append("LogTemp: Display: CanyonBattle complete | Draw | seed 77 | alive 2:2 | t 6.00 | releases 0 | airborne 0")

        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("legacy.log"), recs)

        cov = acc["coverage"]
        self.assertFalse(cov["wingmate_trace"])
        self.assertFalse(cov["combat_event_log"])
        self.assertFalse(cov["complete_substep_telemetry"])
        self.assertFalse(cov["sweep_log"])
        joined_missing = " ".join(cov["missing_data"])
        self.assertIn("CanyonWingmate", joined_missing)
        self.assertIn("substep integrals", joined_missing)
        self.assertIn("-CanyonBattleEventLog", joined_missing)

        # No unsupported_hover (no substep data) and no direct_sight_no_fire (no combat event stream).
        stretch_kinds = {st["kind"] for st in acc["surprising_stretches"]}
        self.assertNotIn("unsupported_hover", stretch_kinds)
        self.assertNotIn("direct_sight_no_fire", stretch_kinds)

        s0_ep = next(s for s in acc["seats"] if s["seat"] == 0)["episodes"][0]
        self.assertEqual(s0_ep["command"]["level"], "pre_motor_request")
        self.assertIn("not recorded", s0_ep["start_reason"])
        self.assertFalse(s0_ep["outcome"]["combat_events_recorded"])

    def test_surprising_stretches_hover_looping_dry_sight_ff_churn_and_separation(self):
        lines = [
            "LogTemp: Display: CanyonBattle started | 2v2 | seed 99 | seconds 30 | spectator 1",
            "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 2 | JM6 | bot",
            "LogTemp: Display: CanyonBattle seat 1 | team 0 | class 2 | TBR | bot",
            "LogTemp: Display: CanyonBattle seat 2 | team 1 | class 2 | CTF | bot",
            "LogTemp: Display: CanyonBattle seat 3 | team 1 | class 3 | VTR | bot",
            "LogTemp: Display: CanyonBattle event recording | enabled 1",
            "LogTemp: Display: CanyonPilot first contact | t 1.00 | team 0 | seat 1",
        ]
        # Seat 0: unsupported hover for 5 s (t=0..5s) with 0 supported/powered substeps, then loops 160m path with 0m net (t=5.25..14s).
        for step in range(21):
            lines.append(_motion_line(step * 0.25, 0, x=0.0, y=0.0, throttle=0.0, speed=0.0, grounded=0, substeps=(0.0, 0.0)))
        for step in range(21, 57):
            t = step * 0.25
            # Oscillate back and forth by 5m every 0.25s -> ~175m path, 0m net!
            x = 500.0 if step % 2 else 0.0
            lines.append(_motion_line(t, 0, x=x, y=0.0, throttle=0.8, speed=1200.0, grounded=1, substeps=(0.25, 0.0)))
        # Seat 1 stays 300 m away from seat 0 for 10 s (t=0..10s) -> teammate_separation.
        for step in range(41):
            lines.append(_motion_line(step * 0.25, 1, x=30000.0, y=0.0, throttle=0.2, speed=200.0, grounded=1, substeps=(0.25, 0.0)))

        # Seat 0 has no sight/spots for 16 s after first contact (t=1..17s) -> prolonged_no_contact + looping episode.
        for sec in range(1, 18):
            mode = "angle" if 6 <= sec <= 14 else "off"
            lines.append(
                f"LogTemp: Display: CanyonPilot | t {sec:.1f} | seat 0 | move +0.90 strafe +0.00 twist +0.00 jet -1.00 | "
                f"target 0 aim 0 fire 1 | intent -1 selected -1 | sees 0 spots 0 | heat 0% fuel 100% | "
                f"jets policy 0 assist 0 peeks 0 | search {mode} | selected sight 0 | nav -1"
            )

        # Seat 2 has direct sight with lane=0 blocked muzzle for 5 s and 0 releases -> direct_sight_no_fire noting lane=0.
        for sec in (2.0, 4.0, 6.0, 7.0):
            lines.append(
                _wm_line(
                    {
                        "k": "decision", "v": 1, "t": sec, "id": int(sec), "seat": 2, "team": 1, "ctl": "wingmate",
                        "owner": "baseline", "active": "none", "ep": -1, "best": "none", "start": "none",
                        "elig": {"regroup": "ok"}, "act": {},
                        "ctx": {"sees": 1, "spots": 0, "heat": 0.2, "lane": 0, "ready": 1.0},
                    }
                )
            )
        # Seat 1 has 4 maneuver starts in 4.5 s -> maneuver_churn.
        for idx, t_s in enumerate((1.0, 2.5, 4.0, 5.5), 1):
            lines.append(
                _wm_line(
                    {
                        "k": "maneuver", "v": 1, "t": t_s, "phase": "start", "ep": idx, "dec": 10 + idx,
                        "seat": 1, "team": 0, "name": "regroup", "goal": [0, 0, 0], "goal_m": 50.0,
                        "route_n": 1, "target": -1, "ally": 0, "ally_h": 0, "why": "far", "preempts": "none",
                    }
                )
            )
            lines.append(
                _wm_line(
                    {
                        "k": "maneuver", "v": 1, "t": t_s + 0.8, "phase": "end", "ep": idx,
                        "seat": 1, "team": 0, "name": "regroup", "result": "complete", "reason": "joined", "dur": 0.8,
                        "out": {"hp_lost": 0, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0, "heat1": 0, "ally_m0": 50, "ally_m1": 20, "goal_m1": 5, "reached": 1, "sight": 0, "died": 0, "ally_died": 0},
                    }
                )
            )
        # Friendly fire multi-tick beam burst by seat 1 onto seat 0 (should coalesce into one stretch).
        lines.append(
            "LogTemp: Display: CanyonBattle hit | t 5.0000 | seat 1 | victim 0 | mount 0 | ER PPC | region Left Torso | armor 6.0000 | structure 0.0000 | friendly 1 | killed 0"
        )
        lines.append(
            "LogTemp: Display: CanyonBattle hit | t 5.1000 | seat 1 | victim 0 | mount 0 | ER PPC | region Left Torso | armor 4.0000 | structure 0.0000 | friendly 1 | killed 0"
        )
        lines.append("LogTemp: Display: CanyonBattle complete | Draw | seed 99 | alive 2:2 | t 18.00 | releases 1 | airborne 0")

        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("stretches.log"), recs)
        by_kind = {(st["seat"], st["kind"]): st for st in acc["surprising_stretches"]}

        self.assertIn((0, "unsupported_hover"), by_kind)
        self.assertIn((0, "looping_or_pacing"), by_kind)
        self.assertIn((0, "prolonged_no_contact"), by_kind)
        self.assertIn((0, "teammate_separation"), by_kind)
        self.assertIn((1, "maneuver_churn"), by_kind)
        self.assertIn((1, "friendly_fire"), by_kind)
        self.assertIn("10.00 damage across 2 hit ticks", by_kind[(1, "friendly_fire")]["summary"])
        self.assertEqual(sum(1 for st in acc["surprising_stretches"] if st["kind"] == "friendly_fire"), 1)
        self.assertIn((2, "direct_sight_no_fire"), by_kind)
        self.assertIn("lane=0", by_kind[(2, "direct_sight_no_fire")]["summary"])

    def test_malformed_wingmate_and_native_parser_coexistence(self):
        valid_wm = _wm_line({"k": "end", "v": 1, "t": 5.0, "reason": "finish", "winner": -1, "alive": [2, 2], "decisions": 0, "episodes": 0, "dealt_hook": 0, "trunc": 0})
        # Additive CanyonWingmate lines must not break canyon_native_match.parse.
        self.assertIsNone(native.parse(valid_wm, 1))
        self.assertIsNone(wm_account.parse_line("LogInit: Command Line: -CanyonWingmateTeam=0", 2))

        for bad in (
            "LogTemp: Display: CanyonWingmate not-json",
            "LogTemp: Display: CanyonWingmate {bad",
            "LogTemp: Display: CanyonWingmate []",
            'LogTemp: Display: CanyonWingmate {"k":"unknown","v":1,"t":0}',
            'LogTemp: Display: CanyonWingmate {"k":"end","v":99,"t":0}',
            'LogTemp: Display: CanyonWingmate {"k":"end","v":1}',
        ):
            with self.assertRaisesRegex(ValueError, "Line 9"):
                wm_account.parse_line(bad, 9)

    def test_cli_single_match_gzip_json_seat_filter_and_incomplete_log(self):
        lines = _sample_2v2_wingmate_log(dealt_hook=1, include_events=True)
        with tempfile.TemporaryDirectory() as tmp:
            gz_path = Path(tmp) / "match.log.gz"
            out_path = Path(tmp) / "account.md"
            gz_path.write_bytes(gzip.compress(("\n".join(lines) + "\n").encode("utf-8")))

            res_json = subprocess.run(
                [sys.executable, str(TOOL_PATH), str(gz_path), "--json", "--seat", "1"],
                check=True,
                capture_output=True,
                text=True,
            )
            parsed = json.loads(res_json.stdout)
            self.assertEqual([s["seat"] for s in parsed["seats"]], [1])
            self.assertTrue(all(st["seat"] == 1 for st in parsed["surprising_stretches"]))
            self.assertTrue(parsed["coverage"]["wingmate_dealt_hook"])

            subprocess.run(
                [sys.executable, str(TOOL_PATH), str(gz_path), "-o", str(out_path)],
                check=True,
                capture_output=True,
                text=True,
            )
            md = out_path.read_text(encoding="utf-8")
            self.assertIn("match.log.gz", md)
            self.assertIn("Seat 1", md)

            # Incomplete match (missing CanyonBattle complete) reports honestly without inventing a winner.
            inc_path = Path(tmp) / "incomplete.log"
            inc_path.write_text("\n".join(lines[:-2]) + "\n", encoding="utf-8")
            res_inc = subprocess.run(
                [sys.executable, str(TOOL_PATH), str(inc_path), "--json"],
                check=True,
                capture_output=True,
                text=True,
            )
            inc_data = json.loads(res_inc.stdout)
            self.assertFalse(inc_data["match"]["complete"])
            self.assertIsNone(inc_data["match"]["winner"])
            self.assertTrue(any("CanyonBattle complete" in note for note in inc_data["coverage"]["missing_data"]))

    def test_schema_entry_by_entry_ep_minus1_ticks_count_integrity_and_no_double_counting(self):
        lines = _sample_2v2_wingmate_log(dealt_hook=1, include_events=True)
        # Add baseline post-motor tick (ep=-1, motor="baseline" & "recovery") for seat 2, plus a boundary fire at exact t=6.0s.
        insert_at = len(lines) - 2
        lines[insert_at:insert_at] = [
            _wm_line(
                {
                    "k": "tick",
                    "v": 1,
                    "t": 3.0,
                    "ep": -1,
                    "seat": 2,
                    "name": "none",
                    "motor": "baseline",
                    "goal_m": -1,
                    "ally_m": 240.0,
                    "heat": 0.16,
                    "tgt_seen": 0,
                    "cmd": {"drive": 0.6, "steer": -0.1, "jets": 0, "twisting": 0, "trig": 0, "taps": 0},
                }
            ),
            # Fire exactly on the boundary between ep 1 (2.0..6.0) and ep 2 (7.0..11.0) or adjacent spans.
            "LogTemp: Display: CanyonBattle fire | t 6.0000 | seat 1 | mount 0 | PPC | count 1 | airborne 0",
        ]
        # Force an end.decisions count mismatch (4 declared vs 3 actually in log: ids 0, 1, 3) -> verified by coverage notice.
        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("parity.log"), recs)

        by_seat = {s["seat"]: s for s in acc["seats"]}
        # Every ctx entry from CanyonWingmate.h decoded cleanly for seat 1 ep 1 (after opening + baseline spans).
        ctx1 = by_seat[1]["episodes"][2]["known_context"]
        self.assertEqual(ctx1["hull_range"], [1.0, 1.0])
        self.assertEqual(ctx1["hp_range"], [1.0, 1.0])
        self.assertEqual(ctx1["ctx_speed_mps_range"], [11.0, 11.0])
        self.assertEqual(ctx1["eff_range_m"], 540.0)
        self.assertEqual(ctx1["target_age_s_range"], [0.1, 0.1])
        self.assertEqual(ctx1["nearby_allies_max"], 1)
        self.assertEqual(ctx1["ally_drop3_max"], 0.02)
        self.assertTrue(ctx1["ally_alive_during"])

        # Baseline seat 2 attaches ep=-1 post-motor tick without overlapping its opening pre-eval span.
        s2_ep = by_seat[2]["episodes"][1]
        self.assertEqual(s2_ep["command"]["level"], "motor_command")
        self.assertEqual(s2_ep["command"]["motor_modes"], {"baseline": 1})
        self.assertEqual(s2_ep["command"]["mean_drive"], 0.6)
        self.assertNotIn("goal_end_m", s2_ep["command"])

        # Verify zero overlaps across every seat's episodes and full release additivity.
        for s in acc["seats"]:
            eps = s["episodes"]
            for a, b in zip(eps, eps[1:]):
                self.assertLessEqual(a["t_end"], b["t_start"] + 1e-6)
            self.assertEqual(sum(e["outcome"]["weapon_releases"] for e in eps), s["totals"]["weapon_releases"])

        # Count-mismatch integrity check catches end.decisions=4 vs 3 parsed decisions.
        self.assertTrue(any("end.decisions=4" in m and "vs 3 parsed" in m for m in acc["coverage"]["missing_data"]))

        # Verify zero double-counting of combat releases across consecutive baseline episodes on exact boundary ticks.
        adj_lines = [
            "LogTemp: Display: CanyonBattle started | 2v2 | seed 11 | seconds 6 | spectator 1",
            "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 2 | TBR | bot",
            "LogTemp: Display: CanyonBattle event recording | enabled 1",
            "LogTemp: Display: CanyonPilot | t 0.0 | seat 0 | move +0.80 strafe +0.00 twist +0.00 jet -1.00 | target 0 aim 0 fire 1 | intent -1 selected -1 | sees 0 spots 0 | heat 0% fuel 100% | jets policy 0 assist 0 peeks 0 | search off | selected sight 0 | nav -1",
            "LogTemp: Display: CanyonPilot | t 2.0 | seat 0 | move -0.50 strafe +0.00 twist +0.00 jet -1.00 | target 0 aim 0 fire 1 | intent 2 selected 2 | sees 1 spots 0 | heat 10% fuel 100% | jets policy 0 assist 0 peeks 0 | search off | selected sight 1 | nav 2",
            "LogTemp: Display: CanyonBattle fire | t 2.0000 | seat 0 | mount 0 | PPC | count 1 | airborne 0",
            "LogTemp: Display: CanyonBattle hit | t 2.0000 | seat 0 | victim 2 | mount 0 | PPC | region Center Torso | armor 10.0000 | structure 0.0000 | friendly 0 | killed 0",
            "LogTemp: Display: CanyonBattle complete | Draw | seed 11 | alive 1:1 | t 4.00 | releases 1 | airborne 0",
        ]
        adj_recs = [r for i, s in enumerate(adj_lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        adj_acc = wm_account.build_account(Path("adj.log"), adj_recs)
        s0 = adj_acc["seats"][0]
        self.assertEqual(len(s0["episodes"]), 2)
        self.assertEqual(sum(e["outcome"]["weapon_releases"] for e in s0["episodes"]), s0["totals"]["weapon_releases"])
        self.assertEqual(sum(e["outcome"]["enemy_damage_dealt"] for e in s0["episodes"]), s0["totals"]["enemy_damage_dealt"])
        self.assertEqual([e["outcome"]["weapon_releases"] for e in s0["episodes"]], [0, 1])

    def test_cool_cover_no_false_dry_sight_and_tick_act_fallback_with_rejection(self):
        # Log WITHOUT CanyonMovement: actual movement must fall back to tick.act, and cool_cover must not flag direct_sight_no_fire.
        lines = [
            "LogTemp: Display: CanyonBattle recording path | C:/temp/match.log",
            "LogTemp: Display: CanyonBattle started | 2v2 | seed 55 | seconds 12 | spectator 0",
            "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 2 | TBR | bot",
            "LogTemp: Display: CanyonBattle seat 1 | team 0 | class 2 | CTF | bot",
            "LogTemp: Display: CanyonBattle event recording | enabled 1",
            _wm_line(
                {
                    "k": "header", "v": 1, "t": 0, "schema": "canyon-wingmate-trace", "prefix": "CanyonWingmate",
                    "seed": 55, "team_size": 2, "match_s": 12, "mode": "control", "control_teams": [1, 0],
                    "source": "cli+options", "pilots": ["network", "network"], "tactics": [1, 1], "comms": [2, 2],
                    "options": ["regroup", "crossfire", "cool_cover", "withdraw", "trade"],
                    "horizons": [4, 12], "eval_hz": 2, "tick_hz": 1, "late_s": 30,
                    "seats": [
                        {"seat": 0, "team": 0, "ctl": "human", "fit": "TBR", "tons": 75, "jets": 1, "ally": 1},
                        {"seat": 1, "team": 0, "ctl": "wingmate", "fit": "CTF", "tons": 70, "jets": 1, "ally": 0},
                    ],
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 1.0, "phase": "start", "ep": 0, "dec": 0, "seat": 1, "team": 0,
                    "name": "cool_cover", "goal": [0, 0, 0], "goal_m": 12.0, "route_n": 1, "target": 2,
                    "ally": 0, "ally_h": 1, "why": "hot", "preempts": "none", "in_place": 0, "lanes": 0, "choice": 0, "stance": "even",
                }
            ),
            _wm_line(
                {
                    "k": "decision", "v": 1, "t": 1.0, "id": 0, "seat": 1, "team": 0, "ctl": "wingmate",
                    "owner": "wingmate", "active": "cool_cover", "ep": 0, "best": "cool_cover", "start": "cool_cover",
                    "elig": {"cool_cover": "ok", "trade": "ok"}, "act": {"fwd": 0, "str": 0, "twist": 0.8, "fire": 0, "tgt": 0, "aim": 0, "jet": -1},
                    "ctx": {"sees": 1, "spots": 0, "heat": 0.72, "lane": 1, "ready": 1.0, "ally": 0, "ally_h": 1, "ally_alive": 1, "ally_m": 30.0},
                }
            ),
            _wm_line(
                {
                    "k": "tick", "v": 1, "t": 2.0, "ep": 0, "seat": 1, "ctl": "wingmate", "name": "cool_cover",
                    "motor": "maneuver", "over": ["maneuver"], "assist": "", "goal_m": 6.0, "ally_m": 32.0, "heat": 0.62, "tgt_seen": 0,
                    "base": {"drive": -0.5, "steer": 0.0, "jets": 0},
                    "cmd": {"drive": -0.8, "steer": 0.1, "jets": 0, "twisting": 1, "yaw": 60, "pitch": 0, "trig": 0, "taps": 0},
                    "act": {"thr": -0.8, "spd": -6.0, "moved_m": 5.5, "yaw": 10, "jets": 0, "grounded": 1},
                    "rej": "stalled",
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 5.5, "phase": "end", "ep": 0, "seat": 1, "team": 0,
                    "name": "cool_cover", "result": "complete", "reason": "cooled", "dur": 4.5,
                    "out": {"hp_lost": 0, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0.72, "heat1": 0.50,
                            "ally_m0": 30.0, "ally_m1": 34.0, "goal_m1": 5.0, "reached": 1, "sight": 0, "volley": 0, "died": 0, "ally_died": 0},
                }
            ),
            _wm_line(
                {
                    "k": "decision", "v": 1, "t": 5.5, "id": 1, "seat": 1, "team": 0, "ctl": "wingmate",
                    "owner": "baseline", "active": "none", "ep": -1, "best": "trade", "start": "none",
                    "elig": {"cool_cover": "cool", "trade": "ok"}, "act": {"fwd": 0, "str": 0, "twist": 0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1},
                    "ctx": {"sees": 1, "spots": 0, "heat": 0.50, "lane": 1, "ready": 1.0, "ally": 0, "ally_h": 1, "ally_alive": 1, "ally_m": 34.0},
                }
            ),
            _wm_line({"k": "end", "v": 1, "t": 6.0, "reason": "finish", "winner": -1, "alive": [2, 2], "decisions": 2, "episodes": 1, "dealt_hook": 0, "trunc": 0}),
            "LogTemp: Display: CanyonBattle complete | Draw | seed 55 | alive 2:2 | t 6.00 | releases 0 | airborne 0",
        ]
        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("nomove.log"), recs)
        kinds = {st["kind"] for st in acc["surprising_stretches"]}
        self.assertNotIn("direct_sight_no_fire", kinds)
        self.assertIn("walker_rejection", kinds)
        s1_ep = next(s for s in acc["seats"] if s["seat"] == 1)["episodes"][1]
        self.assertEqual(s1_ep["actual_movement"]["source"], "wingmate_tick_act")
        self.assertEqual(s1_ep["actual_movement"]["path_m"], 5.5)
        self.assertEqual(s1_ep["command"]["rejections"], {"stalled": 1})
        self.assertEqual(s1_ep["command"]["over_layers"], {"maneuver": 1})

    def test_authored_cockpit_base_intent_owned_intervals_and_new_optional_fields(self):
        lines = [
            "LogTemp: Display: CanyonBattle started | 2v2 | seed 777 | seconds 120 | spectator 0",
            "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 3 | VTR-DS | bot",
            "LogTemp: Display: CanyonBattle seat 1 | team 0 | class 2 | CTF-3D | bot",
            "LogTemp: Display: CanyonBattle seat 2 | team 1 | class 2 | TBR | bot",
            "LogTemp: Display: CanyonBattle seat 3 | team 1 | class 3 | VTR-DS | bot",
            "LogTemp: Display: CanyonBattle event recording | enabled 1",
            _wm_line(
                {
                    "k": "header", "v": 1, "t": 0, "schema": "canyon-wingmate-trace", "prefix": "CanyonWingmate",
                    "seed": 777, "team_size": 2, "match_s": 120, "mode": "control", "control_teams": [1, 0],
                    "source": "cli", "pilots": ["authored", "network"], "tactics": [1, 1], "comms": [2, 2],
                    "options": ["regroup", "crossfire", "cool_cover", "withdraw", "trade"],
                    "horizons": [4, 12], "eval_hz": 2, "tick_hz": 1, "late_s": 30,
                    "seats": [
                        {"seat": 0, "team": 0, "ctl": "wingmate", "fit": "VTR-DS", "tons": 80, "jets": 1, "ally": 1},
                        {"seat": 1, "team": 0, "ctl": "wingmate", "fit": "CTF-3D", "tons": 70, "jets": 1, "ally": 0},
                        {"seat": 2, "team": 1, "ctl": "baseline", "fit": "TBR", "tons": 75, "jets": 1, "ally": 3},
                        {"seat": 3, "team": 1, "ctl": "baseline", "fit": "VTR-DS", "tons": 80, "jets": 1, "ally": 2},
                    ],
                }
            ),
            # Opening tick before first eval carries authored base_intent on controlled seat 0.
            _wm_line(
                {
                    "k": "tick", "v": 1, "t": 0.1, "ep": -1, "seat": 0, "ctl": "wingmate", "name": "none",
                    "base_intent": "open_ridge", "motor": "baseline", "over": [], "assist": "",
                    "goal_m": -1, "ally_m": 30.0, "heat": 0.0, "tgt_seen": 0, "tgt": -1, "commit": -1, "released": 0,
                    "base": {"drive": 0.8, "steer": 0.0, "jets": 0},
                    "cmd": {"drive": 0.8, "steer": 0.0, "jets": 0, "twisting": 0, "yaw": 0, "pitch": 0, "trig": 0, "taps": 0},
                    "act": {"thr": 0.8, "spd": 8.0, "moved_m": 2.0, "yaw": 0, "jets": 0, "grounded": 1},
                    "rej": "none",
                }
            ),
            # Voice lane report (new k="lane" record).
            _wm_line({"k": "lane", "v": 1, "t": 0.4, "seat": 1, "team": 0, "target": 2, "lane": 1, "lanes": 2, "ready_in": 0.0, "known": 1}),
            # Controlled seat 0 ordinary owned interval with active="none", owner="wingmate", base_intent="open_ridge" then "hold_ridge".
            _wm_line(
                {
                    "k": "decision", "v": 1, "t": 0.5, "id": 0, "seat": 0, "team": 0, "ctl": "wingmate",
                    "owner": "wingmate", "base_intent": "open_ridge", "active": "none", "ep": -1, "best": "none", "start": "none", "motor": "baseline",
                    "elig": {"regroup": "close", "crossfire": "no_ally_target", "cool_cover": "cool", "withdraw": "healthy", "trade": "no_target"},
                    "act": {"fwd": 0.8, "str": 0.0, "twist": 0.0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1},
                    "ctx": {"hull": 1.0, "hp": 1.0, "heat": 0.0, "ready": 1.0, "ready_in": 0.0, "loaded": 3, "fuel": 1.0, "spd": 8.0, "eff_m": 590,
                            "tgt": -1, "nav": 2, "sees": 0, "spots": 1, "tgt_seen": 0, "tgt_m": 320.0, "tgt_age": 0.2, "lane": -1, "threats": 1,
                            "nearby": 1, "exposed": 0, "cover_m": -1, "ally": 1, "ally_h": 0, "ally_alive": 1, "ally_m": 32.0, "ally_hull": 1.0,
                            "ally_drop3": 0.0, "ally_tgt": 2, "ally_tgt_known": 1, "clock_left": 119.5, "own_alive": 2, "enemy_alive": 2,
                            "stance": "early", "ally_lane": 1, "ally_lanes": {"2": 1, "3": 0}},
                }
            ),
            _wm_line(
                {
                    "k": "decision", "v": 1, "t": 2.0, "id": 1, "seat": 0, "team": 0, "ctl": "wingmate",
                    "owner": "wingmate", "base_intent": "hold_ridge", "active": "none", "ep": -1, "best": "trade", "start": "none", "motor": "baseline",
                    "elig": {"regroup": "close", "crossfire": "ok", "cool_cover": "cool", "withdraw": "healthy", "trade": "ok"},
                    "act": {"fwd": 0.1, "str": 0.0, "twist": 0.0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1},
                    "ctx": {"hull": 1.0, "hp": 1.0, "heat": 0.1, "ready": 1.0, "ready_in": 0.0, "loaded": 3, "fuel": 1.0, "spd": 2.0, "eff_m": 590,
                            "tgt": 2, "nav": 2, "sees": 1, "spots": 0, "tgt_seen": 1, "tgt_m": 310.0, "tgt_age": 0.0, "lane": 1, "threats": 2,
                            "nearby": 1, "exposed": 1, "cover_m": -1, "ally": 1, "ally_h": 0, "ally_alive": 1, "ally_m": 35.0, "ally_hull": 1.0,
                            "ally_drop3": 0.0, "ally_tgt": 2, "ally_tgt_known": 1, "clock_left": 118.0, "own_alive": 2, "enemy_alive": 2,
                            "stance": "early", "ally_lane": 1, "ally_lanes": {"2": 1, "3": 0}},
                }
            ),
            # Maneuver episode with support, exposers, ally_lane, ordinary motor tick, and replan/end fields.
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 3.0, "phase": "start", "ep": 0, "dec": 2, "seat": 0, "team": 0,
                    "name": "trade", "goal": [1000, 0, 0], "goal_m": 10.0, "route_n": 1, "target": 2, "ally": 1, "ally_h": 0,
                    "why": "step", "preempts": "none", "in_place": 0, "lanes": 2, "choice": 0, "stance": "early",
                    "shooting": 2, "support": "shares_target", "ally_lane": 1, "exposers": [3], "step_yaw": 15.0, "step_m": 10.0,
                }
            ),
            _wm_line(
                {
                    "k": "decision", "v": 1, "t": 3.0, "id": 2, "seat": 0, "team": 0, "ctl": "wingmate",
                    "owner": "wingmate", "base_intent": "hold_ridge", "active": "trade", "ep": 0, "best": "trade", "start": "trade", "motor": "ordinary",
                    "elig": {"regroup": "close", "crossfire": "ok", "cool_cover": "cool", "withdraw": "healthy", "trade": "ok"},
                    "act": {"fwd": 0.0, "str": 0.0, "twist": 0.0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1},
                    "ctx": {"hull": 1.0, "hp": 1.0, "heat": 0.15, "ready": 1.0, "ready_in": 0.0, "loaded": 3, "fuel": 1.0, "spd": 0.0, "eff_m": 590,
                            "tgt": 2, "nav": 2, "sees": 1, "spots": 0, "tgt_seen": 1, "tgt_m": 300.0, "tgt_age": 0.0, "lane": 1, "threats": 2,
                            "nearby": 1, "exposed": 1, "cover_m": -1, "ally": 1, "ally_h": 0, "ally_alive": 1, "ally_m": 35.0, "ally_hull": 1.0,
                            "ally_drop3": 0.0, "ally_tgt": 2, "ally_tgt_known": 1, "clock_left": 117.0, "own_alive": 2, "enemy_alive": 2,
                            "stance": "early", "ally_lane": 1, "ally_lanes": {"2": 1, "3": 0}},
                }
            ),
            _wm_line(
                {
                    "k": "tick", "v": 1, "t": 3.5, "ep": 0, "seat": 0, "ctl": "wingmate", "name": "trade",
                    "base_intent": "hold_ridge", "motor": "ordinary", "over": [], "assist": "",
                    "goal_m": 4.0, "ally_m": 35.0, "heat": 0.15, "tgt_seen": 1, "tgt": 2, "commit": 2, "released": 1,
                    "base": {"drive": 0.0, "steer": 0.2, "jets": 0},
                    "cmd": {"drive": 0.0, "steer": 0.2, "jets": 0, "twisting": 0, "yaw": 10, "pitch": 0, "trig": 0, "taps": 0},
                    "act": {"thr": 0.0, "spd": 0.0, "moved_m": 4.5, "yaw": 10, "jets": 0, "grounded": 1},
                    "rej": "none",
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 4.5, "phase": "end", "ep": 0, "seat": 0, "team": 0,
                    "name": "trade", "result": "abort", "reason": "no_shot", "dur": 1.5,
                    "out": {"hp_lost": 10, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0.15, "heat1": 0.10,
                            "ally_m0": 35.0, "ally_m1": 36.0, "goal_m1": 4.0, "reached": 1, "sight": 1, "volley": 0, "died": 0, "ally_died": 0,
                            "motor_s": 0.8, "released_s": 0.7, "volley_t": -1, "opp_t": 0.4, "window": 1.05, "turn_s": 0.3, "charge_s": 0.0,
                            "switches": 0, "shooting": 2, "support": "shares_target", "ally_lane": 1, "no_support": 0, "open_evals": 0, "replans": 0},
                }
            ),
            # cool_cover with phase="replan" and abort cover_open.
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 5.0, "phase": "start", "ep": 1, "dec": 3, "seat": 0, "team": 0,
                    "name": "cool_cover", "goal": [0, 500, 0], "goal_m": 12.0, "route_n": 1, "target": -1, "ally": 1, "ally_h": 0,
                    "why": "hot", "preempts": "none", "in_place": 0, "lanes": 0, "choice": -1, "stance": "early",
                    "shooting": -1, "support": "", "ally_lane": -1, "exposers": [], "step_yaw": 0, "step_m": 0,
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 6.0, "phase": "replan", "ep": 1, "seat": 0, "team": 0,
                    "name": "cool_cover", "reason": "cover_open", "replans": 1, "goal": [0, 900, 0], "goal_m": 9.0,
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 7.0, "phase": "end", "ep": 1, "seat": 0, "team": 0,
                    "name": "cool_cover", "result": "abort", "reason": "cover_open", "dur": 2.0,
                    "out": {"hp_lost": 0, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0.72, "heat1": 0.65,
                            "ally_m0": 36.0, "ally_m1": 38.0, "goal_m1": 5.0, "reached": 0, "sight": 0, "volley": 0, "died": 0, "ally_died": 0,
                            "motor_s": 2.0, "released_s": 0.0, "volley_t": -1, "opp_t": -1, "window": -1, "turn_s": -1, "charge_s": -1,
                            "switches": 0, "shooting": -1, "support": "", "ally_lane": -1, "no_support": 0, "open_evals": 2, "replans": 1},
                }
            ),
            # Baseline opponent seat 2 with empty base_intent stays baseline_control.
            _wm_line(
                {
                    "k": "decision", "v": 1, "t": 1.0, "id": 3, "seat": 2, "team": 1, "ctl": "baseline",
                    "owner": "baseline", "base_intent": "", "active": "none", "ep": -1, "best": "none", "start": "none", "motor": "baseline",
                    "elig": {"trade": "no_target"}, "act": {"fwd": 0.5, "str": 0.0, "twist": 0.0, "fire": 1, "tgt": 0, "aim": 0, "jet": -1},
                    "ctx": {"hull": 1.0, "hp": 1.0, "heat": 0.0, "ready": 1.0, "ready_in": 0.0, "loaded": 3, "fuel": 1.0, "spd": 6.0, "eff_m": 600,
                            "tgt": -1, "nav": 0, "sees": 0, "spots": 0, "tgt_seen": 0, "tgt_m": 320.0, "tgt_age": 1.0, "lane": -1, "threats": 0,
                            "nearby": 1, "exposed": 0, "cover_m": -1, "ally": 3, "ally_h": 0, "ally_alive": 1, "ally_m": 40.0, "ally_hull": 1.0,
                            "ally_drop3": 0.0, "ally_tgt": -1, "ally_tgt_known": 0, "clock_left": 119.0, "own_alive": 2, "enemy_alive": 2,
                            "stance": "early", "ally_lane": -1, "ally_lanes": {"0": -1, "1": -1}},
                }
            ),
            _wm_line({"k": "end", "v": 1, "t": 8.0, "reason": "finish", "winner": -1, "alive": [2, 2], "decisions": 4, "episodes": 2, "dealt_hook": 0, "trunc": 4}),
            "LogTemp: Display: CanyonBattle complete | Draw | seed 777 | alive 2:2 | t 8.00 | releases 0 | airborne 0",
        ]

        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("authored.log"), recs)
        by_seat = {s["seat"]: s for s in acc["seats"]}

        s0_eps = by_seat[0]["episodes"]
        # Opening pre-eval tick + open_ridge + hold_ridge + trade(ep 0) + gap + cool_cover(ep 1) + tail gap.
        self.assertEqual(s0_eps[0]["owner"], "wingmate")
        self.assertEqual(s0_eps[0]["intent"], "open_ridge")
        self.assertEqual(s0_eps[1]["owner"], "wingmate")
        self.assertEqual(s0_eps[1]["intent"], "open_ridge")
        self.assertEqual(s0_eps[1]["base_intent"], "open_ridge")
        self.assertEqual(s0_eps[1]["known_context"]["ally_lane_range"], [1, 1])
        self.assertEqual(s0_eps[1]["known_context"]["clock_left_s"], {"start": 119.5, "end": 119.5})
        self.assertEqual(s0_eps[1]["known_context"]["stances"], ["early"])
        self.assertEqual(s0_eps[2]["owner"], "wingmate")
        self.assertEqual(s0_eps[2]["intent"], "hold_ridge")
        self.assertIn("best eligible=trade", s0_eps[2]["start_reason"])

        ep_trade = next(e for e in s0_eps if e["ep_id"] == 0)
        self.assertEqual(ep_trade["known_context"]["support"], "shares_target")
        self.assertEqual(ep_trade["known_context"]["exposers"], [3])
        self.assertEqual(ep_trade["known_context"]["start_ally_lane"], 1)
        self.assertEqual(ep_trade["command"]["motor_modes"], {"ordinary": 1})
        self.assertEqual(ep_trade["command"]["released_ticks"], 1)
        self.assertEqual(ep_trade["outcome"]["maneuver_out"]["released_s"], 0.7)
        self.assertIsNone(ep_trade["outcome"]["maneuver_out"]["volley_t"])

        ep_cool = next(e for e in s0_eps if e["ep_id"] == 1)
        self.assertEqual(len(ep_cool["outcome"]["replans"]), 1)
        self.assertEqual(ep_cool["outcome"]["replans"][0]["reason"], "cover_open")
        self.assertIsNone(ep_cool["outcome"]["maneuver_out"]["ally_lane"])

        # Seat 2 (baseline with empty base_intent) stays baseline_control and notes ally_lane_status.
        s2_span = by_seat[2]["episodes"][1]
        self.assertEqual(s2_span["owner"], "baseline")
        self.assertEqual(s2_span["intent"], "baseline_control")
        self.assertIsNone(s2_span["base_intent"])
        self.assertEqual(s2_span["known_context"]["ally_lane_status"], "no_legal_report")

        # Lane record was parsed cleanly for seat 1.
        self.assertEqual(by_seat[1]["totals"]["wingmate_records"], 1)

        # Stretches reflect new abort reasons with evidence, and ordinary motor does not false-flag motor_override.
        stretch_summaries = {(st["seat"], st["kind"]): st["summary"] for st in acc["surprising_stretches"]}
        self.assertNotIn((0, "motor_override"), stretch_summaries)
        aborts = [st["summary"] for st in acc["surprising_stretches"] if st["kind"] == "maneuver_abort"]
        self.assertTrue(any("no_shot" in s and "window 1.05s" in s for s in aborts))
        self.assertTrue(any("cover_open" in s and "replans 1" in s for s in aborts))

        md = wm_account.render_markdown(acc)
        self.assertIn("`open_ridge`", md)
        self.assertIn("`hold_ridge`", md)
        self.assertIn("support shares_target (exposers [3])", md)
        self.assertIn("motor 0.8s / released 0.7s", md)
        self.assertIn("1 replan(s)", md)
        self.assertIn("clock 120→120 s (early)", md)

    def test_tick_fire_gate_late_hold_and_historical_omission(self):
        # 1. Final schema: tick.fire gunnery gate + late_hold role/anchor, WITHOUT inferring shots from commands.
        lines = [
            "LogTemp: Display: CanyonBattle started | 2v2 | seed 888 | seconds 180 | spectator 0",
            "LogTemp: Display: CanyonBattle seat 0 | team 0 | class 3 | VTR-DS | bot",
            "LogTemp: Display: CanyonBattle seat 1 | team 0 | class 2 | CTF-3D | bot",
            "LogTemp: Display: CanyonBattle seat 2 | team 1 | class 2 | TBR | bot",
            "LogTemp: Display: CanyonBattle event recording | enabled 1",
            _wm_line(
                {
                    "k": "header", "v": 1, "t": 0, "schema": "canyon-wingmate-trace", "prefix": "CanyonWingmate",
                    "seed": 888, "team_size": 2, "match_s": 180, "mode": "control", "control_teams": [1, 0],
                    "source": "cli", "pilots": ["network", "network"], "tactics": [1, 1], "comms": [2, 2],
                    "options": ["regroup", "crossfire", "cool_cover", "withdraw", "trade", "late_hold"],
                    "horizons": [4, 12], "eval_hz": 2, "tick_hz": 1, "late_s": 30,
                    "seats": [
                        {"seat": 0, "team": 0, "ctl": "wingmate", "fit": "VTR-DS", "tons": 80, "jets": 1, "ally": 1},
                        {"seat": 1, "team": 0, "ctl": "wingmate", "fit": "CTF-3D", "tons": 70, "jets": 1, "ally": 0},
                        {"seat": 2, "team": 1, "ctl": "baseline", "fit": "TBR", "tons": 75, "jets": 1, "ally": -1},
                    ],
                }
            ),
            # Trade episode on seat 0 with tick.fire showing aim/ally rejections, PPC wait, fallback target, charged release cmd, and pre/post lane/budget masks — yet 0 CanyonBattle fire events!
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 1.0, "phase": "start", "ep": 0, "dec": 0, "seat": 0, "team": 0,
                    "name": "trade", "goal": [0, 0, 0], "goal_m": 0.0, "route_n": 1, "target": 2, "ally": 1, "ally_h": 0,
                    "why": "in_place", "preempts": "none", "in_place": 1, "lanes": 2, "choice": 0, "stance": "lead",
                    "shooting": 2, "support": "", "ally_lane": 1, "exposers": [], "step_yaw": 0, "step_m": 0,
                    "brake": 1, "ally_moving": 0,
                }
            ),
            _wm_line(
                {
                    "k": "tick", "v": 1, "t": 1.5, "ep": 0, "seat": 0, "ctl": "wingmate", "name": "trade",
                    "base_intent": "work_firing_lane", "motor": "maneuver", "over": ["maneuver"], "assist": "",
                    "goal_m": 0.0, "ally_m": 30.0, "heat": 0.1, "tgt_seen": 1, "tgt": 2, "commit": 2, "released": 0,
                    "base": {"drive": 0, "steer": 0, "jets": 0},
                    "cmd": {"drive": 0, "steer": 0, "jets": 0, "twisting": 0, "yaw": 0, "pitch": 0, "trig": 0, "taps": 0},
                    "act": {"thr": 0, "spd": 0, "moved_m": 0, "yaw": 0, "jets": 0, "grounded": 1},
                    "fire": {
                        "gate": "checked_mounts", "request": 2, "target": 3, "fallback": 1,
                        "arm_error_deg": 2.4, "torso_error_deg": 1.9, "tolerance_deg": 0.34,
                        "aim_blocked_mounts": 320, "ally_blocked_mounts": 4, "waiting_for_ppc": 1,
                        "release_charged": 2, "before_lane": 48, "after_lane": 32, "after_budget": 16,
                    },
                    "rej": "none",
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 3.0, "phase": "end", "ep": 0, "seat": 0, "team": 0,
                    "name": "trade", "result": "abort", "reason": "no_shot", "dur": 2.0,
                    "out": {"hp_lost": 0, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0.1, "heat1": 0.1,
                            "ally_m0": 30.0, "ally_m1": 30.0, "goal_m1": 0.0, "reached": 1, "sight": 1, "volley": 0,
                            "died": 0, "ally_died": 0, "role": "", "anchor": -1},
                }
            ),
            # late_hold maneuvers on seat 0 (anchor) and seat 1 (returner anchored to seat 0).
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 125.0, "phase": "start", "ep": 1, "dec": 1, "seat": 0, "team": 0,
                    "name": "late_hold", "goal": [0, 0, 0], "goal_m": 0.0, "route_n": 1, "target": -1, "ally": 1, "ally_h": 0,
                    "why": "late_lead_anchor", "preempts": "none", "in_place": 1, "lanes": 0, "choice": -1, "stance": "lead",
                    "role": "anchor", "anchor": 0, "clock_left": 55.0, "own_alive": 2, "enemy_alive": 1, "quiet_s": 8.5, "ally_hull": 0.9,
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 125.0, "phase": "start", "ep": 2, "dec": 2, "seat": 1, "team": 0,
                    "name": "late_hold", "goal": [3000, 0, 0], "goal_m": 28.0, "route_n": 2, "target": -1, "ally": 0, "ally_h": 0,
                    "why": "late_lead_return", "preempts": "none", "in_place": 0, "lanes": 0, "choice": -1, "stance": "lead",
                    "role": "returner", "anchor": 0, "clock_left": 55.0, "own_alive": 2, "enemy_alive": 1, "quiet_s": 8.5, "ally_hull": 0.65,
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 131.0, "phase": "end", "ep": 1, "seat": 0, "team": 0,
                    "name": "late_hold", "result": "complete", "reason": "contact", "dur": 6.0,
                    "out": {"hp_lost": 0, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0.0, "heat1": 0.0,
                            "ally_m0": 58.0, "ally_m1": 30.0, "goal_m1": 0.0, "reached": 1, "sight": 0, "volley": 0,
                            "died": 0, "ally_died": 0, "role": "anchor", "anchor": 0},
                }
            ),
            _wm_line(
                {
                    "k": "maneuver", "v": 1, "t": 131.0, "phase": "end", "ep": 2, "seat": 1, "team": 0,
                    "name": "late_hold", "result": "complete", "reason": "partner_contact", "dur": 6.0,
                    "out": {"hp_lost": 0, "ally_hp_lost": 0, "enemy_hp_lost": 0, "dealt": 0, "heat0": 0.0, "heat1": 0.0,
                            "ally_m0": 58.0, "ally_m1": 30.0, "goal_m1": 2.0, "reached": 1, "sight": 0, "volley": 0,
                            "died": 0, "ally_died": 0, "role": "returner", "anchor": 0},
                }
            ),
            _wm_line({"k": "end", "v": 1, "t": 132.0, "reason": "finish", "winner": 0, "alive": [2, 1], "decisions": 0, "episodes": 3, "dealt_hook": 0, "trunc": 0}),
            "LogTemp: Display: CanyonBattle complete | Team A wins | seed 888 | alive 2:1 | t 132.00 | releases 0 | airborne 0",
        ]
        recs = [r for i, s in enumerate(lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        acc = wm_account.build_account(Path("final.log"), recs)
        self.assertTrue(acc["coverage"]["wingmate_fire_gate"])
        self.assertFalse(any("tick.fire" in m for m in acc["coverage"]["missing_data"]))

        by_seat = {s["seat"]: s for s in acc["seats"]}
        ep0 = next(e for e in by_seat[0]["episodes"] if e["ep_id"] == 0)
        fg = ep0["command"]["fire_gate"]
        self.assertEqual(fg["gates"], {"checked_mounts": 1})
        self.assertEqual(fg["requested_targets"], [2])
        self.assertEqual(fg["targets"], [3])
        self.assertEqual(fg["fallback_ticks"], 1)
        self.assertEqual(fg["aim_blocked_mounts_mask"], 320)
        self.assertEqual(fg["ally_blocked_mounts_mask"], 4)
        self.assertEqual(fg["waiting_for_ppc_ticks"], 1)
        self.assertEqual(fg["release_charged_mask"], 2)
        self.assertEqual((fg["before_lane_mask"], fg["after_lane_mask"], fg["after_budget_mask"]), (48, 32, 16))
        # Must NOT infer a shot/weapon release from tick.fire commands when no CanyonBattle fire occurred.
        self.assertEqual(ep0["outcome"]["weapon_releases"], 0)
        self.assertIsNone(ep0["outcome"]["maneuver_out"]["anchor"])

        ep1 = next(e for e in by_seat[0]["episodes"] if e["ep_id"] == 1)
        ep2 = next(e for e in by_seat[1]["episodes"] if e["ep_id"] == 2)
        self.assertEqual(ep1["known_context"]["role"], "anchor")
        self.assertEqual(ep1["known_context"]["anchor_seat"], 0)
        self.assertEqual(ep1["known_context"]["quiet_s"], 8.5)
        self.assertEqual(ep2["known_context"]["role"], "returner")
        self.assertEqual(ep2["known_context"]["anchor_seat"], 0)

        md = wm_account.render_markdown(acc)
        self.assertIn("fire_gate=yes", md)
        self.assertIn("fire_gate[checked_mounts:1; req [2]→tgt [3] fallback:1t; aim_rej m320(1t); ally_rej m4(1t); ppc_wait(1t); charged_rel_cmd m2(1t); grp 48/32/16]", md)
        self.assertIn("role anchor (anchor seat 0) quiet 8.5 s", md)
        self.assertIn("role returner (anchor seat 0) quiet 8.5 s", md)

        # 2. Historical log omitting tick.fire reports omission honestly and omits command.fire_gate.
        hist_lines = _sample_2v2_wingmate_log(dealt_hook=1, include_events=True)
        hist_recs = [r for i, s in enumerate(hist_lines, 1) if (r := wm_account.parse_line(s, i)) is not None]
        hist_acc = wm_account.build_account(Path("hist.log"), hist_recs)
        self.assertFalse(hist_acc["coverage"]["wingmate_fire_gate"])
        self.assertTrue(any("tick.fire" in m for m in hist_acc["coverage"]["missing_data"]))
        for s in hist_acc["seats"]:
            for e in s["episodes"]:
                self.assertNotIn("fire_gate", e["command"])
        self.assertIn("fire_gate=omitted", wm_account.render_markdown(hist_acc))


if __name__ == "__main__":
    unittest.main()
