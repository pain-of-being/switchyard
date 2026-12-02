"""Read the bind landmarks and physical surfaces for the October CTF-3D refit."""
from collections import Counter
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "DragonSlayer"))
import cryfile


BASE = "objects/mechs/cataphract/"
REGIONS = ("centre_torso", "head", "left_arm", "right_arm", "left_leg", "right_leg", "left_torso", "right_torso")
# Per-section item IDs and measured 2017 helper bindings for the study fit.
FIT = {
    "left_torso": ("1009", "ctf_left_torso_ppc_eh1", "CTF_LT_PPC", "Side_L"),
    "right_torso": ("1009", "ctf_right_torso_ppc_eh1", "CTF_RT_PPC", "Side_R"),
    "right_arm": ("1019", "ctf_right_arm_forearm_ac5_bh1", "CTF_RA_AC5", "Forearm_R"),
}
MUZZLES = {attachment: (name, parent) for _, attachment, name, parent in FIT.values()}


def chassis(vertices):
    return np.asarray(vertices)[..., [1, 0, 2]] * 100.0


def semantic(native, region):
    if native == "Bip01 Pelvis":
        return "Pelvis"
    if native in ("Bip01 Spine2", "COCKPIT"):
        return {"left_torso": "Side_L", "right_torso": "Side_R", "head": "Cockpit"}.get(region, "Torso")
    _, side, part = native.split()
    return {"UpperArm": "UpperArm", "Forearm": "Forearm", "Thigh": "Thigh", "Calf": "Shin", "Foot": "Foot"}[part] + "_" + side


def native_joints(bones):
    joints = {}

    def add(name, parent, source):
        joints[name] = dict(parent=parent, cm=chassis(bones[source][:, 3]).tolist(), source=source)

    add("Root", None, "Bip01")
    add("Pelvis", "Root", "Bip01 Pelvis")
    add("Torso", "Pelvis", "Bip01 Spine2")
    add("Cockpit", "Torso", "COCKPIT")
    for side, exhaust in (("L", "jet1_l"), ("R", "jet2_l")):
        add("Side_" + side, "Torso", "Bip01 " + side + " Clavicle")
        add("Pod_" + side, "Side_" + side, "Bip01 " + side + " Clavicle")
        add("Exhaust_" + side, "Torso", exhaust)
        parent = "Torso"
        for name in ("UpperArm", "Forearm", "Hand"):
            add(name + "_" + side, parent, f"Bip01 {side} {name}")
            parent = name + "_" + side
        parent = "Pelvis"
        for name, source in (("Thigh", "Thigh"), ("Shin", "Calf"), ("Hock", "Foot"), ("Foot", "Foot")):
            # This Cataphract has one rigid native calf ending at the ankle.
            add(name + "_" + side, parent, f"Bip01 {side} {source}")
            parent = name + "_" + side
    return joints


def chr_proxies(blob):
    chunks = {kind: (offset, size) for kind, _, offset, size in cryfile.chunks(blob).values()}
    offset, size = chunks[cryfile.BONES]
    physics_names = {}
    for start in range(offset + 48, offset + size, 584):
        ident = struct.unpack_from("<i", blob, start + 4)[0]
        if ident >= 0:
            physics_names[ident] = cryfile.cstring(blob[start + 312:start + 568])
    offset, size = chunks[0xACDC0003]
    cur = offset + 16
    count, = struct.unpack_from("<I", blob, cur)
    cur += 4
    for _ in range(count):
        ident, nv, ni, nf = struct.unpack_from("<4I", blob, cur)
        cur += 16
        if ni != 3 * nf:
            raise ValueError("Unexpected CHR triangle count")
        pos = np.frombuffer(blob, "<f4", 3 * nv, cur).reshape(-1, 3)
        cur += 12 * nv
        tri = np.frombuffer(blob, "<u2", ni, cur).reshape(-1, 3)
        cur += 2 * ni
        ids = np.frombuffer(blob, "B", nf, cur)
        cur += nf
        yield physics_names[ident], pos, tri, ids
    if cur != offset + size:
        raise ValueError("Unexpected compiled physics tail")


def attachment_proxies(model):
    for node in model.nodes.values():
        if not node["name"].lower().startswith("$physics_proxy"):
            continue
        meta = model.ch[node["object"]][2]
        for ref in filter(None, struct.unpack_from("<4i", model.b, meta + 108)):
            kind, _, offset, size = model.ch[ref]
            buf = memoryview(model.b)[offset + 16:offset + size]
            version, = struct.unpack_from("<I", buf, 24)
            geometry, = struct.unpack_from("<I", buf, 92)
            if kind != cryfile.PHYS or (version, geometry, bytes(buf[112:114])) != (1, 1, b"\x00\x00"):
                raise ValueError("Unexpected attachment physics serialization")
            nv, nf = struct.unpack_from("<2I", buf, 96)
            cur = 114
            pos = np.frombuffer(buf, "<f4", nv * 3, cur).reshape(-1, 3)
            cur += 12 * nv
            tri = np.frombuffer(buf, "<u2", nf * 3, cur).reshape(-1, 3)
            cur += 6 * nf
            fallback, = struct.unpack_from("<I", buf, 80)
            ids = np.frombuffer(buf, "B", nf, cur + 1) if buf[cur] else np.full(nf, fallback)
            # Serialized physical vertices already include the CGF node transform.
            yield pos, tri, ids


