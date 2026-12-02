"""Read the same static weapon surfaces and socket coordinates used by the game importer."""
from functools import lru_cache
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess

from export_canyon_nav import iter_glb_triangles


def mesh_triangles(path, origin_cm=(0., 0., 0.), name=None):
    """Yield chassis-space triangle triples. These rigid exports bake transforms into their vertices."""
    x, y, z = origin_cm
    found = False
    for mesh, coordinates, indices in iter_glb_triangles(Path(path)):
        if name is not None and mesh != name:
            continue
        found = True
        points = [(coordinates[i]*100.+x, coordinates[i+2]*100.+y, coordinates[i+1]*100.+z)
                  for i in range(0, len(coordinates), 3)]
        for a, b, c in zip(indices[::3], indices[1::3], indices[2::3]):
            yield points[a], points[b], points[c]
    if not found:
        raise ValueError(f"missing fitted geometry {name or ''} in {path}")


@lru_cache(maxsize=1)
def pulse_housings(root):
    """The game seats these special LPL models ahead of ordinary native Timber Wolf or Victor guns."""
    assets = root / "Content/LocalPlaytests/LargePulse2017"
    cache = root / "Saved/CanyonAI2017/donors/large_pulse_geometry.json"
    rows = (root / "Source/MechPrototype/RangeLargePulseStudy.h").read_text()
    stations = re.findall(r'\{(-?\d+), P::(\w+), (true|false), "(SM_\w+)", \{([^}]+)\}\}', rows)
    if not stations:
        raise ValueError("no game large-pulse station definitions")
    packages = {name: assets / f"{name}.uasset" for _, _, _, name, _ in stations}
    required = [assets / f"{name}.uasset" for name in re.findall(r'TEXT\("(\w+)"\)', rows.split("inline bool Installed()",1)[1].split("return true",1)[0])]
    if not all(p.is_file() for p in [*packages.values(), *required]):
        return {}, {}
    digests = {name: hashlib.sha256(path.read_bytes()).hexdigest() for name, path in packages.items()}
    def current():
        if not cache.exists():
            return None
        records = json.loads(cache.read_bytes())
        return records if {name: row["asset_sha256"] for name, row in records.items()} == digests else None
    records = current()
    if records is None:
        project = root / "MechPrototype.uproject"
        engine = json.loads(project.read_bytes())["EngineAssociation"]
        win_dir = Path(os.environ.get("ProgramFiles", "/mnt/c/Program Files"))
        editor = Path(os.environ.get("CANYON_UNREAL_EDITOR", win_dir / "Epic Games" / f"UE_{engine}"
                                     / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"))
        if not editor.is_file():
            raise ValueError(f"set CANYON_UNREAL_EDITOR to export installed large-pulse assets to {cache}")
        def editor_path(p):
            if os.name == "posix" and editor.suffix.lower() == ".exe":
                return subprocess.check_output(["wslpath", "-w", str(p.resolve())], text=True).strip()
            return str(p.resolve())
        script = root / "tools/mech-ai/export_canyon_pulse_geometry.py"
        subprocess.run([str(editor), editor_path(project), "-run=pythonscript", f"-script={editor_path(script)}",
                        "-EnablePlugins=PythonScriptPlugin,ProceduralMeshComponent", "-NullRHI", "-unattended", "-nosound",
                        "-NoSplash", "-nop4"], check=True)
        records = current()
        if records is None:
            raise ValueError(f"the Unreal editor did not export matching pulse geometry to {cache}")
    port_enum = (root / "Source/MechPrototype/TimberWolfMounts.h").read_text().split("enum class EPort {", 1)[1].split("}", 1)[0]
    ports = [name.strip() for name in port_enum.split(",")]
    tbr, victor = {}, {}
    for mount, port, left, name, coords in stations:
        origin = tuple(float(v) for v in coords.split(","))
        source = records[name]
        tip = tuple(o + d for o, d in zip(origin, source["exit"]))
        triangles = []
        for part in source["parts"]:
            vertices = [tuple(o + v for o, v in zip(origin, xyz)) for xyz in part["vertices"]]
            indices = part["indices"]
            triangles.extend(tuple(v for idx in indices[i:i+3] for v in vertices[idx]) for i in range(0, len(indices), 3))
        record = dict(name=name, tip=tip, triangles=triangles)
        if mount == "-1":
            tbr[ports.index(port), left == "true"] = record
        else:
            victor[int(mount)] = record
    return tbr, victor


def write_fitted_library(out, root):
    """Store each replacement weapon's collision once. Fitted stations share immutable BVHs at runtime."""
    source = root / "ArtSource/Weapons/Weapons.glb"
    with source.open("rb") as f:
        header = f.read(20)
        magic, version, _, size, tag = struct.unpack("<4sIII4s", header)
        if (magic, version, tag) != (b"glTF", 2, b"JSON"):
            raise ValueError(f"invalid weapons glTF {source}")
        gltf = json.loads(f.read(size))
    assets = {}
    for node in gltf["nodes"]:
        if "mesh" in node:
            name = node["name"]
            sockets = json.loads(node["extras"]["Fitting"])["sockets"]
            assets[name] = (source, name, sockets)
    # The game assigns the archived proxy as the complex collision mesh, even when its render LOD differs.
    stock = root / "Saved/StockWeapons"
    report = stock / "StockWeapons.json"
    installed = {p.stem for p in (root / "Content/LocalPlaytests/StockWeapons").glob("SM_*.uasset")}
    if installed:
        if not report.is_file():
            raise ValueError(f"missing collision source for the installed stock weapons: {report}")
        exported = {name: mesh for weapon in json.loads(report.read_bytes())["weapons"]
                    for name, mesh in weapon["meshes"].items()}
        missing = installed - exported.keys()
        if missing:
            raise ValueError(f"installed stock weapon collision is missing from {report}: {sorted(missing)}")
        for name in sorted(installed):
            model = exported[name]
            proxy = model["collision"]["mesh"]
            assets[name] = (stock / f"{proxy}.glb", proxy, model["fitting"]["sockets"])
    out.write(b"FITS" + struct.pack("<I", len(assets)))
    for name, (path, mesh, sockets) in sorted(assets.items()):
        encoded = name.encode("utf-8")
        out.write(struct.pack("<I", len(encoded)) + encoded)
        exit_point = sockets["Exit"]
        tubes = [sockets[k] for k in sorted(sockets) if k.startswith("Tube_")]
        out.write(struct.pack("<I", len(tubes)))
        for p in tubes:
            out.write(struct.pack("<3f", *(x-y for x,y in zip(p, exit_point))))
        faces = list(mesh_triangles(path, tuple(-x for x in exit_point), mesh))
        out.write(struct.pack("<I", len(faces)))
        for tri in faces:
            out.write(struct.pack("<9f", *tri[0], *tri[1], *tri[2]))
    # Non-stock Victor housings have individual rotations, already measured against its live skeleton.
    seat_file = root / "Source/MechPrototype/VictorStockWeaponSeats.inl"
    seats = []
    for row in seat_file.read_text().splitlines():
        if row.startswith("{"):
            match = re.fullmatch(r'\{(\d+), (\d+), TEXT\("(\w+)"\), TEXT\("\w+"\), FVector\([^)]+\), FQuat\(([^)]+)\)\},', row)
            if not match:
                raise ValueError(f"invalid Victor fitted station in {seat_file}: {row}")
            mount, item, mesh, rotation = match.groups()
            if mesh in assets:
                seats.append((int(mount), int(item), mesh.encode("utf-8"), [float(x) for x in rotation.split(",")]))
    out.write(struct.pack("<I", len(seats)))
    for mount, item, name, rotation in seats:
        out.write(struct.pack("<HII", mount, item, len(name)) + name + struct.pack("<4f", *rotation))
    return len(assets)
