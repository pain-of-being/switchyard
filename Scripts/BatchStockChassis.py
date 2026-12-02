"""Export measured, supported stock variants. Run with the same Python environment as stockport.py."""
import argparse
import collections
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXPORTER = ROOT / "ArtSource/Chassis/StockPort/stockport.py"
FIRST = ("jr7-d", "hbk-4g", "aws-8q", "com-1d", "cda-2a", "grf-1n", "enf-4r", "crb-20")


def asset_key(variant):
    # Keep cached and shipped asset names stable. These donor C variants have a
    # separate collector counterpart whose file key ends in an unhyphenated C.
    if variant.casefold() in ("hbk-iic-c", "mad-iic-c", "stk-3f-c"):
        return asset_key(variant[:-2]) + "VARIANTC"
    return "B" + re.sub(r"[^A-Z0-9]", "", variant.upper())


def candidate_order(roster, geometry_only=False):
    rows = roster["variants"]
    existing = {r["chassis"].casefold() for r in rows if r.get("status") == "registered_and_installed"}
    families = collections.defaultdict(list)
    seen = {}
    for row in rows:
        status = row.get("status")
        batch_port = any("/StockRoster/" in p for p in row.get("native_assets", ()))
        eligible = status == "needs_factory_fit" or (geometry_only and status == "needs_firing_support")
        if not eligible and not (batch_port and status == "registered_needs_work"):
            continue
        if row.get("mount_plan", {}).get("status") != "complete":
            continue
        if row.get("missing_runtime_weapon_ids") and not geometry_only:
            continue
        key = row["key"]
        asset = asset_key(key)
        if asset in seen:
            raise ValueError(f"{key} and {seen[asset]} would use the same Unreal asset {asset}")
        seen[asset] = key
        families[row["chassis"].casefold()].append(key)

    def priority(key):
        return (FIRST.index(key) if key in FIRST else len(FIRST), len(key), key)

    for keys in families.values():
        keys.sort(key=priority)
    ordered = sorted(families, key=lambda family: (family in existing, priority(families[family][0])))
    return [keys[i] for i in range(max(map(len, families.values()), default=0))
            for family in ordered if len(keys := families[family]) > i]


def report(path, data):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    tmp.replace(path)


def export(key, options):
    # Advisory per-variant locks disappear when a worker exits, including after an interrupted run.
    lock = options.output / "Queue" / (asset_key(key) + ".lock")
    with lock.open("a+b") as stream:
        if os.name == "nt":
            import msvcrt
            stream.seek(0)
            msvcrt.locking(stream.fileno(), msvcrt.LK_LOCK, 1)
        else:
            import fcntl
            fcntl.flock(stream, fcntl.LOCK_EX)
        return export_locked(key, options)


def export_locked(key, options):
    asset = asset_key(key)
    queue = options.output / "Queue"
    final = options.output / asset
    receipt = queue / (asset + ".json")
    required = [asset + ".json", "Hits.json", "Slots.json", "Materials.json",
                "SK_" + asset + ".glb", "SM_" + asset + "Cockpit.glb"]
    if all((final / name).is_file() for name in required):
        meta = json.loads((final / (asset + ".json")).read_text())
        if str(meta.get("mech_id")) != options.mech_ids[key]:
            raise ValueError(f"{asset} contains donor ID {meta.get('mech_id')}, expected {options.mech_ids[key]} for {key}")
        if meta.get("client_build") != options.client_build:
            raise ValueError(f"{asset} belongs to a different client build. Choose a separate output directory.")
        if not receipt.is_file() or json.loads(receipt.read_text()).get("status") != "exported":
            report(receipt, {"variant": key, "asset": asset, "status": "exported"})
        return key, "exported"
    if receipt.is_file() and not options.retry:
        previous = json.loads(receipt.read_text())
        if previous["status"] == "failed":
            return key, "failed"
    log = queue / (asset + ".log")
    data = {"variant": key, "asset": asset, "status": "exporting"}
    report(receipt, data)
    # Publish only complete directories. Interchange can start as soon as a directory appears.
    try:
        with tempfile.TemporaryDirectory(dir=options.output / "Work", prefix=asset + "-") as work:
            dest = Path(work) / asset
            command = [sys.executable, str(EXPORTER), asset, str(options.game), "--variant", key,
                       "--roster", str(options.roster), "--output", str(dest)]
            with log.open("w") as stream:
                result = subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT,
                                        env={**os.environ, "OPENBLAS_NUM_THREADS": "1", "OMP_NUM_THREADS": "1",
                                             "STOCK_TEXTURE_CACHE": str(options.output / ".StockTextureCache")})
            if result.returncode:
                lines = log.read_text(errors="replace").splitlines()
                raise ValueError(lines[-1] if lines else f"exporter exited {result.returncode}")
            missing = [name for name in required if not (dest / name).is_file()]
            if missing:
                raise ValueError("Missing " + ", ".join(missing))
            dest.rename(final)
        data["status"] = "exported"
    except (ValueError, OSError) as exc:
        data.update(status="failed", reason=str(exc))
    report(receipt, data)
    return key, data["status"]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("roster", type=Path)
    p.add_argument("game", type=Path)
    p.add_argument("--output", type=Path)
    p.add_argument("--jobs", type=int, default=3)
    p.add_argument("--variants", nargs="+", help="subset of candidate roster keys")
    p.add_argument("--geometry-only", action="store_true", help="Also stage measured art for complete donor layouts waiting for firing support. Does not register a fit.")
    p.add_argument("--approved-only", action="store_true", help="export only FitApproved.json admissions")
    p.add_argument("--limit", type=int)
    p.add_argument("--retry", action="store_true", help="retry previously failed exports")
    opts = p.parse_args()
    data = json.loads(opts.roster.read_text())
    if opts.jobs < 1 or (opts.limit is not None and opts.limit < 1):
        p.error("--jobs and --limit must be positive")
    opts.client_build = data["client_build"]
    if not opts.output:
        opts.output = ROOT / "Saved" / ("RosterBatch-" + data["client_build"])
    opts.mech_ids = {row["key"]: str(row.get("source_mech_id")) for row in data["variants"]}
    keys = candidate_order(data, opts.geometry_only)
    if opts.approved_only:
        approved = json.loads((opts.output / "FitApproved.json").read_text())
        if approved["client_build"] != opts.client_build:
            p.error("FitApproved.json belongs to a different donor build")
        admitted = {r["variant"] for r in approved["profiles"]}
        keys = [key for key in keys if key in admitted]
    if opts.variants:
        requested = set(opts.variants)
        unknown = requested.difference(keys)
        if unknown:
            p.error("Not current supported candidates: " + ", ".join(sorted(unknown)))
        keys = [key for key in keys if key in requested]
    if opts.limit is not None:
        keys = keys[:opts.limit]
    for directory in ["Queue", "Work"]:
        (opts.output / directory).mkdir(parents=True, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=opts.jobs) as pool:
        jobs = {pool.submit(export, key, opts): key for key in keys}
        counts = collections.Counter()
        for future in concurrent.futures.as_completed(jobs):
            key, status = future.result()
            counts[status] += 1
            print(f"{sum(counts.values())}/{len(keys)} {key} {status}", flush=True)
    print(dict(counts))
    return bool(counts["failed"])


if __name__ == "__main__":
    sys.exit(main())
