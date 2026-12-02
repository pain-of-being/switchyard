#!/usr/bin/env python3
"""Generate event branches, fit an intervention network, or test a locked selector on paired duels."""

import argparse
import csv
import json
import math
import os
from pathlib import Path
import runpy
import shutil
import statistics
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
bench = runpy.run_path(str(HERE.parent / "run.py"))
ROOT, digest, sources = (bench[key] for key in ("ROOT", "digest", "sources"))
TABLES = ("positions", "observations", "branches", "history", "audit")


def args_for_run():
    parser = argparse.ArgumentParser(description=__doc__)
    cmds = parser.add_subparsers(dest="mode", required=True)
    gen = cmds.add_parser(
        "generate", help="generate paired futures for event positions"
    )
    train = cmds.add_parser(
        "train",
        help="fit the event MLP and check C++ prediction parity (requires NumPy)",
    )
    ev = cmds.add_parser(
        "evaluate", help="compare a preselected model and threshold with the generalist"
    )
    for sub in (gen, train, ev):
        sub.add_argument(
            "--out",
            type=Path,
            required=True,
            help="new directory for results and hashes",
        )
    for sub in (gen, ev):
        sub.add_argument("--assets", type=Path, default=ROOT / "Content/CanyonAI")
        sub.add_argument(
            "--policy", type=Path, help="base pilot (default assets/pilot.bin)"
        )
        sub.add_argument("--threads", type=int, default=min(4, os.cpu_count() or 1))
        sub.add_argument("--pairs", type=int, default=1000 if sub is gen else 1024)
    gen.add_argument("--first-fixture", type=int, default=0)
    train.add_argument(
        "--data", type=Path, required=True, help="directory of generated event CSVs"
    )
    ev.add_argument(
        "--selector", type=Path, required=True, help="CNEVENT1 or CNHIST01 checkpoint"
    )
    ev.add_argument(
        "--threshold",
        type=float,
        required=True,
        help="required win-probability gain to intervene",
    )
    ev.add_argument(
        "--seed", type=int, default=7163428953, help="first fresh fixture key"
    )
    a = parser.parse_args()
    if a.mode != "train" and not (0 < a.pairs <= 1000000 and 0 < a.threads <= 64):
        parser.error("use 1–1,000,000 pairs and 1–64 threads")
    if a.mode == "generate" and not 0 <= a.first_fixture <= (2**31 - 1) // 2 - a.pairs:
        parser.error("fixture range exceeds the position ID representation")
    if a.mode == "evaluate" and not (
        0 <= a.seed <= 2**64 - a.pairs and math.isfinite(a.threshold)
    ):
        parser.error("use a finite threshold and valid unsigned 64-bit fixture range")
    return a


def read_csv(file):
    with file.open(newline="") as handle:
        return list(csv.DictReader(handle))


def generate(exe, args, result, work, assets, actor):
    row_counts = {name: 0 for name in TABLES}
    for offset in range(0, args.pairs, 16):
        first = args.first_fixture + offset
        size = min(16, args.pairs - offset)
        shard = work / "shard"
        subprocess.run(
            [
                exe,
                str(first * 2),
                str(size * 2),
                str(args.threads),
                shard,
                assets,
                actor,
            ],
            check=True,
        )
        pos = read_csv(shard / "positions.csv")
        if [int(r["position"]) for r in pos] != list(
            range(2 * first, 2 * (first + size))
        ):
            raise ValueError("unexpected position sequence")
        for one, two in zip(pos[::2], pos[1::2]):
            if (one["fixture"], one["bank"], one["side"]) != (
                two["fixture"],
                two["bank"],
                "0",
            ) or two["side"] != "1":
                raise ValueError("unpaired starting position")
        audit = read_csv(shard / "audit.csv")
        if any(
            int(r["source_ticks"]) - int(r["chosen_tick"]) != int(r["replay_ticks"])
            for r in audit
        ):
            raise ValueError("incomplete snapshot replay")
        expected = {
            "positions": 2 * size,
            "observations": 2 * size,
            "audit": 2 * size,
            "history": 42 * size,
            "branches": sum(8 * int(r["legal_mask"]).bit_count() for r in pos),
        }
        for name in TABLES:
            with (
                (shard / (name + ".csv")).open("rb") as src,
                (result / (name + ".csv")).open("ab") as dst,
            ):
                header = src.readline()
                if offset == 0:
                    dst.write(header)
                count = 0
                for line in src:
                    dst.write(line)
                    count += 1
                if count != expected[name]:
                    raise ValueError(
                        f"unexpected count for {name} in fixture shard {first}"
                    )
                row_counts[name] += count
        shutil.rmtree(shard)
    return {"rows": row_counts}


