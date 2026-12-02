"""Read native engine records without turning a pilot request into a shot or a kill."""

import gzip
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

path = Path(__file__).parents[1] / "tools/mech-ai/canyon_native_match.py"
spec = importlib.util.spec_from_file_location("canyon_native_match", path)
native = importlib.util.module_from_spec(spec)
spec.loader.exec_module(native)


class NativeTraceTests(unittest.TestCase):
    def test_release_records_the_designation_available_at_trigger_time(self):
        text = "LogTemp: Display: CanyonBattle fire | t 4.1000 | seat 2 | mount 1 | ER PPC | count 1 | airborne 0"
        self.assertNotIn("designated", native.parse(text, 1))
        for seat in (-1, 0, 3):
            event = native.parse(text + f" | designated {seat}", 2)
            self.assertEqual(event["designated"], seat)
            self.assertNotIn("victim", event)

    def test_motion_and_measured_release(self):
        motion = native.parse(
            "LogTemp: Display: CanyonMovement,5.000,2,10,20,30,45,0.5,650,0,1", 13
        )
        self.assertEqual(
            (motion["seat"], motion["position_cm"], motion["grounded"]),
            (2, [10, 20, 30], False),
        )
        extended = native.parse(
            "LogTemp: Display: CanyonMovement,5.000,2,10,20,30,45,0.5,650,0,1,-123,0.9,0.05,0", 14
        )
        self.assertFalse(extended["grounded"])
        self.assertEqual(extended["supported_seconds"], .05)
        self.assertEqual(extended["powered_seconds"], 0)
        self.assertNotIn("supported_seconds", motion)
        self.assertNotIn("supported_substep_seconds", extended)
        self.assertNotIn("powered_substep_seconds", motion)
        substeps = native.parse(
            "LogTemp: Display: CanyonMovement,5.000,2,10,20,30,45,0.5,650,0,1,-123,0.9,0,0,0.008333,0.016667", 15
        )
        self.assertFalse(substeps["grounded"])
        self.assertEqual((substeps["supported_seconds"], substeps["powered_seconds"]), (0, 0))
        self.assertEqual((substeps["supported_substep_seconds"], substeps["powered_substep_seconds"]),
                         (.008333, .016667))
        self.assertEqual((substeps["vertical_speed_cm_s"], substeps["fuel"]), (-123, .9))
        with self.assertRaisesRegex(ValueError, "Line 16"):
            native.parse("LogTemp: Display: CanyonMovement,5.000,2,10,20,30,45,0.5,650,0,1,-123,0.9,0,0,0.008333", 16)
        release = native.parse(
            "LogTemp: Display: CanyonBattle airborne release | t 5.20 | seat 2 | height 200.0 cm | ER PPC | count 2 | assisted 1 | jet flight 1",
            17,
        )
        self.assertEqual(
            (
                release["weapon"],
                release["count"],
                release["jet_flight"],
                release["line"],
            ),
            ("ER PPC", 2, True, 17),
        )
        self.assertIsNone(native.parse("LogInit: Command Line: -CanyonPilotLog", 2))

    def test_mutual_yield_has_both_seats_and_measured_end(self):
        lines = self.battle(False)
        lines[5:5] = [
            "LogTemp: Display: CanyonBattle sweep recording | from 0 | to 8 | seats all",
            "LogTemp: Display: CanyonPilot mutual yield no exit | t 2.0 | seats 0,1",
            "LogTemp: Display: CanyonPilot mutual yield | t 2.4 | seat 1 | peer 0 | lane -0.6,0.8",
            "LogTemp: Display: CanyonPilot mutual yield end | t 3.2 | seat 1 | peer 0 | travelled_cm 1081.0 | separation_cm 1720.0",
        ]
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "match.log"
            log.write_text("\n".join(lines))
            rows = list(native.events(log))
            self.assertIn("10.81 m from the starting point", native.account(log, rows))
            for seat in ("0", "1"):
                args = [sys.executable, str(path), str(log), "--jsonl", "--involves", seat,
                        "--kind", "mutual_yield_no_exit", "--kind", "CanyonPilot mutual yield", "--kind", "mutual_yield_end"]
                result = subprocess.run(args, check=True, capture_output=True, text=True)
                events = [json.loads(line) for line in result.stdout.splitlines()]
                self.assertEqual([e["type"] for e in events], ["mutual_yield_no_exit", "mutual_yield", "mutual_yield_end"])
                self.assertEqual(events[1]["lane_xy"], [-0.6, 0.8])
                self.assertEqual(events[2]["separation_cm"], 1720.0)

    def test_incomplete_match_has_no_result(self):
        start = native.parse(
            "LogTemp: Display: CanyonBattle started | 8v8 | seed 57 | seconds 600 | spectator 1",
            3,
        )
        with self.assertRaises(ValueError):
            native.account(Path("test.log"), [start])


    @staticmethod
    def battle(capture=True):
        entries = [
            "CanyonBattle started | 2v2 | seed 57 | seconds 8 | spectator 1",
            "CanyonBattle seat 0 | team 0 | class 2 | Rifleman | bot",
            "CanyonBattle seat 1 | team 0 | class 0 | Scout | bot",
            "CanyonBattle seat 2 | team 1 | class 2 | Marauder | bot",
            "CanyonBattle seat 3 | team 1 | class 3 | Atlas | bot",
        ]
        if capture:
            entries += [
                "CanyonBattle event recording | enabled 1",
                "CanyonBattle fire | t 4.1000 | seat 2 | mount 1 | ER PPC | count 1 | airborne 0",
                "CanyonBattle hit | t 4.5000 | seat 2 | victim 0 | mount 1 | ER PPC | region Left Torso | armor 9.0000 | structure 1.1250 | friendly 0 | killed 0",
                "CanyonBattle fire | t 5.0000 | seat 0 | mount 4 | Gauss Rifle | count 2 | airborne 1",
                "CanyonBattle hit | t 5.2500 | seat 0 | victim 2 | mount 4 | Gauss Rifle | region Center Torso | armor 1.5000 | structure 6.0000 | friendly 0 | killed 1",
                "CanyonBattle hit | t 7.5000 | seat 0 | victim 1 | mount 3 | ER PPC | region Head | armor 0.0000 | structure 2.0000 | friendly 1 | killed 1",
            ]
        entries += [
            "CanyonMovement,7.600,0,10,20,30,45,0.5,650,1,1",
            "CanyonBattle complete | draw | seed 57 | alive 1:1 | t 8.00 | releases 3 | airborne 2",
            "CanyonBattle enemy damage | A 7.5 | B 10.1",
        ]
        return ["LogTemp: Display: " + x for x in entries]

    def test_physical_team_decision_sources(self):
        lines = self.battle(False)
        old = [native.parse(s, i) for i, s in enumerate(lines, 1)]
        self.assertNotIn("used decision source", native.account(Path("legacy.log"), old))
        lines[1:1] = ["LogTemp: Display: CanyonPilot decision source | team 1 | network",
                      "LogTemp: Display: CanyonPilot decision source | team 0 | v2"]
        rows = [native.parse(s, i) for i, s in enumerate(lines, 1)]
        self.assertEqual([(e["team"], e["source"]) for e in rows if e["type"] == "decision_source"],
                         [(1, "network"), (0, "v2")])
        report = native.account(Path("mixed.log"), rows)
        self.assertIn("Physical team A (team 0) used decision source `v2` (L3)", report)
        self.assertIn("Physical team B (team 1) used decision source `network` (L2)", report)

    def test_typed_combat_and_actual_seat_totals(self):
        stream = [native.parse(s, i) for i, s in enumerate(self.battle(), 1)]
        fire, hit = stream[6:8]
        self.assertEqual((fire["type"], fire["mount"], fire["count"], fire["airborne"]), ("fire", 1, 1, False))
        self.assertEqual((hit["victim"], hit["weapon"], hit["region"], hit["damage"]), (0, "ER PPC", "Left Torso", 10.125))
        self.assertFalse(hit["friendly"])
        self.assertFalse(hit["killed"])
        self.assertEqual(stream[5]["enabled"], True)
        report = native.account(Path("fixture.log"), stream)
        self.assertIn("| 0 | 7.5000 | 10.1250 | 2.0000 | 1 | 1 | 2 | alive at motion sample 7.60 s", report)
        self.assertIn("| 1 | 0.0000 | 2.0000 | 0.0000 | 0 | 0 | 0 | destroyed at 7.50 s", report)
        self.assertIn("| 3 | 0.0000 | 0.0000 | 0.0000 | 0 | 0 | 0 | no individual outcome sample", report)
        self.assertIn("first recorded lethal hit occurred at 5.25 s · L10 · seat 0 hit seat 2", report)
        self.assertIn("Earlier hit in the opposite direction (0.75 s before the kill) · 4.50 s · L8", report)
        self.assertIn("10.1250 enemy damage", report)
        # A second fire line represents its own actual release; it is never matched to a projectile impact.
        self.assertNotIn("projectile", hit)
        self.assertNotIn("fire_line", hit)
        without_trade = [e for e in stream if e is not hit]
        self.assertIn("separate recorded hit occurred at 7.50 s", native.account(Path("no-trade.log"), without_trade))

    def test_legacy_capture_and_observed_hit_without_any_kill(self):
        lines = self.battle(False)
        legacy = [native.parse(s, i) for i, s in enumerate(lines, 1)]
        report = native.account(Path("legacy.log"), legacy)
        self.assertIn("Team enemy damage was 7.5 to 10.1", report)
        self.assertIn("Per-seat totals are unavailable", report)
        self.assertNotIn("Enemy damage dealt |", report)
        self.assertNotIn("first recorded lethal hit", report)
        active = [native.parse(s, i) for i, s in enumerate(self.battle(), 1)]
        active = [e for e in active if not e.get("killed", False)]
        self.assertIn("first recorded hit occurred at 4.50 s", native.account(Path("active.log"), active))
        with self.assertRaisesRegex(ValueError, "Line 7"):
            native.parse("LogTemp: Display: CanyonBattle fire | t 1 | seat 0 | mount 4", 7)

    def test_blocking_sweeps_preserve_physical_contact_and_subject_filter(self):
        prefix = "LogTemp: Display: CanyonBattle "
        marker = prefix + "sweep recording | from 2.0000 | to 4.0000 | seats 1,3"
        text = (prefix + "blocked sweep | t 2.5000 | seat 1 | phase chassis | category walker | blocker 3 | "
                "component PersistentLevel.TestWalker.Capsule | delta 10.5,0,-1 | normal -1,0,0 | "
                "surface -0.8,0,0.6 | fraction 0.25 | penetrating 0")
        floor = text.replace("category walker | blocker 3", "category world_static | blocker -1")
        e = native.parse(text, 9)
        self.assertEqual((e["seat"], e["blocker_seat"], e["phase"], e["t"], e["fraction"]), (1, 3, "chassis", 2.5, .25))
        self.assertEqual((e["attempted_cm"], e["surface_normal"], e["sweep_normal"]), ([10.5, 0, -1], [-.8, 0, .6], [-1, 0, 0]))
        self.assertFalse(e["start_penetrating"])
        self.assertIsNone(native.parse(floor, 10)["blocker_seat"])
        self.assertEqual(native.parse(marker, 8)["seats"], [1, 3])
        self.assertIsNone(native.parse(marker.replace("1,3", "all"), 8)["seats"])
        with self.assertRaisesRegex(ValueError, "Line 11"):
            native.parse(text.replace("10.5,0,-1", "10.5,0"), 11)
        with tempfile.TemporaryDirectory() as tmp:
            fixture = Path(tmp) / "blocked.log"
            fixture.write_text("\n".join(self.battle() + [marker, text, floor]) + "\n")
            rows = list(native.events(fixture))
            report = native.account(fixture, rows)
            self.assertIn("2 blocking sweep returns, including 1 against walkers", report)
            selected = subprocess.check_output([sys.executable, str(path), str(fixture), "--jsonl",
                                                "--involves", "3", "--kind", "blocked_sweep"], text=True)
            self.assertEqual([json.loads(line)["line"] for line in selected.splitlines()], [len(self.battle()) + 2])

    def test_gzipped_retained_log_preserves_source_lines(self):
        with tempfile.TemporaryDirectory() as tmp:
            plain = Path(tmp) / "native.log"
            archive = Path(tmp) / "native.log.gz"
            data = ("\n".join(self.battle()) + "\n").encode("utf-8-sig")
            plain.write_bytes(data)
            archive.write_bytes(gzip.compress(data))
            self.assertEqual(list(native.events(archive)), list(native.events(plain)))
            report = subprocess.run([sys.executable, str(path), str(archive)], check=True, capture_output=True, text=True)
            self.assertIn("first recorded lethal hit occurred at 5.25 s · L10", report.stdout)
            self.assertIn("native.log.gz", report.stdout)

    def test_seat_query_and_both_endpoints(self):
        with tempfile.TemporaryDirectory() as tmp:
            fixture = Path(tmp) / "battle.log"
            fixture.write_text("\n".join(self.battle()) + "\n")
            def query(*options):
                result = subprocess.run(
                    [sys.executable, str(path), str(fixture), "--jsonl", *options],
                    check=True, capture_output=True, text=True,
                )
                return [json.loads(line) for line in result.stdout.splitlines()]
            self.assertEqual([(r["seat"], r["victim"]) for r in query("--involves", "2", "--kind", "hit")],
                             [(2, 0), (0, 2)])
            self.assertEqual([(r["seat"], r["victim"]) for r in query("--seat", "2", "--kind", "hit")], [(2, 0)])
            self.assertEqual([r["weapon"] for r in query("--involves", "2", "--kind", "hit", "--from", "5")], ["Gauss Rifle"])
