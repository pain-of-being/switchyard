"""Split the approved cabin's three drawn nodes without changing donor vertex attributes or neutral placement."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np

from exterior_fairing import Glb, SAVED, Source, write_slot

REFERENCE = "1748105febfd8195c6aecf955a8ed9778a74f02d468192c58f3b16f84380c737"
PARTS = {
    "Cabin": ("SM_TimberWolfCockpitShell", None),
    "control_joystick": ("SM_TimberWolfJoystick", "Control_Joystick"),
    "control_throttle": ("SM_TimberWolfThrottle", "Control_Throttle"),
}


def split_controls(directory):
    full = directory / "SM_TimberWolfCockpit.glb"
    if hashlib.sha256(full.read_bytes()).hexdigest() != REFERENCE:
        raise ValueError("Expected the approved October 2017 Timber Wolf cabin")
    source = Source(full)
    # glTF metres (forward, up, right) to Unreal centimetres (forward, right, up).
    axes = np.eye(3)[[0, 2, 1]]
    records = {}
    sockets = {}
    for node, world in source.scene_meshes():
        name, socket = PARTS[node["name"]]
        writer = Glb("Switchyard October 2017 Timber Wolf pilot controls")
        original = source.doc["meshes"][node["mesh"]]["primitives"]
        materials, primitives = [], []
        for index, prim in enumerate(original):
            materials.append({"name": source.doc["materials"][prim["material"]]["name"]})
            primitives.append(write_slot(writer, index, [source.geometry(prim)]))
        if socket:
            # Leave these vertices in their original joint space. The shell socket supplies the rest transform.
            nodes = [{"name": name, "mesh": 0}]
            basis = axes @ world[:3, :3] @ axes.T
            sockets[socket] = {"location_cm": (100. * axes @ world[:3, 3]).tolist(),
                               "forward": basis[:, 0].tolist(), "up": basis[:, 2].tolist()}
        else:
            root = source.doc["nodes"][source.doc["scenes"][0]["nodes"][0]]
            nodes = [dict(root, children=[1]), dict(node, mesh=0)]
        output = directory / (name + ".glb")
        writer.save(output, nodes, [{"name": name, "primitives": primitives}], materials, [0], scene_name=name)

        # Reopen the actual bytes and check neutral triangles, UVs, normals, tangent handedness and vertex colours.
        split = Source(output)
        [(split_node, relative)] = list(split.scene_meshes())
        neutral = world @ relative if socket else relative
        if not np.allclose(neutral, world, rtol=0., atol=1e-10):
            raise ValueError(f"{name} no longer reconstructs its donor transform")
        for old, new in zip(original, split.doc["meshes"][split_node["mesh"]]["primitives"], strict=True):
            oa, oi = source.geometry(old)
            na, ni = split.geometry(new)
            if oa.keys() != na.keys() or not np.array_equal(oi, ni) or any(not np.array_equal(oa[k], na[k]) for k in oa):
                raise ValueError(f"{name} no longer matches the donor mesh")
        records[name] = {"sha256": hashlib.sha256(output.read_bytes()).hexdigest(),
                         "triangles": sum(source.doc["accessors"][p["indices"]]["count"] // 3 for p in original)}
    if records.keys() != {name for name, _ in PARTS.values()}:
        raise ValueError("Expected the shell and both donor controls")
    manifest = {"source_sha256": REFERENCE, "meshes": records, "sockets": sockets}
    (directory / "ControlsManifest.json").write_bytes((json.dumps(manifest, indent=2) + "\n").encode("utf-8"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", default=SAVED)
    split_controls(parser.parse_args().directory)
