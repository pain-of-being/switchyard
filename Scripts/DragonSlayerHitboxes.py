"""Read the original Victor collision proxies and per-triangle armor surfaces from victor.chr."""
from collections import defaultdict
from pathlib import Path
import argparse
import json
import struct
import xml.etree.ElementTree as ET
import zipfile


REGIONS = ("centre_torso", "head", "left_arm", "right_arm", "left_leg", "right_leg", "left_torso", "right_torso")
JOINTS = {"Bip01 Pelvis": "Pelvis", "Bip01 Spine": "Pelvis", "Bip01 Spine2": "Torso"}
for side in ("L", "R"):
    for native, rig in (("Thigh", "Thigh"), ("Calf", "Shin"), ("Foot", "Foot"),
                        ("UpperArm", "UpperArm"), ("Forearm", "Forearm")):
        JOINTS[f"Bip01 {side} {native}"] = f"{rig}_{side}"


def extract(game, chassis="victor"):
    with zipfile.ZipFile(game / f"mechs/{chassis}.pak") as archive:
        names = {n.lower(): n for n in archive.namelist()}
        body = f"objects/mechs/{chassis}/body/{chassis}"
        blob = archive.read(names[body + ".chr"])
        materials = ET.fromstring(archive.read(names[body + ".mtl"])).find("SubMaterials")
    if blob[:6] != b"CryTek" or struct.unpack_from("<I", blob, 12)[0] != 0x745:
        raise ValueError("Unsupported Victor skeleton format")
    table = struct.unpack_from("<I", blob, 16)[0]
    count = struct.unpack_from("<I", blob, table)[0]
    chunks = {kind: (offset, size) for kind, _, offset, _, size in
              struct.iter_unpack("<5I", blob[table + 4:table + 4 + count * 20])}
    offset, size = chunks[0xacdc0000]
    if (size - 48) % 584:
        raise ValueError("Unexpected compiled bone descriptor size")
    bones = {}
    targets = {}
    for start in range(offset + 48, offset + size, 584):
        name = blob[start + 312:start + 568].split(b"\0")[0].decode()
        physics = struct.unpack_from("<i", blob, start + 4)[0]
        matrix = struct.unpack_from("<12f", blob, start + 264)
        if physics >= 0:
            bones[physics] = (name, matrix)
        if name.startswith("target"):
            targets[name] = [round(matrix[i] * 100, 4) for i in (7, 3, 11)]
    offset, size = chunks[0xacdc0003]
    cursor = offset + 16
    count = struct.unpack_from("<I", blob, cursor)[0]
    cursor += 4
    pieces = []
    for _ in range(count):
        joint, nv, ni, nf = struct.unpack_from("<4I", blob, cursor)
        cursor += 16
        if ni != 3 * nf:
            raise ValueError("Invalid physical proxy index count")
        original, matrix = bones[joint]
        points = []
        for xyz in struct.iter_unpack("<3f", blob[cursor:cursor + nv * 12]):
            v = [sum(xyz[c] * matrix[r * 4 + c] for c in range(3)) + matrix[r * 4 + 3] for r in range(3)]
            points.append([round(v[i] * 100, 4) for i in (1, 0, 2)])
        cursor += nv * 12
        indices = struct.unpack_from(f"<{ni}H", blob, cursor)
        cursor += ni * 2
        grouped = defaultdict(list)
        for face, material in enumerate(blob[cursor:cursor + nf]):
            grouped[materials[material].get("SurfaceType").removeprefix("mat_mech_")].extend(indices[3 * face:3 * face + 3])
        cursor += nf
        for surface, faces in grouped.items():
            region = surface.removesuffix("_rear")
            bone = JOINTS[original]
            if original == "Bip01 Spine2":
                bone = {"left_torso": "Side_L", "right_torso": "Side_R", "head": "Cockpit"}.get(region, bone)
            unique = sorted(set(faces))
            remap = {idx: i for i, idx in enumerate(unique)}
            pieces.append(dict(source_joint=original, bone=bone, region=REGIONS.index(region),
                               surface=surface, rear=surface.endswith("_rear"),
                               vertices=[points[i] for i in unique], indices=[remap[i] for i in faces]))
    if cursor != offset + size or {p["region"] for p in pieces} != set(range(8)):
        raise ValueError("Incomplete Victor collision data")
    head = [v for p in pieces if p["region"] == 1 for v in p["vertices"]]
    head_center = [(min(axis) + max(axis)) / 2 for axis in zip(*head)]
    centers = [targets[name] if name else head_center for name in
               ("target01", None, "target04", "target05", "target06", "target07", "target03", "target02")]
    return dict(source=body + ".chr", targets=centers, proxy_count=count, triangles=sum(len(p["indices"]) // 3 for p in pieces), pieces=pieces)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path, help="Installed client Game directory")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = extract(args.game)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(data, separators=(",", ":")))
    print(f'{data["proxy_count"]} native proxies, {data["triangles"]} triangles, {len(data["pieces"])} armor sections/facings')
