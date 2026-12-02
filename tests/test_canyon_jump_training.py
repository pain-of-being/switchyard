"""Regression tests for the actor row updated by the Canyon jump curriculum."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/mech-ai"))
from canyon_jump_training import JetHead, score_matches


class JumpTrainingTests(unittest.TestCase):
    def test_only_the_jump_weights_and_bias_change(self):
        for obs, outputs in [(92, 15), (93, 16), (99, 16)]:
            buf = bytearray(struct.pack("<II", 0x37313032, 128))
            def layer(inputs, n):
                buf.extend(struct.pack("<ii", inputs, n))
                start = len(buf)
                buf.extend(struct.pack("<f", .125) * (inputs * n + n))
                return start
            layer(obs, 128)
            layer(128, 128)
            start = layer(128, outputs)
            buf.extend(struct.pack("<4f", 0., 0., 0., 0.))
            layer(obs + 16, 128)
            layer(128, 128)
            layer(128, 1)
            with tempfile.TemporaryDirectory() as temp:
                path = Path(temp) / "base.bin"
                path.write_bytes(buf)
                head = JetHead(path)
                self.assertEqual(bytes(head.checkpoint(head.initial)), bytes(buf))
                expected = bytearray(buf)
                struct.pack_into("<128f", expected, start + 4 * 3 * 128, *([.5] * 128))
                struct.pack_into("<f", expected, start + 4 * (outputs * 128 + 3), -.25)
                self.assertEqual(head.checkpoint([.5] * 128 + [-.25]), expected)

    def test_decisions_share_the_same_combat_outcomes(self):
        def fitness(jumps, cycles, shots, open_starts):
            rows = [dict(parent=chassis, fit="parent", takeoffs=jumps, complete_flights=cycles,
                         air_shot_flights=shots, height_shot_flights=cycles, open_lane_takeoffs=open_starts, team_damage=100,
                         enemy_damage=100, result="draw") for chassis in ("Victor", "Cataphract", "Timber Wolf")]
            return score_matches(rows)["objective"]
        clean = fitness(1, 1, 1, 0)
        self.assertGreater(clean, fitness(0, 0, 0, 0))
        self.assertGreater(clean, fitness(7, 1, 1, 4))
        self.assertGreater(fitness(2, 1, 1, 0), fitness(2, 1, 1, 1))


if __name__ == "__main__":
    unittest.main()

