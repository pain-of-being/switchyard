"""Inventory the level packages in the local October 2017 MWO depot."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import xml.etree.ElementTree as ET
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
BUILD = "1.4.139.0"


def check_build(game):
    version = ET.parse(game.parent / "build_info.xml").findtext("BuildVersion")
    if version != BUILD:
        raise ValueError(f"Expected October 2017 client {BUILD}, found {version!r}")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def index(archive):
    return {name.replace("\\", "/").lower(): name for name in archive.namelist()}


def xml(archive, paths, key):
    return ET.fromstring(archive.read(paths[key.lower()]))


def labels(game):
    with ZipFile(game / "Localized/English.pak") as loc:
        root = xml(loc, index(loc), "languages/therealloc.xml")
    result = {}
    for row in root.findall(".//{*}Row"):
        fields = [cell.text or "" for cell in row.findall(".//{*}Data")]
        if len(fields) >= 2 and fields[0].lower().startswith("ui_"):
            value = fields[1]
            result[fields[0][3:].lower()] = value.title().replace("Hpg", "HPG") if value.isupper() else value
    return result


def level_kind(slug, spawns):
    if slug.startswith("private_"):
        return "private arena" if slug == "private_1v1_a" else "private test"
    if "tutorial" in slug:
        return "tutorial / academy"
    if slug in ("lobby", "mechlab"):
        return "lobby / hangar"
    return "combat" if spawns["traininggrounds"] else "unclassified"


def inventory(game):
    check_build(game)
    names = labels(game)
    records = []
    with ZipFile(game / "GameData.pak") as shared:
        files = index(shared)
        for path in sorted((game / "Levels").glob("*/level.pak")):
            slug = path.parent.name.lower()
            with ZipFile(path) as pak:
                entries = index(pak)
                info = xml(pak, entries, "levelinfo.xml").find("TerrainInfo")
                mission = xml(pak, entries, "mission_mission0.xml")
                objects = mission.findall("./Objects/Entity")
                enabled = [
                    e
                    for e in objects
                    if e.find("Properties") is None or e.find("Properties").get("bEnabled") != "0"
                ]
                spawns = Counter(
                    e.get("Layer", "").lower() for e in enabled if e.get("EntityClass") == "MWOSpawnPoint"
                )
                targets = [
                    e
                    for e in enabled
                    if e.get("EntityClass") == "MechSpawner" and e.get("Layer", "").lower() == "traininggrounds"
                ]
                meta = f"levels/{slug}/{slug}.xml"
                chart = xml(shared, files, meta).find("MiniMap") if meta in files else None
                records.append(
                    dict(
                        id=slug,
                        name=names.get(slug, slug),
                        kind=level_kind(slug, spawns),
                        level_sha256=digest(path),
                        terrain_samples=int(info.get("HeightmapSize")),
                        sample_spacing_m=int(info.get("UnitSize")),
                        has_cover="terrain/cover.ctc" in entries,
                        has_chart=chart is not None
                        and f"levels/{slug}/{chart.get('Filename', '')}".lower() in files,
                        spawn_layers=dict(sorted(spawns.items())),
                        testing_targets=len(targets),
                    )
                )
    if not records:
        raise ValueError(f"No level.pak files in {game / 'Levels'}")
    return dict(client=BUILD, levels=records)


def approved_record(game, slug):
    check_build(game)
    catalog = json.loads((HERE / "October2017.json").read_text())
    entry = next((r for r in catalog["levels"] if r["id"] == slug), None)
    if not entry or entry["kind"] != "combat":
        raise ValueError(f"{slug!r} is not an inventoried combat world with a Testing Grounds mission")
    if digest(game / "Levels" / slug / "level.pak") != entry["level_sha256"]:
        raise ValueError(f"{slug}: original level.pak differs from the inventoried October depot")
    return entry


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="2017 client Game directory")
    parser.add_argument("--output", type=Path, help="Write JSON to a file instead of stdout")
    args = parser.parse_args()
    document = json.dumps(inventory(args.game), indent=2) + "\n"
    if args.output:
        args.output.write_text(document)
    else:
        print(document, end="")
