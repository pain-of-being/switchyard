"""Focused unit tests for tools/mech-ai/canyon_peek_experiment.py."""

from __future__ import annotations

import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest

TOOLS_DIR = Path(__file__).resolve().parents[1] / "tools" / "mech-ai"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

try:
    import canyon_peek_experiment as cpe
except ModuleNotFoundError as exc:
    if exc.name in {"numpy", "sklearn"}:
        raise unittest.SkipTest("Canyon training extras are required for the offline model tests") from exc
    raise


def _cw(payload: dict) -> str:
    return f"[2026.11.26-18.00.00:000][  1]LogTemp: Display: CanyonWingmate {json.dumps(payload, separators=(',', ':'))}\n"


def _write_synthetic_log(
    path: Path,
    seed: int,
    side: int,
    *,
    ridge_dealt: float = 35.0,
    ridge_hp_lost: float = 0.0,
    ridge_reason: str = "back_in_cover",
    ridge_result: str = "complete",
    ridge_emitted: bool = True,
    h4_dealt: float = 35.0,
    h4_hp_lost: float = 5.0,
) -> None:
    wm_team = side
    ctrl_teams = [1, 0] if wm_team == 0 else [0, 1]
    seat, ally = (0, 1) if wm_team == 0 else (2, 3)
    enemy, enemy2 = (2, 3) if wm_team == 0 else (0, 1)

    lines = [
        _cw({
            "k": "header", "v": 1, "t": 0, "schema": "canyon-wingmate-trace", "prefix": "CanyonWingmate",
            "seed": seed, "team_size": 2, "match_s": 90, "mode": "control", "control_teams": ctrl_teams,
            "seats": [
                {"seat": 0, "team": 0, "ctl": "wingmate" if wm_team == 0 else "baseline", "fit": "VTR-DS 2xPPC + Gauss", "tons": 80, "jets": 1, "ally": 1},
                {"seat": 1, "team": 0, "ctl": "wingmate" if wm_team == 0 else "baseline", "fit": "CTF-3D Gauss + 2xERPPC", "tons": 70, "jets": 1, "ally": 0},
                {"seat": 2, "team": 1, "ctl": "wingmate" if wm_team == 1 else "baseline", "fit": "TBR Gauss + 2xcERPPC", "tons": 75, "jets": 1, "ally": 3},
                {"seat": 3, "team": 1, "ctl": "wingmate" if wm_team == 1 else "baseline", "fit": "VTR-DS 2xPPC + Gauss", "tons": 80, "jets": 1, "ally": 2},
            ],
        })
    ]
    ctx = {
        "hull": 0.9, "hp": 0.85, "heat": 0.15, "ready": 1.0, "ready_in": 0.0, "loaded": 3,
        "fuel": 1.0, "spd": 2.0, "eff_m": 600, "tgt": enemy, "nav": enemy, "sees": 1, "spots": 0,
        "tgt_seen": 1, "tgt_m": 320.0, "tgt_age": 0.1, "lane": 1, "threats": 1, "nearby": 1,
        "exposed": 1, "ally": ally, "ally_alive": 1, "ally_m": 45.0, "ally_hull": 0.95,
        "ally_drop3": 0.0, "ally_tgt_known": 1, "clock_left": 80.0, "own_alive": 2,
        "enemy_alive": 2, "stance": "early", "ally_lane": 1, "quiet_s": 0.0,
    }

    # Ep 0: open_trade preempted by ridge_volley
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 10.0, "phase": "start", "ep": 0, "dec": 1, "seat": seat, "team": wm_team, "name": "trade", "goal": [0, 0, 0], "goal_m": 0.0, "target": enemy, "ally": ally, "why": "in_place", "preempts": "none", "in_place": 1, "lanes": 3, "brake": 1, "ally_moving": 0, "exposers": [enemy2]}))
    lines.append(_cw({"k": "decision", "v": 1, "t": 10.0, "id": 1, "seat": seat, "team": wm_team, "ctl": "wingmate", "base_intent": "work_firing_lane", "active": "trade", "ep": 0, "best": "trade", "start": "trade", "elig": {"cool_cover": "cool", "ridge_volley": "no_ridge", "trade": "ok", "late_hold": "early"}, "ctx": ctx}))
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 11.5, "phase": "end", "ep": 0, "seat": seat, "team": wm_team, "name": "trade", "result": "abort", "reason": "preempt:ridge_volley", "dur": 1.5, "out": {"hp_lost": 10.0, "ally_hp_lost": 0.0, "enemy_hp_lost": 0.0, "dealt": 0.0, "heat0": 0.15, "heat1": 0.12, "ally_m0": 45.0, "ally_m1": 47.0, "volley": 0, "died": 0, "ally_died": 0}}))

    # Ep 1: verified_ridge
    r_ctx = dict(ctx, exposed=0, sees=0, tgt_seen=0, lane=-1)
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 11.5, "phase": "start", "ep": 1, "dec": 2, "seat": seat, "team": wm_team, "name": "ridge_volley", "goal": [0, 0, 0], "goal_m": 4.5, "rise_m": 6.0, "target": enemy, "ally": ally, "why": "covered_salvo", "preempts": "trade", "in_place": 0, "lanes": 0, "brake": 0, "ally_moving": 0, "exposers": []}))
    lines.append(_cw({"k": "decision", "v": 1, "t": 11.5, "id": 2, "seat": seat, "team": wm_team, "ctl": "wingmate", "base_intent": "seek_reported_lane", "active": "ridge_volley", "ep": 1, "best": "ridge_volley", "start": "ridge_volley", "elig": {"cool_cover": "cool", "ridge_volley": "ok", "trade": "ok", "late_hold": "early"}, "ctx": r_ctx}))
    lines.append(f"[2026.11.26-18.00.00:000][  2]LogTemp: Display: CanyonMovement,12.000,{seat},0,0,0,0,0,0,1,1,0,1,0,0,0,0\n")
    lines.append(f"[2026.11.26-18.00.00:000][  3]LogTemp: Display: CanyonMovement,12.500,{seat},0,0,500,0,0,0,0,1,500,0.8,0,0,0,0\n")
    lines.append(f"[2026.11.26-18.00.00:000][  4]LogTemp: Display: CanyonMovement,13.000,{seat},0,0,600,0,0,0,0,1,0,0.7,0,0,0,0\n")
    lines.append(f"[2026.11.26-18.00.00:000][  5]LogTemp: Display: CanyonMovement,13.500,{seat},0,0,0,0,0,0,1,1,0,0.7,0,0,0,0\n")
    lines.append(_cw({"k": "ridge", "v": 1, "t": 12.0, "seat": seat, "ep": 1, "target": enemy, "phase": "charge", "why": "behind_cover"}))
    lines.append(_cw({"k": "ridge", "v": 1, "t": 12.5, "seat": seat, "ep": 1, "target": enemy, "phase": "lift", "why": "charged_and_ready"}))
    if ridge_emitted:
        lines.append(f"[2026.11.26-18.00.00:000][  6]LogTemp: Display: CanyonBattle fire | t 13.0000 | seat {seat} | mount 1 | IS GAUSS | count 1 | airborne 1 | designated {enemy}\n")
        lines.append(f"[2026.11.26-18.00.00:000][  6]LogTemp: Display: CanyonBattle fire | t 13.0000 | seat {seat} | mount 6 | PPC | count 1 | airborne 1 | designated {enemy}\n")
        lines.append(f"[2026.11.26-18.00.00:000][  6]LogTemp: Display: CanyonBattle fire | t 13.0000 | seat {seat} | mount 8 | PPC | count 1 | airborne 1 | designated {enemy}\n")
        lines.append(f"[2026.11.26-18.00.00:000][  7]LogTemp: Display: CanyonBattle hit | t 13.2000 | seat {seat} | victim {enemy} | mount 1 | IS GAUSS | region Hull | armor {ridge_dealt:.4f} | structure 0.0000 | friendly 0 | killed 0\n")
    lines.append(_cw({"k": "ridge", "v": 1, "t": 13.02, "seat": seat, "ep": 1, "target": enemy, "phase": "drop", "why": "volley_emitted" if ridge_emitted else "window_closed"}))
    lines.append(_cw({"k": "ridge", "v": 1, "t": 13.5, "seat": seat, "ep": 1, "target": enemy, "phase": "land", "why": ridge_reason}))
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 13.6, "phase": "end", "ep": 1, "seat": seat, "team": wm_team, "name": "ridge_volley", "result": ridge_result, "reason": ridge_reason, "dur": 2.1, "out": {"hp_lost": ridge_hp_lost, "ally_hp_lost": 5.0, "enemy_hp_lost": ridge_dealt, "dealt": ridge_dealt, "heat0": 0.15, "heat1": 0.35, "ally_m0": 47.0, "ally_m1": 50.0, "volley": int(ridge_emitted), "died": 0, "ally_died": 0}}))

    # Ep 2: hold_cover with intermediate replan phase before terminal match_end
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 88.0, "phase": "start", "ep": 2, "dec": 3, "seat": seat, "team": wm_team, "name": "cool_cover", "goal": [0, 0, 0], "goal_m": 15.0, "target": -1, "ally": ally, "why": "hot", "preempts": "none", "in_place": 0, "lanes": 0, "brake": 0, "ally_moving": 0, "exposers": []}))
    lines.append(_cw({"k": "decision", "v": 1, "t": 88.0, "id": 3, "seat": seat, "team": wm_team, "ctl": "wingmate", "base_intent": "recover_heat", "active": "cool_cover", "ep": 2, "best": "cool_cover", "start": "cool_cover", "elig": {"cool_cover": "ok", "ridge_volley": "no_ridge", "trade": "thermal", "late_hold": "early"}, "ctx": dict(ctx, heat=0.78, ready=0.0)}))
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 89.0, "phase": "replan", "ep": 2, "seat": seat, "team": wm_team, "name": "cool_cover", "reason": "cover_open", "replans": 1, "goal": [100, 0, 0], "goal_m": 12.0}))
    lines.append(_cw({"k": "maneuver", "v": 1, "t": 90.0, "phase": "end", "ep": 2, "seat": seat, "team": wm_team, "name": "cool_cover", "result": "abort", "reason": "match_end", "dur": 2.0, "out": {"hp_lost": 10.0, "ally_hp_lost": 0.0, "enemy_hp_lost": 0.0, "dealt": 0.0, "heat0": 0.78, "heat1": 0.60, "ally_m0": 50.0, "ally_m1": 55.0, "volley": 0, "died": 0, "ally_died": 0}}))

    lines.append(_cw({"k": "outcome", "v": 1, "t": 10.0, "dec": 1, "seat": seat, "trunc": 0, "h4": {"hp_lost": 10.0, "ally_hp_lost": 5.0, "enemy_hp_lost": ridge_dealt, "dealt": ridge_dealt, "died": 0, "ally_died": 0, "enemy_down": 0}, "h12": {"hp_lost": 15.0, "ally_hp_lost": 5.0, "enemy_hp_lost": ridge_dealt, "dealt": ridge_dealt, "died": 0, "ally_died": 0, "enemy_down": 0}}))
    lines.append(_cw({"k": "outcome", "v": 1, "t": 11.5, "dec": 2, "seat": seat, "trunc": 0, "h4": {"hp_lost": h4_hp_lost, "ally_hp_lost": 5.0, "enemy_hp_lost": h4_dealt, "dealt": h4_dealt, "died": 0, "ally_died": 0, "enemy_down": 0}, "h12": {"hp_lost": h4_hp_lost, "ally_hp_lost": 5.0, "enemy_hp_lost": h4_dealt, "dealt": h4_dealt, "died": 0, "ally_died": 0, "enemy_down": 0}}))
    lines.append(_cw({"k": "outcome", "v": 1, "t": 88.0, "dec": 3, "seat": seat, "trunc": 1, "h4": None, "h12": None}))
    lines.append(_cw({"k": "end", "v": 1, "t": 90.0, "reason": "finish", "winner": wm_team, "alive": [2, 1] if wm_team == 0 else [1, 2], "decisions": 3, "episodes": 3, "dealt_hook": 1, "trunc": 1}))
    path.write_text("".join(lines), encoding="utf-8")


