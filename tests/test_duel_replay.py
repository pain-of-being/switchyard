"""Offline regression checks for correlated and one-sided Canyon duel bookmarks."""
from contextlib import redirect_stdout
from importlib.util import module_from_spec, spec_from_file_location
import io
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "Scripts" / "Replay-CanyonDuel.py"
SPEC = spec_from_file_location("duel_replay", SCRIPT)
replay = module_from_spec(SPEC)
SPEC.loader.exec_module(replay)
GUID = "12345678-1234-4abc-8def-000000000001"
EMPTY = "12345678-1234-4abc-8def-000000000002"


def mark(guid=GUID, pilot=258, side="client", observer=258):
    return f"Duel bookmark | id={guid} pilot={pilot} pair=1 round=2 tick=12.375000 seconds=6 side={side} observer={observer} utc=2026-11-22T09:15:01.250Z"


def trace(kind, fields, pilot=257, cmd=90):
    return f"Duel {kind} | pilot={pilot} cmd={cmd} mount=7 pair=1 round=2 {fields}"


RAY = "muzzle=0,0,0 impact=2,3,4 contact=MECH region=6 facing=1"
SEEN = trace("seen", RAY + " view=10.2 tick=10.3 target=258 anchor=258 jointValid=1 joint=1,2,3")
SHOT = trace("shot", RAY + " view=10.2 tick=10.5 target=259 anchor=259 jointValid=1 joint=9,8,7 "
             "atImpactValid=0 atImpact=0,0,0 armor=2 structure=0 sample=fresh pose=display")


class BookmarkReplayTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name) / "DuelBookmarks"
        self.root.mkdir()

    def clip(self, name, *lines, encoding="utf-8"):
        f = self.root / name
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_text("\n".join(lines), encoding=encoding)
        return f

    def test_shared_id_victim_and_standalone_empty(self):
        self.clip("server/mark.duelclip", mark(side="server", observer=-1), SHOT, SHOT)
        victim = self.clip("client-b/mark.duelclip", mark(), "PrivateConnection=ignored-example",
                           trace("seen", RAY + " view=11.3 tick=11.4", pilot=258, cmd=92))
        self.clip("combined.duelclip", mark(observer=257), mark(side="server", observer=-1),
                  "LogTemp: Display: " + SHOT, SEEN, mark(observer=257), SEEN)
        self.clip("empty.duelclip", mark(EMPTY, pilot=257, observer=257), encoding="utf-16")
        _, groups, direct, warnings = replay.discover(victim)
        self.assertEqual((direct, warnings, len(groups)), (GUID, [], 2))
        clip = groups[GUID]
        self.assertEqual(clip.metadata()["pilot"], 258)
        self.assertEqual(clip.metadata()["utc"], "2026-11-22T09:15:01.250Z")
        self.assertIn("09:15:01.250 UTC", replay.describe(clip.metadata()))
        self.assertEqual(clip.perspectives(), [("client", 257), ("client", 258), ("server", -1)])
        records = replay.replay_samples(clip)
        self.assertEqual(len(records), 2)
        self.assertEqual(records[0]["difference"], "target")
        self.assertNotIn("atImpact", records[0]["shot"])
        self.assertEqual(set(records[1]), {"seen"})
        self.assertEqual(records[1]["seen"]["pilot"], 258)
        self.assertEqual(replay.replay_samples(groups[EMPTY]), [])
        with self.assertRaisesRegex(ValueError, "ambiguous"):
            replay.resolve_id("12345678", groups)
        with redirect_stdout(io.StringIO()) as stream:
            replay.print_summary(records)
        self.assertNotIn("forearm offset", stream.getvalue())
        out = self.root / "direct.html"
        subprocess.run([sys.executable, SCRIPT, victim, "--output", out], check=True, capture_output=True)
        page = out.read_text()
        self.assertNotIn("ignored-example", page)
        archive = json.loads(re.search(r'id="replay-data" type="application/json">(.*?)</script>', page).group(1))
        self.assertEqual(archive["selected"], GUID)
        self.assertEqual(len(archive["captures"]), 2)

    def test_missile_only_rows_share_a_tube_but_unpaired_commands_stay_separate(self):
        launch = trace("missile launch", "tube=3 tick=8 view=7 muzzle=1,2,3 joint=none")
        arrival = trace("missile arrival", "tube=3 tick=9 launchView=7 arrivalView=8.8 contact=COVER muzzle=1,2,3 impact=4,5,6")
        other_tube = launch.replace("tube=3", "tube=4")
        unpaired = arrival.replace("cmd=90", "cmd=0")
        f = self.clip("server.duelclip", mark(side="server", observer=-1), launch, arrival, other_tube, unpaired)
        _, groups, _, _ = replay.discover(f)
        records = replay.replay_samples(groups[GUID])
        self.assertCountEqual([set(r) for r in records], [{"launch"}, {"arrival"}, {"launch", "arrival"}])
        self.assertTrue(all("shot" not in r and "difference" not in r for r in records))
        self.assertNotIn("joint", next(r["launch"] for r in records if "launch" in r))

    def test_old_trace_and_invalid_anchor_coordinates(self):
        old = trace("shot", "contact=COVER tick=20 view=19.9 muzzle=V(X=1, Y=2, Z=3) impact=1,4,7 "
                    "joint=1,1,1 atImpact=2,2,2")
        kind, row = replay.parse_diagnostic(old)
        self.assertEqual((kind, row["muzzle"], row["joint"]), ("shot", (1, 2, 3), (1, 1, 1)))
        _, missing = replay.parse_diagnostic(old + " jointValid=0 atImpactValid=0")
        self.assertNotIn("joint", missing)
        self.assertNotIn("atImpact", missing)
        self.assertEqual(replay.contact_difference({"contact": "MECH", "region": 6, "facing": 1},
                                                  {"contact": "MECH", "region": 6, "facing": 2}), "facing")


if __name__ == "__main__":
    unittest.main()
