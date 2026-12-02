import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/mech-ai"))
from canyon_native_stalls import screen


def motion(n=41, throttle=1.0, support=0.0):
    return [
        dict(type="motion", seat=1, t=i/4, line=i+1, position_cm=[0, 0, 0], alive=True,
             throttle=throttle, supported_substep_seconds=support, powered_substep_seconds=0)
        for i in range(n)
    ]


class NativeStallTests(unittest.TestCase):
    def test_ten_seconds_and_overlapping_windows(self):
        rows = motion(49)
        self.assertEqual(screen(rows[:40])["intervals"], [])
        rows[0]["supported_substep_seconds"] = .25  # Precedes the window.
        rows[-1]["position_cm"] = [0, 0, 100]       # Exactly one metre vertically.
        result = screen(rows)
        self.assertEqual(result["counts"], {"unsupported_1m": 1, "driving_1m": 1,
                                            "driving_4m": 1, "low_throttle_1m": 0})
        hover = next(r for r in result["intervals"] if r["kind"] == "unsupported_1m")
        self.assertEqual((hover["start_s"], hover["end_s"], hover["supported_s"]), (0, 12, 0))
        self.assertEqual((hover["start_line"], hover["end_line"], hover["max_distance_from_start_m"]), (1, 49, 1))

    def test_motion_between_endpoints_and_brief_contact(self):
        rows = motion()
        rows[21]["position_cm"] = [0, 0, 101]
        self.assertEqual(screen(rows)["counts"]["driving_1m"], 0)
        self.assertEqual(screen(rows)["counts"]["driving_4m"], 1)
        for field in ("supported_substep_seconds", "powered_substep_seconds"):
            with self.subTest(field=field):
                steps = motion()
                steps[21][field] = 1/60
                self.assertEqual(screen(steps)["counts"]["unsupported_1m"], 0)

    def test_parked_throttle_and_legacy_telemetry(self):
        rows = motion(throttle=0, support=.25)
        for row in rows[:8]:
            row["throttle"] = -1
        result = screen(rows)
        self.assertEqual(result["counts"]["low_throttle_1m"], 1)
        self.assertEqual(result["counts"]["driving_1m"], 0)
        self.assertEqual(result["intervals"][0]["supported_s"], 10)
        for row in rows:
            row.pop("supported_substep_seconds")
            row.pop("powered_substep_seconds")
        result = screen(rows)
        self.assertFalse(result["complete_substep_telemetry"])
        self.assertEqual(result["counts"]["unsupported_1m"], 0)
        self.assertIsNone(result["intervals"][0]["supported_s"])
        self.assertIsNone(result["intervals"][0]["jet_thrust_s"])
        for row in rows:
            row["throttle"] = 0
        for row in rows[:32]:
            row["throttle"] = -.35
        self.assertEqual(screen(rows)["counts"]["driving_1m"], 0)
        rows[32]["throttle"] = -.35
        self.assertEqual(screen(rows)["counts"]["driving_1m"], 1)

    def test_gap_and_death_split_a_seat(self):
        for missing in ("death", "gap"):
            with self.subTest(missing=missing):
                rows = motion(83)
                if missing == "death":
                    rows[41]["alive"] = False
                else:
                    del rows[41]
                result = screen(rows)
                self.assertEqual(result["living_pilot_s"], 20)
                bounds = [(e["start_s"], e["end_s"]) for e in result["intervals"] if e["kind"] == "unsupported_1m"]
                self.assertEqual(bounds, [(0, 10), (10.5, 20.5)])
        with self.assertRaisesRegex(ValueError, "CanyonMovement"):
            screen([])


if __name__ == "__main__":
    unittest.main()
