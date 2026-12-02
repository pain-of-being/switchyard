import contextlib
import importlib.util
import io
import json
import sqlite3
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

MODULE = Path(__file__).resolve().parents[1] / "tools/mech-ai/canyon_match_library.py"
spec = importlib.util.spec_from_file_location("canyon_match_library", MODULE)
library = importlib.util.module_from_spec(spec)
spec.loader.exec_module(library)

class LibraryTest(unittest.TestCase):
    def test_atomic_import_and_indexed_window(self):
        with tempfile.TemporaryDirectory() as tmp, sqlite3.connect(":memory:") as db:
            path = Path(tmp) / "m.jsonl"
            header = dict(type="match", t=0, schema=1, size=1, fixture=0, seed="9",
                          a_slot=0, spec_a="v2", spec_b="net=test")
            rows = [header, *[dict(type="spawn",t=0,seat=i,team=i,fit="Jager",pilot="test") for i in range(2)],
                    dict(type="decision",t=1,seat=1),dict(type="hit",t=2,seat=0,victim=1,damage=3),
                    dict(type="fire",t=3,seat=1), *[dict(type="seat_result",t=4,seat=i,team=i,alive=True,
                         damage=0,friendly_damage=0,spot_damage=0,kills=0,takeoffs=0,air_shots=0,covered_returns=0)
                         for i in range(2)]]
            def save():
                path.write_text("".join(json.dumps(r)+"\n" for r in rows))
            db.executescript(library.SCHEMA)
            save()
            with self.assertRaises(ValueError): library.import_trace(db,path)
            self.assertEqual(db.execute("select count(*) from matches").fetchone()[0],0)
            rows.append(dict(type="result",t=4,winner="draw",timeout=True))
            save()
            key = library.import_trace(db,path)
            self.assertEqual(library.import_trace(db,path),key)
            self.assertEqual(db.execute("select count(*) from events").fetchone()[0],len(rows))
            args=SimpleNamespace(match=key[:12],seat=1,start=2,end=3,limit=1,after=0,kind=[])
            output=io.StringIO()
            with contextlib.redirect_stdout(output): library.show_window(db,args)
            window=json.loads(output.getvalue())
            self.assertEqual(window["events"][0]["event"]["victim"],1)
            self.assertEqual(window["preceding_decision"]["event"]["seat"],1)
            self.assertEqual(window["next_after"],5)
            path.write_text(path.read_text().replace('"damage": 3','"damage": 4',1))
            with self.assertRaisesRegex(ValueError,"changed"):library.show_window(db,args)
if __name__=="__main__":
    unittest.main()