def verify_matches(base, candidate, pairs):
    if len(base) != len(candidate) or len(base) != 2 * pairs:
        raise ValueError("incomplete evaluation panel")
    intervened = 0
    diffs = []
    for i, (b, c) in enumerate(zip(base, candidate)):
        fields = (
            "fixture",
            "seed",
            "side",
            "opponent",
            "ax",
            "ay",
            "ayaw",
            "bx",
            "by",
            "byaw",
        )
        if any(b[k] != c[k] for k in fields) or (
            int(c["fixture"]),
            int(c["side"]),
        ) != divmod(i, 2):
            raise ValueError("unmatched duel")
        if i % 2 and base[i - 1]["seed"] != b["seed"]:
            raise ValueError("opposite seats use different fixture keys")
        active = int(c["trigger_tick"]) >= 0
        if sum(int(c[f"n{j}"]) for j in range(1, 5)) != int(active):
            raise ValueError("multiple or missing interventions")
        if active:
            anchors = dict(x.split(":") for x in b["anchors"].split(";") if x)
            if anchors.get(c["trigger_tick"]) != c["prefix"]:
                raise ValueError("duel differed before intervention")
        elif any(b[k] != c[k] for k in ("trace", "ticks", "outcome")):
            raise ValueError("baseline and abstaining selector diverged")
        intervened += active
        diffs.append(int(c["outcome"] == "1") - int(b["outcome"] == "1"))
    clustered = [(l + r) / 2 for l, r in zip(diffs[::2], diffs[1::2])]
    mean = statistics.mean(clustered)
    ci = None
    if len(clustered) >= 2:
        half = 1.96 * statistics.stdev(clustered) / math.sqrt(len(clustered))
        ci = [round(100 * (mean - half), 4), round(100 * (mean + half), 4)]

    def wdl(rows):
        return {
            key: sum(r["outcome"] == val for r in rows)
            for key, val in (("wins", "1"), ("draws", "0"), ("losses", "-1"))
        }

    return {
        "games": len(base),
        "interventions": intervened,
        "baseline": wdl(base),
        "selector": wdl(candidate),
        "win_difference_pp": 100 * mean,
        "fixture_paired_normal_95_ci_pp": ci,
    }


def main():
    a = args_for_run()
    out = a.out.resolve()
    if out.exists():
        raise SystemExit(f"Output directory exists: {out}")
    out.parent.mkdir(parents=True, exist_ok=True)
    cc = [
        os.environ.get("CXX", "g++"),
        "-std=c++17",
        "-O2",
        "-pthread",
        "-ISource/MechPrototype",
    ]
    inputs = {}
    program = {"train": "parity", "generate": "generate", "evaluate": "evaluate"}[
        a.mode
    ]
    units = [str((HERE / (program + ".cpp")).relative_to(ROOT))]
    if a.mode == "train":
        for name in ("positions", "observations", "branches"):
            inputs[name] = (a.data / (name + ".csv")).resolve(strict=True)
    else:
        units.append("Source/MechPrototype/ChassisModel.cpp")
        assets = a.assets.resolve(strict=True)
        actor = (a.policy or assets / "pilot.bin").resolve(strict=True)
        inputs.update(
            map=assets / "canyon_tactical_map.bin",
            geometry=assets / "canyon_geometry.bin",
            policy=actor,
        )
    if a.mode == "evaluate":
        inputs["selector"] = a.selector.resolve(strict=True)
        with inputs["selector"].open("rb") as f:
            arm = {b"CNEVENT1": "event", b"CNHIST01": "history"}.get(f.read(8))
        if arm is None:
            raise ValueError("unsupported selector file")
    hashes = {k: digest(p) for k, p in inputs.items()}

    def source_hashes():
        scripts = [Path(__file__).resolve()]
        if a.mode == "train":
            scripts.append(HERE / "train.py")
        return {
            **sources(cc, units),
            **{str(p.relative_to(ROOT)): digest(p) for p in scripts},
        }

    fingerprints = source_hashes()
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        work = Path(tmp)
        exe = work / program
        subprocess.run([*cc, *units, "-o", exe], cwd=ROOT, check=True)
        if source_hashes() != fingerprints:
            raise RuntimeError("source changed during compilation")
        result = work / "results"
        if a.mode == "train":
            subprocess.run(
                [sys.executable, HERE / "train.py", a.data.resolve(), result],
                check=True,
            )
            parity = subprocess.check_output(
                [exe, result / "event.bin", result / "parity.txt"], text=True
            ).strip()
            summary = {
                "parity": parity,
                "selector_sha256": digest(result / "event.bin"),
            }
        else:
            result.mkdir()
            if a.mode == "generate":
                summary = generate(exe, a, result, work, assets, actor)
            else:
                for which, selector in (("baseline", "-"), (arm, inputs["selector"])):
                    subprocess.run(
                        [
                            exe,
                            which,
                            result / (which + ".csv"),
                            str(a.pairs),
                            str(a.threads),
                            str(a.threshold),
                            str(a.seed),
                            assets,
                            actor,
                            selector,
                        ],
                        check=True,
                    )
                summary = verify_matches(
                    read_csv(result / "baseline.csv"),
                    read_csv(result / (arm + ".csv")),
                    a.pairs,
                )
        if (
            hashes != {k: digest(p) for k, p in inputs.items()}
            or source_hashes() != fingerprints
        ):
            raise RuntimeError("inputs changed during the trial")
        receipt = {
            "arguments": vars(a),
            "inputs": {
                k: {"path": str(p), "sha256": hashes[k]} for k, p in inputs.items()
            },
            "source_sha256": fingerprints,
            "compiler": subprocess.check_output(
                [cc[0], "--version"], text=True
            ).splitlines()[0],
            "compile_command": [*cc, *units],
            "executable_sha256": digest(exe),
            "result": summary,
        }
        (result / "manifest.json").write_text(
            json.dumps(receipt, default=str, indent=2) + "\n"
        )
        result.rename(out)
        print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
