"""Run from the repo root with the built teacher_arena as the only argument."""
import csv
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def play(arena, folder, heads, record):
    actor = "netm" + ("[" + heads + "]" if heads else "") + "=Content/CanyonAI/pilot.bin"
    path = folder / ((heads or "plain") + str(record) + ".csv")
    args = [str(arena), "Content/CanyonAI/canyon_tactical_map.bin", "Content/CanyonAI/canyon_geometry.bin",
            "8", "1", "47899661", "1", actor, "v2", "--seconds=75", "--behavior", "--quiet", "--csv=" + str(path)]
    if record:
        args.append("--record-dir=" + str(folder / ("records-" + heads)))
    subprocess.run(args, check=True)
    with path.open() as file:
        return [{k:v for k,v in row.items() if k != "spec_a"} for row in csv.DictReader(file)]


def main():
    arena = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as d:
        folder = Path(d)
        assert play(arena, folder, "", False) == play(arena, folder, "none", False)
        heads = "target+strafe"
        assert play(arena, folder, heads, False) == play(arena, folder, heads, True)
        changed, retained = 0, 0
        replays = sorted((folder / ("records-" + heads)).glob("*.jsonl"))
        assert len(replays) == 2
        for trace in replays:
            with trace.open() as handle:
                meta = json.loads(next(handle))
                assert any(a["role"] == "actor_a" and a["bytes"] > 0 for a in meta["assets"])
                teams = {}
                for line in handle:
                    row = json.loads(line)
                    if row["type"] == "spawn":
                        teams[row["seat"]] = row["team"]
                    if row["type"] != "decision":
                        continue
                    if teams[row["seat"]] != meta["a_slot"]:
                        assert "actor_request" not in row
                        continue
                    source, request = row["actor_request"], row["request"]
                    assert all(-1 <= row[k] < 16 for k in ("actor_selected_target", "request_selected_target"))
                    assert row["teacher_reason"] and set(row["scripted_heads"]) == {"target_choice", "strafe"}
                    assert set(source) == set(request)
                    assert all(source[k] == request[k] for k in set(source) - set(row["scripted_heads"]))
                    changed += source != request
                    retained += source["jet"] > 0 and row["motor"]["jets"]
        assert changed > 0 and retained > 0
        play(arena, folder, "exposed", True)
        switched, unchanged = 0, 0
        for trace in (folder / "records-exposed").glob("*.jsonl"):
            with trace.open() as handle:
                for line in handle:
                    row = json.loads(line)
                    if row["type"] != "decision" or "actor_request" not in row:
                        continue
                    if row["scripted_heads"]:
                        assert row["scripted_heads"] == ["target_choice"] and row["teacher_reason"]
                        assert row["actor_selected_target"] not in row["direct_seats"]
                        assert row["request_selected_target"] in row["direct_seats"]
                        switched += 1
                    else:
                        assert row["actor_request"] == row["request"] and row["teacher_reason"] is None
                        unchanged += 1
        assert switched > 0 and unchanged > 0
        subprocess.run([sys.executable, "tools/mech-ai/replay_canyon_match.py", str(arena), str(replays[1])], check=True)
        print(f"PASS: no-op parity, observer parity, {changed} distinct script overrides, {retained} motor-on actor jet samples.")


if __name__ == "__main__":
    main()
