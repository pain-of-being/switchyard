"""Bake independent bush meshes and instances from the October 2017 Canyon mission.

Run after the regular ClassicCanyon2017 mission scenery export. The models use the
same LOD, material slots and UVs as its static tiles. Their pivots stay at the
authored plant origins so the game can tip them without detaching their roots.
BreakableFloraCollision.glb holds the six matching full-model collision proxies.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import zipfile

import numpy as np

import retail_dressing as dressing
import retail_materials as textured
import retail_scenery as scenery
import retail_terrain as terrain


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "Saved/ClassicCanyon2017/MissionScenery"


def read_plants(game):
    archive = game / "Levels/canyonnetwork/level.pak"
    with archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != terrain.CLASSIC_LEVEL_HASH:
            raise ValueError("Expected the October 2017 Canyon level")
    with zipfile.ZipFile(archive) as level:
        dat = level.read("terrain/terrain.dat")
        _, tree = terrain.sectors(dat)
        mission, _, _ = dressing.mission_placements(level)
        plants = [p for p in mission if p["group"] == "Flora" and p["kind"] == "MWBreakable"]
        plants.extend(dressing.groundcover_placements(dat, tree))

    # A mixed export could otherwise replace the wrong set of baked tiles in game.
    manifest = json.loads((SOURCE / "Mission_manifest.json").read_text())
    expected = [p for p in manifest if p["group"] in ("Flora", "Groundcover")]
    if len(plants) != len(expected):
        raise ValueError("The source level and plant manifest have different counts")
    for plant, record in zip(plants, expected):
        point = scenery.to_gltf(plant["position"][None])[0]
        if plant["model"] != record["model"] or not np.allclose(point, record["position"], atol=.00051, rtol=0.):
            raise ValueError("The source level and plant manifest disagree")
    return plants


def mesh_name(path):
    return "SM_CF_" + Path(path).stem


def bake_models(game, plants, dest):
    slots = json.loads((SOURCE / "Materials.json").read_text())["slots"]
    slot_for_part = {part.split(" ")[0]: slot for slot, spec in slots.items() for part in spec["sources"]}
    models = {}
    proxies = {}
    breakable = {plant["model"] for plant in plants if plant["group"] == "Flora"}
    for path in sorted({p["model"] for p in plants}):
        for archive in scenery.MODEL_PAKS:
            with zipfile.ZipFile(game / archive) as pak:
                paths = {s.lower().replace("\\", "/"): s for s in pak.namelist()}
                if path not in paths:
                    continue
                lod = path[:-4] + "_lod1.cgf"
                source = lod if lod in paths else path
                _, parts = textured.read_model(pak.read(paths[source]))
                if path in breakable:
                    points, faces = scenery.read_model(pak.read(paths[path]))["collision"]
                    proxies["SM_CFC_" + Path(path).stem] = {"Proxy": {"pos": points[:, [1, 2, 0]], "tri": faces}}
                break
        else:
            raise FileNotFoundError(path)
        by_slot = {}
        for i, (_, pos, normals, uv, triangles) in parts.items():
            key = slot_for_part[f"{source}#{i}"]
            soup = by_slot.setdefault(key, scenery.Soup())
            length = np.linalg.norm(normals, axis=1, keepdims=True)
            unit = np.where(length > 1.e-9, normals / np.maximum(length, 1.e-9), [0., 0., 1.])
            # Cry -> glTF is a cyclic axis change, with the plant pivot left at zero.
            soup.add(pos[:, [1, 2, 0]], triangles, unit[:, [1, 2, 0]], uv)
        models[mesh_name(path)] = {key: soup.part() for key, soup in by_slot.items()}

    report = json.loads((SOURCE / "Mission_report.json").read_text())["counts"]
    for group in ("Groundcover", "Flora"):
        triangles = sum(len(part["tri"]) for plant in plants if plant["group"] == group
                        for part in models[mesh_name(plant["model"])].values())
        if triangles != report[group + "Lite"]["triangles"]:
            raise ValueError(f"{group} triangle count differs from the existing landscape")
    materials = {slot: {} for model in models.values() for slot in model}
    scenery.write_glb(dest, models, materials)
    instances = sum(len(proxies["SM_CFC_" + Path(plant["model"]).stem]["Proxy"]["tri"])
                    for plant in plants if plant["group"] == "Flora")
    if instances != report["Collision"]["Flora"]:
        raise ValueError("The independent plant proxies differ from the static collision tiles")
    scenery.write_glb(dest.with_name("BreakableFloraCollision.glb"), proxies, {"Proxy": {}})


def instance(plant):
    # UE interchanges glTF's second and third axes. Relative to Cry this swaps X/Y
    # and reverses the sign of an upright yaw. Check reconstruction against every
    # original transform in case a later export introduces a different plant pose.
    order = [1, 0, 2]
    matrix = plant["rotation"][np.ix_(order, order)]
    scale = np.linalg.norm(matrix, axis=0)
    yaw = np.arctan2(matrix[1, 0], matrix[0, 0]) * .5
    z, w = np.sin(yaw), np.cos(yaw)
    if not np.allclose(dressing.quaternion_matrix(w, 0, 0, z) * scale, matrix, rtol=0., atol=1.e-7):
        raise ValueError(f"Unexpected plant rotation in {plant['name']}")
    location = (plant["position"] - scenery.ORIGIN)[order] * 100.
    return mesh_name(plant["model"]), *location, 0, 0, z, w, *scale


def bake(game):
    dest = SOURCE / "BreakableFlora.glb"
    plants = read_plants(game)
    bake_models(game, plants, dest)
    rows = [instance(plant) for plant in plants]
    csv_path = ROOT / "Content/CanyonAI/canyon_flora.csv"
    csv_path.parent.mkdir(exist_ok=True, parents=True)
    with csv_path.open("w", newline="", encoding="ascii") as table:
        writer = csv.writer(table, lineterminator="\n")
        writer.writerow("mesh x y z qx qy qz qw sx sy sz".split())
        writer.writerows((name, *(f"{n:.10g}" for n in transform)) for name, *transform in rows)
    print(f"Exported {len(set(row[0] for row in rows))} plant meshes and {len(rows)} instances")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    bake(parser.parse_args().game)
