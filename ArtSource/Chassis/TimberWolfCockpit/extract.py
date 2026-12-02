# /// script
# requires-python = ">=3.11,<3.12"
# dependencies = ["numpy==1.26.4", "pillow==13.0.0"]
# ///
"""Extract the October 2017 Timber Wolf Prime pilot cabin from a local MWO installation."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET

import numpy as np

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent))
from DragonSlayer import cryfile
from DragonSlayer.convert import TextureIndex, read_materials
from DragonSlayer.gltfwrite import ARRAY_BUFFER, FLOAT, Glb
from controls import PARTS, split_controls
from surfaces import CabinSurfaces

MODEL = "objects/mechs/timberwolf/"
MDF = MODEL + "tbr-prime.mdf"
CDF = MODEL + "timberwolf.cdf"
MESH_NAME = "SM_TimberWolfCockpit"
EYE_NAME = "PilotEye_1x"
# Optical reference from the approved 1x cabin. Gameplay camera settings remain independent.
VERTICAL_FOV = 60.0
REFERENCE_EYE_CM = [277.71, 0.0, 1229.17]
# Hash of the sorted archive-member manifest, including each entry's exact byte count and SHA-256.
OCTOBER_SOURCES = "91c0dd3ffd22fa7114c8ef68274971285e58ecb174f58151dcfb1dd7c34b170f"


def vector(text):
    return np.array([float(value) for value in text.split(",")])


def unit(vectors):
    return vectors / np.maximum(np.linalg.norm(vectors, axis=-1, keepdims=True), 1e-12)


def gltf_axes(vectors):
    return np.asarray(vectors)[..., [1, 2, 0]]


def chassis_cm(points):
    return (np.asarray(points)[..., [1, 0, 2]] * 100).round(5).tolist()


def bind(attachment):
    position = vector(attachment.attrib["Position"])
    quaternion = vector(attachment.attrib["Rotation"])
    return position, cryfile.quaternion_matrix(*quaternion), quaternion / np.linalg.norm(quaternion)


def gltf_node(attachment, name):
    position, _, q = bind(attachment)
    return dict(name=name, translation=gltf_axes(position).tolist(), rotation=[q[2], q[3], q[1], q[0]])


def verify_bone(attachment, bone):
    position, rotation, _ = bind(attachment)
    if np.linalg.norm(position - bone[:, 3]) >= .0001 or np.max(np.abs(rotation - bone[:, :3])) >= .0001:
        raise ValueError(f"{attachment.attrib['AName']} does not match its {attachment.attrib['BoneName']} bind pose")


def socket_frame(camera, parent):
    """Take the glTF camera's -Z forward / +Y up through the cabin binding into UE chassis space."""
    def rotate(q, v):
        t = 2 * np.cross(q[:3], v)
        return [a + q[3] * b + c for a, b, c in zip(v, t, np.cross(q[:3], t))]

    eye, forward, up = [0, 0, 0], [0, 0, -1], [0, 1, 0]
    for node in (camera, parent):
        q = node["rotation"]
        eye = [a + b for a, b in zip(rotate(q, eye), node["translation"])]
        forward, up = rotate(q, forward), rotate(q, up)

    def ue(v, scale=1.0):
        return [scale * v[0], scale * v[2], scale * v[1]]

    return dict(eye_cm=ue(eye, 100.), forward=ue(forward), up=ue(up))


