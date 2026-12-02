"""Fetch the pinned CC0 sources used by the Switchyard range authoring and import scripts."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
from tempfile import NamedTemporaryFile
from urllib.request import Request, urlopen
import shutil
import time

HERE = Path(__file__).resolve().parent


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "md5").hexdigest()


def fetch(item):
    path, file = item
    if path.is_file() and path.stat().st_size == file["size"] and digest(path) == file["md5"]:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    for attempt in range(3):
        with NamedTemporaryFile(dir=path.parent, delete=False) as scratch:
            temp = Path(scratch.name)
        try:
            req = Request(file["url"], headers={"User-Agent": "SwitchyardRange/0.4 asset study"})
            with urlopen(req, timeout=90) as src, temp.open("wb") as dst:
                shutil.copyfileobj(src, dst)
            if temp.stat().st_size != file["size"] or digest(temp) != file["md5"]:
                raise ValueError(f"Source checksum differs for {path.name}")
            temp.replace(path)
            print(path.relative_to(HERE), flush=True)
            return
        except (OSError, ValueError):
            if attempt == 2:
                raise
            time.sleep(attempt + 1)
        finally:
            temp.unlink(missing_ok=True)


if __name__ == "__main__":
    sources = json.loads((HERE / "Sources.json").read_text())
    files = [
        (HERE / "Scans" / name / f, entry)
        for name, source in sources.items()
        for f, entry in source["files"].items()
    ]
    with ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(fetch, files))
