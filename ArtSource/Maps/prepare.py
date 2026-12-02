"""Prepare one original 2017 combat world for Scripts/Import2017Map.py."""

import argparse
from collections import defaultdict
from contextlib import ExitStack
from io import BytesIO
import json
import math
from pathlib import Path
import re
from tempfile import TemporaryDirectory
from zipfile import ZipFile

import numpy as np
from PIL import Image

from archive import approved_record, index, xml
from scene import Library, retail_scenery, scenery, vector
import retail_environment as env
from terrain import Terrain, cover_image
import water


def sites_for(mission, chart, terrain, origin):
    sites, drops, targets, starts = {}, defaultdict(list), [], []

    def add(name, pos, heading, entity):
        if name in sites:
            raise ValueError(f"Duplicate survey socket: {name}")
        cm = ((np.asarray(pos) - origin) * 100)[[1, 0, 2]]
        ground = terrain.elevation(*pos[:2]) if all(0 <= v < terrain.size for v in pos[:2]) else None
        sites[name] = dict(
            cm=cm.round(4).tolist(), yaw=round(heading, 6), cry_m=list(pos), terrain_m=ground, entity=entity
        )

    for e in mission.findall("./Objects/Entity"):
        kind, layer, name = e.get("EntityClass"), e.get("Layer", "").lower(), e.get("Name", "")
        if kind not in ("MWOSpawnPoint", "MechSpawner", "MWCapturePoint") or not e.get("Pos"):
            continue
        props = e.find("Properties")
        if props is not None and props.get("bEnabled") == "0":
            continue
        p = vector(e.get("Pos"))
        w, x, y, z = vector(e.get("Rotate", "1,0,0,0"))
        yaw = math.degrees(math.atan2(2 * (x * y - w * z), 1 - 2 * (x * x + z * z)))
        args = (p, yaw, name)
        if kind == "MechSpawner" and layer == "traininggrounds":
            suffix = re.search(r"(\d+)$", name)
            targets.append((int(suffix[1]) if suffix else 0, int(e.get("EntityId")), args))
        elif kind == "MWCapturePoint" and layer == "conquest" and props is not None and props.get("sName"):
            add(props.get("sName"), *args)
        elif kind == "MWOSpawnPoint":
            if layer == "traininggrounds":
                starts.append(args)
            elif props is not None:
                team = int(props.get("teamId", "-1"))
                lance = int(props.get("lanceId", "-1"))
                if lance == 100 and name.lower().startswith("dropship_"):
                    add("Auxiliary_" + name, *args)
                    continue
                if team not in (0, 1) or lance not in (0, 1, 2):
                    raise ValueError(f"Unknown team or lance on {name}")
                group = f"Drop_{layer.title()}_{'AB'[team]}_{('Alpha', 'Bravo', 'Charlie')[lance]}"
                drops[group].append((int(e.get("EntityId")), args))
    if len(starts) != 1 or not targets:
        raise ValueError("This level needs an authored Testing Grounds pilot and targets")
    add("PilotStart", *starts[0])
    add("TrainingStart", *starts[0])
    for i, (_, _, args) in enumerate(sorted(targets), 1):
        add(f"TrainingTarget{i}", *args)
    for group, rows in drops.items():
        for i, (_, args) in enumerate(sorted(rows), 1):
            add(f"{group}_{i}", *args)
    lo, hi = float(np.min(terrain.z)), float(np.max(terrain.z))
    add("ChartSW", [float(chart.get("startX")), float(chart.get("startY")), lo], 0, "MiniMap")
    add("ChartNE", [float(chart.get("endX")), float(chart.get("endY")), hi], 0, "MiniMap")
    return sites