class TestCanyonPeekExperiment(unittest.TestCase):
    def test_precommit_features_zero_postcommit_leakage(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p1, p2 = Path(tmp) / "public-panel-1001-0.log", Path(tmp) / "public-panel-1001-0-b.log"
            _write_synthetic_log(p1, 1001, 0, ridge_dealt=35.0, ridge_hp_lost=0.0, h4_dealt=35.0, h4_hp_lost=0.0)
            _write_synthetic_log(p2, 1001, 0, ridge_dealt=0.0, ridge_hp_lost=95.0, ridge_reason="empty_peek", ridge_result="abort", ridge_emitted=False, h4_dealt=0.0, h4_hp_lost=110.0)
            r1, _ = cpe.build_decision_rows(cpe.parse_match_log(p1, "public-panel", 1001, 0), set())
            r2, _ = cpe.build_decision_rows(cpe.parse_match_log(p2, "public-panel", 1001, 0), set())
            for a, b in zip(r1, r2):
                self.assertEqual(a["ctx_features"], b["ctx_features"])
                self.assertEqual(a["plan_features"], b["plan_features"])
            self.assertNotEqual(r1[1]["own_net_hp"], r2[1]["own_net_hp"])

    def test_whole_cycle_exposure_alpha_and_censoring(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "public-panel-2002-0.log"
            _write_synthetic_log(p, 2002, 0)
            rows, _ = cpe.build_decision_rows(cpe.parse_match_log(p, "public-panel", 2002, 0), {2002})
            by_c = {r["choice"]: r for r in rows}
            self.assertEqual(by_c["open_trade"]["censored_preempt"], 1)
            self.assertEqual(by_c["verified_ridge"]["full_alpha_frames"], 1)
            self.assertAlmostEqual(by_c["verified_ridge"]["airborne_s"], 0.5, places=3)
            self.assertEqual(by_c["verified_ridge"]["split"], "holdout")
            self.assertEqual(by_c["hold_cover"]["censored_match_end"], 1)
            self.assertEqual(by_c["hold_cover"]["h4_avail"], 0)

    def test_end_to_end_dedup_disjoint_split_and_csv_preservation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            in_dir, out_dir = Path(tmp) / "in", Path(tmp) / "out"
            in_dir.mkdir()
            for idx, seed in enumerate((101, 102, 103, 104)):
                for side in (0, 1):
                    emit = (idx + side) % 2 == 0
                    _write_synthetic_log(in_dir / f"public-panel-{seed}-{side}.log", seed, side, ridge_emitted=emit, ridge_dealt=35.0 if emit else 0.0, ridge_hp_lost=0.0 if emit else 25.0)
                    _write_synthetic_log(in_dir / f"after-{seed}-{side}.log", seed, side)
                    _write_synthetic_log(in_dir / f"control-public-{seed}-{side}.log", seed, side, ridge_emitted=False)
            _write_synthetic_log(in_dir / "trial-101-0.log", 101, 0)

            rep = cpe.run_pilot_study(in_dir, out_dir, arms=("public-panel", "control-public"), holdout_seeds=(104,))
            self.assertEqual(rep["manifest"]["arm_inventory"]["public-panel"]["logs"], 8)
            self.assertEqual(rep["manifest"]["excluded_series"]["after"], 8)
            self.assertEqual(rep["manifest"]["excluded_series"]["trial"], 1)
            self.assertEqual(rep["split"]["train_seeds"], [101, 102, 103])
            self.assertEqual(rep["split"]["holdout_seeds"], [104])
            self.assertIn("return_predictor", rep["predictors"])
            self.assertIn("ridge_release_predictor", rep["predictors"])

            csv_path = out_dir / "pilot_decisions.csv"
            self.assertTrue((out_dir / "pilot_report.json").exists())
            self.assertTrue(csv_path.exists())
            with csv_path.open() as fh:
                csv_rows = list(csv.DictReader(fh))
            self.assertEqual(len(csv_rows), 48)
            self.assertIn("ctx_exposed_yes", csv_rows[0])
            self.assertIn("censored_preempt", csv_rows[0])
            self.assertEqual({r["split"] for r in csv_rows if r["seed"] == "104"}, {"holdout"})
            self.assertEqual({r["split"] for r in csv_rows if r["seed"] != "104"}, {"train"})

            # Explicit unavailable holdout IDs must fail clearly rather than silently substituting a split
            with self.assertRaises(ValueError):
                cpe.run_pilot_study(in_dir, out_dir, arms=("public-panel",), holdout_seeds=(999999,))

    def test_replan_without_end_is_not_treated_as_terminal_episode(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "public-panel-3003-0.log"
            _write_synthetic_log(p, 3003, 0)
            # Strip the terminal end for ep 2, leaving only start + replan
            kept = [ln for ln in p.read_text().splitlines(keepends=True) if '"ep":2,"seat":0,"team":0,"name":"cool_cover","result":"abort"' not in ln]
            p.write_text("".join(kept), encoding="utf-8")
            m = cpe.parse_match_log(p, "public-panel", 3003, 0)
            self.assertNotIn(2, m["man_ends"])
            rows, _ = cpe.build_decision_rows(m, set())
            self.assertEqual([r["ep"] for r in rows], [0, 1])


if __name__ == "__main__":
    unittest.main()
