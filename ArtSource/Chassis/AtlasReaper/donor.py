"""October 2017 AS7-D bind pivots, stock fire helpers and section collision in chassis centimetres."""
from pathlib import Path
import re
import sys
from types import SimpleNamespace
import xml.etree.ElementTree as ET

import numpy as np

CHASSIS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(CHASSIS / "DragonSlayer"))
sys.path.insert(0, str(CHASSIS / "StockPort"))
import cryfile
import hitboxes


BASE = "objects/mechs/atlas/"
REGIONS = hitboxes.REGIONS
HARDPOINT_TYPES = {"Ballistic": "0", "Energy": "1", "Missile": "2"}
# Physical slots on the selected variant. The stock LRM 20 feeds a ten-mouth housing.
# Each tuple gives the October item ID, our socket, its pose parent and the number of actual mouths.
MUZZLES = {
    "as7_right_torso_ac20_bh1": ("1000", "AS7_RT_AC20", "Side_R", 1),
    "as7_left_torso_missile10_mh1": ("1002", "AS7_LT_LRM20", "Side_L", 10),
    "as7_left_torso_missile6_mh2": ("1031", "AS7_LT_SRM6", "Side_L", 6),
    "as7_centre_torso_laser_eh1": ("1001", "AS7_CT_ML1", "Torso", 1),
    "as7_centre_torso_laser_eh2": ("1001", "AS7_CT_ML2", "Torso", 1),
    "as7_left_arm_forearm_laser_eh1": ("1001", "AS7_LA_ML", "Forearm_L", 1),
    "as7_right_arm_forearm_laser_eh1": ("1001", "AS7_RA_ML", "Forearm_R", 1),
}


def chassis(points):
    """Client XYZ metres (right, forward, up) to chassis XYZ cm (forward, right, up)."""
    return np.asarray(points)[..., [1, 0, 2]] * 100.0


def vector(text):
    return np.array([float(v) for v in text.split(",")])


def bind_joints(bones):
    joints = {}

    def add(name, parent, native):
        joints[name] = dict(parent=parent, cm=chassis(bones[native][:, 3]).tolist(), source=native)

    add("Root", None, "Bip01")
    add("Pelvis", "Root", "Bip01 Pelvis")
    add("Torso", "Pelvis", "Bip01 Spine2")
    add("Cockpit", "Torso", "COCKPIT")
    for side in ("L", "R"):
        prefix = f"Bip01 {side} "
        add("Side_" + side, "Torso", prefix + "Clavicle")
        add("UpperArm_" + side, "Torso", prefix + "UpperArm")
        add("Forearm_" + side, "UpperArm_" + side, prefix + "Forearm")
        add("Thigh_" + side, "Pelvis", prefix + "Thigh")
        add("Shin_" + side, "Thigh_" + side, prefix + "Calf")
        # The native calf runs all the way to the ankle. Hock and Foot coincide in the gait rig.
        add("Hock_" + side, "Shin_" + side, prefix + "Foot")
        add("Foot_" + side, "Hock_" + side, prefix + "Foot")
    return joints


def fitted_parts(mdf, loadout, hardpoints, weapons):
    """Resolve the actual loadout in file order against the variant's ordered hardpoint aliases."""
    components = {c.get("Name"): c for c in loadout.find("ComponentList")}
    parts = []
    selected = {}
    for component in mdf.find("ComponentList"):
        section = component.get("Name")
        parts.extend((section, a.get("AName")) for a in component.findall("Piece/Attachment"))
        ports = component.findall("Hardpoint")
        used = {h.get("ID"): 0 for h in ports}
        for item in components[section].findall("Weapon"):
            item_id = item.get("ItemID")
            weapon = weapons[item_id]
            category = HARDPOINT_TYPES[weapon.find("WeaponStats").get("type")]
            for port in ports:
                port_id = port.get("ID")
                slots = hardpoints[port_id].findall("WeaponSlot")
                if port.get("Type") != category or used[port_id] >= len(slots):
                    continue
                aliases = weapon.get("HardpointAliases").split(",")
                slot = slots[used[port_id]]
                match = next((a.get("AName") for a in slot if a.get("search") in aliases), None)
                if match:
                    used[port_id] += 1
                    selected[match] = item_id
                    parts.append((section, match))
                    break
            else:
                raise ValueError(f"No AS7-D {section} attachment for item {item_id}")
    if selected != {name: spec[0] for name, spec in MUZZLES.items()} or len({p for _, p in parts}) != len(parts):
        raise ValueError(f"Unexpected AS7-D stock fit: {selected}")
    return parts