def fitted_parts(variant, hardpoints, weapons):
    mount_types = {"Ballistic": "0", "Energy": "1"}
    for comp in variant.find("ComponentList"):
        yield from (a.get("AName") for a in comp.iter("Attachment"))
        selected = FIT.get(comp.get("Name"))
        if selected:
            item, attachment, _, _ = selected
            weapon = weapons[item]
            category = mount_types[weapon.find("WeaponStats").get("type")]
            aliases = weapon.get("HardpointAliases").split(",")
            compatible = [a.get("AName") for port in comp.findall("Hardpoint") if port.get("Type") == category
                          for a in hardpoints[port.get("ID")].iter("Attachment") if a.get("search") in aliases]
            if attachment not in compatible:
                raise ValueError(f"{attachment} does not accept item {item} on {comp.get('Name')}")
            yield attachment


def read(game):
    mech = cryfile.Pak(game / "mechs/cataphract.pak")
    data = cryfile.Pak(game / "GameData.pak")
    try:
        source = mech.read(BASE + "body/cataphract.chr")
        bones = {b["name"]: b["world"] for b in cryfile.bones(source)}
        joints = native_joints(bones)
        def xml(member):
            return ET.fromstring(mech.read(BASE + member))
        materials = [m.get("SurfaceType").removeprefix("mat_mech_") for m in xml("body/cataphract.mtl").find("SubMaterials")]
        cdf = {a.get("AName"): a for a in xml("cataphract.cdf").iter("Attachment")}
        hard = {h.get("id"): h for h in xml("cataphract-hardpoints.xml").iter("Hardpoint")}
        weapons = {w.get("id"): w for w in ET.fromstring(data.read("libs/items/weapons/weapons.xml")).iter("Weapon")}
        mdf = xml("ctf-3d.mdf")
        counts = Counter()
        pieces = []

        def record(kind, part, bone, pos, tri, ids):
            if not np.isfinite(pos).all() or tri.max() >= len(pos):
                raise ValueError(f"Invalid physical mesh for {part}")
            counts[kind + "_proxies"] += 1
            counts[kind + "_triangles"] += len(tri)
            for ident in np.unique(ids):
                label = materials[ident]
                region = label.removesuffix("_rear")
                unique, indices = np.unique(tri[ids == ident].ravel(), return_inverse=True)
                pieces.append(dict(source=part, bone=semantic(bone, region), surface=label,
                                   region=REGIONS.index(region), rear=label.endswith("_rear"),
                                   vertices=chassis(pos[unique]).round(5).tolist(), indices=indices.tolist()))

        for name, pos, tri, ids in chr_proxies(source):
            mat = bones[name]
            record("chr", name, name, pos @ mat[:, :3].T + mat[:, 3], tri, ids)
        eye = cdf["cockpit"]
        def vec(raw):
            return np.array([float(v) for v in raw.split(",")])
        epos = vec(eye.get("Position")) + cryfile.quaternion_matrix(*vec(eye.get("Rotation"))) @ vec(mdf.find("Cockpit").get("ViewOffset"))
        joints["CTF_Eye"] = dict(parent="Cockpit", cm=chassis(epos).tolist(), source="cockpit + MDF ViewOffset")
        for part in fitted_parts(mdf, hard, weapons):
            att = cdf[part]
            rotation = cryfile.quaternion_matrix(*vec(att.get("Rotation")))
            translation = vec(att.get("Position"))
            model = cryfile.Model(mech.read(att.get("Binding")))
            if part in MUZZLES:
                joint, parent = MUZZLES[part]
                helper = next(i for i, n in model.nodes.items() if n["name"].lower() == "fire")
                basis, tip = model.node_matrix(helper)
                # Source basis is in the original right/forward/up frame. Transform
                # its orientation relative to component axes when writing glTF.
                joints[joint] = dict(parent=parent, cm=chassis(rotation @ tip + translation).tolist(),
                                     helper_rotation=(rotation @ basis.T).tolist(), source=part + ":fire")
            for pos, tri, ids in attachment_proxies(model):
                record("fitted", part, att.get("BoneName"), pos @ rotation.T + translation, tri, ids)
        if (counts["chr_proxies"], counts["chr_triangles"]) != (12, 920) or not counts["fitted_triangles"]:
            raise ValueError(f"Unexpected source build or fit: {counts}")
        if not set(v[0] for v in MUZZLES.values()).issubset(joints):
            raise ValueError("Missing a fitted muzzle")
        eyes = np.concatenate([p["vertices"] for p in pieces if p["surface"] == "head"])
        head_center = (eyes.min(0) + eyes.max(0)) / 2
        targets = [chassis(bones[n][:, 3]).tolist() if n else head_center.tolist()
                   for n in ("target01", None, "target04", "target05", "target06", "target07", "target03", "target02")]
        return dict(joints=joints, targets=targets, counts=dict(counts), pieces=pieces)
    finally:
        mech.zip.close()
        data.zip.close()