def ground_images(level, level_paths, shared, shared_paths, slug, lib, folder):
    data = xml(level, level_paths, "leveldata.xml")
    chart = xml(shared, shared_paths, f"levels/{slug}/{slug}.xml").find("MiniMap")
    if chart is None:
        raise ValueError("Missing original minimap bounds")
    chartkey = f"levels/{slug}/{chart.get('Filename')}".lower()
    with Image.open(BytesIO(shared.read(shared_paths[chartkey]))) as im:
        im.convert("RGB").transpose(Image.Transpose.ROTATE_90).save(
            folder / "Textures/T_Chart.png", compress_level=2
        )
    cover = cover_image(level.read(level_paths["terrain/cover.ctc"]))
    cover.save(folder / "Textures/T_Cover.png", compress_level=2)
    layers = {}
    for layer in data.findall("./SurfaceTypes/SurfaceType"):
        name = layer.get("Name").lower()
        entries = lib.material(name)
        if not entries:
            raise ValueError("Missing terrain material " + name)
        rec = next((s for s in entries if s["name"].lower() == "z"), entries[0])
        key = lib.texture(rec["maps"].get("Diffuse", ""))
        tex = lib.export_texture(key)
        avg = [1.0, 1.0, 1.0]
        if tex:
            with Image.open(folder / "Textures" / (tex + ".png")) as im:
                avg = (np.asarray(im.convert("RGB").resize((32, 32))).mean(axis=(0, 1)) / 255).tolist()
        layers[f"Ground{int(layer.get('SurfaceTypeID')):02d}"] = dict(
            material=name, image=tex, tile=rec["tile"], mean_srgb=avg
        )
    return chart, layers, cover.width


def lighting(mission, lib, folder, origin):
    src, _ = env.read_mission(mission)
    val = src["values"]
    authored = src["environment"]["Lighting"]
    sun = env.sun_direction(src["hours"], float(authored["SunRotation"]), float(authored["Longitude"]))
    travel = -env.to_unreal(sun)
    sun_peak = max(val["Sun color"]) * val["Sun color multiplier"]
    exposure = env.SUN_INTENSITY / (math.pi * sun_peak) if sun_peak > 0 else 1.0
    sky = np.array(val["Sky color"]) * val["Sky color multiplier"] * exposure
    probe = next((p for p in src["probes"] if p["active"] and p["cubemap"]), None)
    view_distance = float(src["environment"].get("Fog", {}).get("ViewDistance", 0))
    fog = env.height_fog(val, exposure, probe, view_distance)
    fog["height_unreal_cm"] = (fog["height_mwo"] - origin[2]) * 100.0
    result = dict(
        hours=src["hours"],
        sun_pitch=math.degrees(math.asin(float(travel[2]))),
        sun_yaw=math.degrees(math.atan2(float(travel[1]), float(travel[0]))),
        sun=val["Sun color"],
        sun_power=val["Sun color multiplier"],
        sun_intensity=env.SUN_INTENSITY if sun_peak > 0 else 0.0,
        sky=sky.tolist(),
        fog=fog,
        ocean=src["environment"].get("Ocean", {}),
        ocean_fog_color=val["Ocean fog color"],
        probe=None,
    )
    if probe and (key := lib.texture(probe["cubemap"])):
        try:
            faces, disc = env.read_probe(lib.raw(key))
            if disc.any() and (~disc).any():
                ceiling = np.percentile(faces[~disc].max(axis=-1), 99.9)
                faces = np.where(
                    disc[..., None],
                    faces / np.maximum(faces.max(axis=-1, keepdims=True), 1e-9) * ceiling,
                    faces,
                )
            dirs, weight = env.unreal_longlat_directions(1024, 512)
            colors = env.lookup(faces, dirs)
            upward = np.maximum(0.0, dirs[:, 2]) * weight
            mean = np.average(colors, axis=0, weights=upward)
            scale = float(sky @ env.LUMA) / max(float(mean @ env.LUMA), 1e-9)
            colors = (colors * scale).reshape(512, 1024, 3)
            env.write_hdr(folder / "Textures/T_Ambient.hdr", colors)
            result["probe"] = key
        except ValueError as error:
            result["probe_unsupported"] = str(error)
    return result