def attachment_bone(native, section):
    if native == "COCKPIT":
        return {"head": "Cockpit", "left_torso": "Side_L", "right_torso": "Side_R"}.get(
            section.removesuffix("_rear"), "Torso"
        )
    if native.lower().endswith(" elbow"):
        return "Forearm_" + native.split()[1]
    return hitboxes.semantic_joint(native)


def add_muzzles(joints, part):
    _, socket, parent, count = MUZZLES[part.name]
    helpers = {}
    for index, node in part.model.nodes.items():
        match = re.fullmatch(r"fire(\d*)", node["name"].lower())
        if match:
            number = int(match.group(1) or "1")
            if number in helpers:
                raise ValueError(f"Duplicate fire helper {number} in {part.name}")
            helpers[number] = index
    if set(helpers) != set(range(1, count + 1)):
        raise ValueError(f"Unexpected fire helpers in {part.name}: {sorted(helpers)}")
    for number, index in sorted(helpers.items()):
        basis, tip = part.model.node_matrix(index)
        name = socket if number == 1 else f"{socket}_Tube{number:02d}"
        joints[name] = dict(parent=parent, cm=chassis(part.rotation @ tip + part.position).tolist(),
                            helper_rotation=(part.rotation @ basis.T).tolist(),
                            source=part.name + ":" + part.model.nodes[index]["name"])


def read(game, visible=None):
    """Return joints, targets, counts and physical pieces in the Cataphract study's manifest format."""
    game = Path(game)
    mech = cryfile.Pak(game / "mechs/atlas.pak")
    try:
        data = cryfile.Pak(game / "GameData.pak")
        try:
            loadout = ET.fromstring(data.read("libs/mechloadout/as7-d.xml"))
            weapons_xml = ET.fromstring(data.read("libs/items/weapons/weapons.xml"))
        finally:
            data.zip.close()
        mdf = ET.fromstring(mech.read(BASE + "as7-d.mdf"))
        cdf = ET.fromstring(mech.read(BASE + "atlas.cdf"))
        hardpoints_xml = ET.fromstring(mech.read(BASE + "atlas-hardpoints.xml"))
        cdf_by_name = {a.get("AName"): a for a in cdf.iter("Attachment")}
        hardpoints = {h.get("id"): h for h in hardpoints_xml.iter("Hardpoint")}
        weapons = {w.get("id"): w for w in weapons_xml.iter("Weapon")}
        chr_file = BASE + "body/atlas.chr"
        bones = {b["name"]: b["world"] for b in cryfile.bones(mech.read(chr_file))}
        joints = bind_joints(bones)
        cockpit = cdf_by_name["cockpit"]
        eye = vector(cockpit.get("Position")) + cryfile.quaternion_matrix(*vector(cockpit.get("Rotation"))) @ vector(
            mdf.find("Cockpit").get("ViewOffset")
        )
        joints["AS7_Eye"] = dict(parent="Cockpit", cm=chassis(eye).tolist(), source="cockpit + MDF ViewOffset")
        physical = []
        for section, name in fitted_parts(mdf, loadout, hardpoints, weapons):
            entry = cdf_by_name[name]
            native = entry.get("BoneName")
            part = SimpleNamespace(name=name, native=native, joint=attachment_bone(native, section),
                                   rotation=cryfile.quaternion_matrix(*vector(entry.get("Rotation"))),
                                   position=vector(entry.get("Position")), model=cryfile.Model(mech.read(entry.get("Binding"))))
            if visible is not None:
                visible(section, part)
            if name in MUZZLES:
                add_muzzles(joints, part)
            physical.append((part, True))
        hits = hitboxes.extract(mech, chr_file, BASE + "body/atlas.mtl", physical)
    finally:
        mech.zip.close()
    counts = dict(chr_proxies=hits["proxy_count"], chr_triangles=hits["body_triangles"],
                  fitted_proxies=sum(p["shapes"] for p in hits["attachments"]),
                  fitted_triangles=hits["triangles"] - hits["body_triangles"])
    if counts != dict(chr_proxies=14, chr_triangles=719, fitted_proxies=13, fitted_triangles=712):
        raise ValueError(f"Unexpected AS7-D collision build: {counts}")
    pieces = hits["pieces"]
    for p in pieces:
        native = p.pop("source_joint")
        p["source"] = p.pop("attachment", native)
        if p["bone"] not in joints:
            raise ValueError(f"Unbound collision group {p['source']}: {p['bone']}")
    return dict(joints=joints, targets=hits["targets"], counts=counts, pieces=pieces)