def add_part(entry, part, name, shell_bind, surfaces, writer):
    """Retain the original local mesh and bind transform, including per-corner shading attributes."""
    position, rotation, _ = bind(entry)
    parent_pos, parent_rot, _ = shell_bind
    primitives, corners = [], []
    total = 0
    for mesh in part.drawn():
        positions = mesh["pos"] @ mesh["a"] + mesh["t"]
        normals = unit(mesh["normal"] @ np.linalg.inv(mesh["a"]).T)
        colors = part.stream(mesh["mesh_offset"], 3, 4, "u1")
        tangents = part.stream(mesh["mesh_offset"], 6, 16, "<i2")
        world = (positions @ rotation.T + position) @ parent_rot.T + parent_pos
        faces = mesh["tri"].ravel()
        for first, count, slot in mesh["subsets"]:
            used, indices = np.unique(faces[first:first + count].reshape(-1, 3), return_inverse=True)
            material = surfaces.material(slot)
            primitive = writer.primitive(material, gltf_axes(positions[used]), gltf_axes(normals[used]),
                                         mesh["uv"][used], indices.reshape(-1, 3))
            attributes = primitive["attributes"]
            source = surfaces.source[slot]
            if colors is not None and "VERTCOLORS" in source["features"]:
                attr = writer.accessor(colors.reshape(-1, 4)[used].astype("uint8"), "VEC4", 5121, ARRAY_BUFFER)
                writer.accessors[attr]["normalized"] = True
                attributes["COLOR_0"] = attr
            if tangents is not None and "normalTexture" in surfaces.glb_materials[material]:
                basis = tangents.reshape(-1, 8)[used].astype(float)
                normal = normals[used]
                tangent = unit(basis[:, :3] @ mesh["a"])
                tangent = unit(tangent - normal * np.sum(tangent * normal, axis=1, keepdims=True))
                bitangent = basis[:, 4:7] @ mesh["a"]
                sign = np.where(np.sum(np.cross(normal, tangent) * bitangent, axis=1) < 0., -1., 1.)
                if np.min(np.linalg.norm(tangent, axis=1)) > .99:
                    frame = np.column_stack([gltf_axes(tangent), sign]).astype("<f4")
                    attributes["TANGENT"] = writer.accessor(frame, "VEC4", FLOAT, ARRAY_BUFFER)
            primitives.append(primitive)
            total += count // 3
            surfaces.drawn[source["name"]]["triangles"] += count // 3
            corners.append(world[used])
    points = np.concatenate(corners)
    bounds = np.array([points.min(axis=0), points.max(axis=0)])
    record = dict(name=name, binding=entry.attrib["Binding"], bone=entry.attrib["BoneName"],
                  material_override=entry.attrib["Material"], native_bounds_chassis_cm=chassis_cm(bounds), triangles=total)
    return dict(name=name, primitives=primitives), record, bounds