def prepare(game, slug, root):
    record = approved_record(game, slug)
    world = re.sub(r"[^A-Za-z0-9]", "", record["name"]) + "2017"
    if slug == "canyonnetwork":
        raise ValueError("Use the dedicated private Canyon importer for the default world")
    root.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=root, prefix="preparing-") as temporary, ExitStack() as stack:
        folder = Path(temporary)
        (folder / "Geometry").mkdir()
        (folder / "Textures").mkdir()
        level = stack.enter_context(ZipFile(game / "Levels" / slug / "level.pak"))
        shared = stack.enter_context(ZipFile(game / "GameData.pak"))
        paths = index(level)
        mission = xml(level, paths, "mission_mission0.xml")
        raw = level.read(paths["terrain/terrain.dat"])
        terrain = Terrain(raw)
        origin = np.array([terrain.size / 2, terrain.size / 2, math.floor(float(np.median(terrain.z)))])
        library = Library(game, level, folder, stack)
        chart, layers, cover_size = ground_images(level, paths, shared, index(shared), slug, library, folder)
        sites = sites_for(mission, chart, terrain, origin)
        if slug == "forestcolony":
            import forest_landings

            forest_landings.annotate(sites)
        tiles, total = terrain.write_tiles(folder / "Geometry", origin, retail_scenery.write_glb)
        print(
            f"{slug}: {total:,} native ground triangles in {len(tiles)} tiles, {len(sites)} survey sockets",
            flush=True,
        )
        sky = lighting(mission, library, folder, origin)
        water_surface = water.export(raw, terrain, origin, sky, library, folder)
        scene = scenery(mission, raw, terrain, origin, library, folder)
        survey = dict(
            schema=1,
            source=record,
            world=world,
            origin_m=origin.tolist(),
            extent_m=terrain.size,
            sample_m=terrain.unit,
            height_range_m=[float(terrain.z.min()), float(terrain.z.max())],
            ocean_m=terrain.sea,
            sites=sites,
            ground=dict(
                meshes=tiles,
                files=sorted(p.name for p in (folder / "Geometry").glob("Terrain_*.glb")),
                triangles=total,
                layers=layers,
                cover_size=cover_size,
            ),
            lighting=sky,
            water=water_surface,
            scene=scene,
        )
        if slug == "forestcolony":
            import forest_decals
            import forest_environment

            forest_environment.prepare(mission, terrain, origin, library, folder, sky, water_surface)
            survey["decals"] = forest_decals.export(raw, terrain.object_tree, origin, library)
        (folder / "Survey.json").write_text(json.dumps(survey, allow_nan=False, separators=(",", ":")) + "\n")
        if slug == "forestcolony":
            import forest_cliffs
            import forest_foliage
            import forest_wreck
            import forest_ground

            forest_ground.prepare(game, folder)
            forest_foliage.prepare(game, folder)
            forest_cliffs.prepare(game, folder)
            forest_wreck.prepare(game, folder)
        dest = root / world
        if dest.exists():
            old = dest / "Survey.json"
            if not old.exists() or json.loads(old.read_text()).get("world") != world:
                raise ValueError(f"Unrecognized output directory {dest}")
            backup = folder.parent / (folder.name + "-old")
            dest.rename(backup)
            try:
                folder.rename(dest)
            except OSError:
                backup.rename(dest)
                raise
            import shutil

            shutil.rmtree(backup)
        else:
            folder.rename(dest)
        print(
            f"Wrote {len(scene['prototypes'])} instanced prototypes and {len(scene['materials'])} materials to {dest}",
            flush=True,
        )
    return dest


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game", type=Path)
    ap.add_argument("level", help="Original archive directory ID, e.g. causticvalley")
    ap.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[2] / "Saved/NativeMaps2017")
    args = ap.parse_args()
    prepare(args.game, args.level, args.output)