def write_glb(path, writer, nodes, meshes, surfaces):
    # The shared geometry writer supplies the accessors. This document also carries its camera and images.
    document = dict(asset={"version": "2.0", "generator": "Switchyard private 2017 TBR pilot cabin"}, scene=0,
                    scenes=[{"name": "Timber Wolf standard cabin", "nodes": [0]}], nodes=nodes, meshes=meshes,
                    materials=surfaces.glb_materials, images=surfaces.glb_images, textures=surfaces.glb_textures,
                    samplers=[{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
                    cameras=[{"name": "Pilot 1x, 60 degrees vertical", "type": "perspective", "perspective": {
                        "yfov": math.radians(VERTICAL_FOV), "aspectRatio": 16/9, "znear": .1, "zfar": 10000.}}],
                    extensionsUsed=["KHR_materials_specular"], accessors=writer.accessors, bufferViews=writer.views,
                    buffers=[{"byteLength": len(writer.blob)}])
    header = json.dumps(document, separators=(",", ":"), allow_nan=False).encode()
    header += b" " * (-len(header) % 4)
    binary = bytes(writer.blob)
    binary += b"\0" * (-len(binary) % 4)
    payload = (struct.pack("<4sII", b"glTF", 2, 28 + len(header) + len(binary))
               + struct.pack("<I4s", len(header), b"JSON") + header
               + struct.pack("<I4s", len(binary), b"BIN\0") + binary)
    path.write_bytes(payload)
    return hashlib.sha256(payload).hexdigest()


def write_json(path, data):
    path.write_bytes((json.dumps(data, indent=2, allow_nan=False) + "\n").encode("utf-8"))


def extract(timberwolf, objects, texture_pak, output):
    members = {}

    def read_member(pak, path):
        member = pak.names[path.lower().replace("\\", "/")]
        data = pak.zip.read(member)
        if member not in members:
            members[member] = dict(archive=Path(pak.zip.filename).name, size=len(data), sha256=hashlib.sha256(data).hexdigest())
        return data

    mdf = ET.fromstring(read_member(timberwolf, MDF))
    chassis = ET.fromstring(read_member(timberwolf, CDF))
    attachment = next(e for e in chassis.iter("Attachment") if e.get("AName") == "cockpit")
    cabin = ET.fromstring(read_member(timberwolf, attachment.attrib["Binding"]))
    shell = next(e for e in cabin.iter("Attachment") if e.get("AName") == "cockpit")
    submaterials = read_materials(read_member(timberwolf, shell.attrib["Material"] + ".mtl"))
    chassis_bones = cryfile.bones(read_member(timberwolf, MODEL + "body/timberwolf.chr"))
    anchor = next(b["world"] for b in chassis_bones if b["name"] == attachment.attrib["BoneName"])
    pilot_bones = {b["name"].lower(): b["world"] for b in cryfile.bones(read_member(objects, cabin.find("Model").attrib["File"]))}
    verify_bone(attachment, anchor)
    shell_bind = bind(attachment)
    position, rotation, _ = shell_bind
    cockpit = mdf.find("Cockpit")
    local_eye = vector(cockpit.attrib["ViewOffset"])
    eye = position + rotation @ local_eye

    writer = Glb("Switchyard private 2017 TBR pilot cabin")
    (output / "Textures").mkdir()
    surfaces = CabinSurfaces(submaterials, TextureIndex([timberwolf, objects, texture_pak]), read_member, writer, output)
    nodes = [gltf_node(attachment, "COCKPIT")]
    nodes[0]["children"] = []
    meshes, records, bounds = [], [], []
    controls = [e for e in cabin.iter("Attachment") if e.get("AName", "").startswith("control_")]
    for entry in [shell, *controls]:
        verify_bone(entry, pilot_bones[entry.attrib["BoneName"].lower()])
        is_shell = entry is shell
        part = cryfile.Model(read_member(timberwolf if is_shell else objects, entry.attrib["Binding"]))
        if is_shell and part.sub_materials != [m["name"] for m in submaterials]:
            raise ValueError("Cabin material slots do not match the source MTL")
        if entry.attrib["Material"].lower() != shell.attrib["Material"].lower():
            raise ValueError(f"Unexpected material override on {entry.attrib['AName']}")
        name = "Cabin" if is_shell else entry.attrib["AName"]
        geometry, record, limits = add_part(entry, part, name, shell_bind, surfaces, writer)
        node = gltf_node(entry, name)
        node["mesh"] = len(meshes)
        nodes[0]["children"].append(len(nodes))
        nodes.append(node)
        meshes.append(geometry)
        records.append(record)
        bounds.append(limits)

    camera = dict(name=EYE_NAME, translation=gltf_axes(local_eye).tolist(),
                  rotation=[0., -math.sqrt(.5), 0., math.sqrt(.5)], camera=0)
    nodes[0]["children"].append(len(nodes))
    nodes.append(camera)
    digest = hashlib.sha256(json.dumps(members, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    if digest != OCTOBER_SOURCES:
        raise ValueError(f"Cabin inputs differ from October 19, 2017 depot 342201 (source manifest {digest})")
    sha = write_glb(output / (MESH_NAME + ".glb"), writer, nodes, meshes, surfaces)
    low = np.min([b[0] for b in bounds], axis=0)
    high = np.max([b[1] for b in bounds], axis=0)
    hfov = math.degrees(2 * math.atan(math.tan(math.radians(VERTICAL_FOV / 2)) * 16 / 9))
    manifest = dict(
        variant="TBR-Prime, October 19 2017 Windows Steam depot 342201 manifest 1219386698088270022",
        root="Native feet datum; chassis cm +X forward, +Y right, +Z up; glTF metres +X forward, +Y up, +Z right.",
        assets=records,
        binding=dict(mech_cdf=CDF, socket=attachment.attrib["BoneName"], cockpit_cdf=attachment.attrib["Binding"],
                     root_rotation_wxyz=vector(attachment.attrib["Rotation"]).tolist(), origin_chassis_cm=chassis_cm(position),
                     glb_sha256=sha),
        eye=dict(native_bone_plus_mdf_chassis_cm=chassis_cm(eye), current_switchyard_cm=REFERENCE_EYE_CM,
                 difference_cm=float(np.linalg.norm(np.asarray(chassis_cm(eye)) - REFERENCE_EYE_CM)),
                 bone_offset_m=vector(cockpit.attrib["BoneOffset"]).tolist(), mdf_view_offset_local_metres=local_eye.tolist(),
                 shell_attachment_vs_chr_cm=100 * float(np.linalg.norm(anchor[:, 3] - position)),
                 field_of_view_degrees={"vertical": VERTICAL_FOV, "horizontal_16_9": hfov}, near_cm=10, camera=EYE_NAME),
        bounds_chassis_cm=chassis_cm([low, high]), dimensions_forward_right_up_cm=chassis_cm(high - low),
        triangles=sum(r["triangles"] for r in records), drawn_materials=surfaces.drawn,
        unused_declared_slots=[m["name"] for m in submaterials if m["name"] not in surfaces.drawn],
        embedded_images=len(surfaces.glb_images))
    write_json(output / "CabinManifest.json", manifest)
    write_json(output / "SourceFiles.json", members)
    write_json(output / "MaterialInputs.json", dict(camera=socket_frame(camera, nodes[0]), textures=surfaces.import_textures,
               texture_indices=[t["source"] for t in surfaces.glb_textures], materials=surfaces.glb_materials))
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("client", type=Path, help="Preserved client install root or its Game folder")
    parser.add_argument("--output", type=Path, default=PROJECT / "Saved" / "TimberWolfCockpit",
                        help="Intermediate directory (default: project Saved/TimberWolfCockpit)")
    args = parser.parse_args()
    game = args.client.expanduser()
    if (game / "Game" / "mechs" / "timberwolf.pak").is_file():
        game = game / "Game"
    archives = [game / name for name in ("mechs/timberwolf.pak", "Objects.pak", "Textures.pak")]
    missing = [str(p) for p in archives if not p.is_file()]
    if missing:
        parser.error("Missing October client archives: " + ", ".join(missing))
    output = args.output.expanduser().resolve()
    output.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        packages = []
        for path in archives:
            pak = cryfile.Pak(path)
            stack.callback(pak.zip.close)
            packages.append(pak)
        # Publish completed files only. Keep unrelated files in an existing output directory.
        stage = Path(stack.enter_context(TemporaryDirectory(dir=output, prefix=".extract-")))
        manifest = extract(*packages, stage)
        split_controls(stage)
        (output / "Textures").mkdir(exist_ok=True)
        for file in sorted((stage / "Textures").glob("*.png")):
            file.replace(output / "Textures" / file.name)
        geometry = [MESH_NAME, *(name for name, _ in PARTS.values())]
        for filename in [*(name + ".glb" for name in geometry), "SourceFiles.json", "MaterialInputs.json",
                         "CabinManifest.json", "ControlsManifest.json"]:
            (stage / filename).replace(output / filename)
    print(f"{output}: {manifest['triangles']} triangles, {manifest['embedded_images']} textures, {manifest['binding']['glb_sha256']}")


if __name__ == "__main__":
    main()
