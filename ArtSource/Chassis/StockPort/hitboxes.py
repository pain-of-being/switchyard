"""The armor surfaces of a stock 'Mech: the physical proxies compiled into its CHR, each triangle labelled with its armor
section by the body material's SurfaceType, in chassis centimetres at the bind pose.

Some proxies hold a generic 24-face stick (two parts, 14 and 10 faces) that kept a modelling package's default face
materials, cycling through the first six SurfaceTypes four faces each. Those labels carry no armor information, so on a limb
bone the stick takes the section of that limb. Every other face, including such a stick inside the torso hull, keeps the label
the client compiled.
"""
from collections import Counter, defaultdict
import struct
import xml.etree.ElementTree as ET

import numpy as np
import attachment_physics
import cryfile

REGIONS = ('centre_torso', 'head', 'left_arm', 'right_arm', 'left_leg', 'right_leg', 'left_torso', 'right_torso')
BONE_DESCRIPTORS, PROXIES = 0xACDC0000, 0xACDC0003


def semantic_joint(native):
    """The Switchyard rig joint a native proxy bone moves with."""
    if native in ('Bip01 Pelvis', 'Bip01 Pitch', 'Bip01 Spine', 'Bip01 Spine1'):
        return 'Pelvis'
    if native == 'Bip01 Spine2':
        return 'Torso'
    for side in 'LR':
        for part, joint in (('Hip', 'Pelvis'), ('Thigh', 'Thigh_'), ('Knee', 'Thigh_'), ('Elbow', 'Forearm_'), ('Calf', 'Shin_'), ('Foot', 'Foot_'), ('Toe0', 'Foot_'),
                            ('Clavicle', 'Torso'), ('UpperArm', 'UpperArm_'), ('Forearm', 'Forearm_')):
            if native == f'Bip01 {side} {part}':
                return joint + side if joint.endswith('_') else joint
    raise KeyError(native)


def limb_region(native):
    """The armor section a limb bone belongs to, or None for the pelvis and torso."""
    for side, label in (('L', 'left'), ('R', 'right')):
        for part, section in (('Thigh', 'leg'), ('Calf', 'leg'), ('Foot', 'leg'), ('Toe0', 'leg'), ('UpperArm', 'arm'), ('Forearm', 'arm')):
            if native == f'Bip01 {side} {part}':
                return f'{label}_{section}'
    return None


def components(points, indices, face_count):
    """Faces grouped by shared vertex positions (the compiled proxies do not always share vertex indices)."""
    parent = list(range(face_count))

    def find(f):
        while parent[f] != f:
            parent[f] = parent[parent[f]]
            f = parent[f]
        return f

    owner = {}
    for face in range(face_count):
        for v in {tuple(round(c, 2) for c in points[i]) for i in indices[3 * face:3 * face + 3]}:
            if v in owner:
                a, b = find(face), find(owner[v])
                if a != b:
                    parent[a] = b
            else:
                owner[v] = face
    groups = defaultdict(list)
    for face in range(face_count):
        groups[find(face)].append(face)
    return list(groups.values())


def extract(pak, chr_path, body_mtl, fitted=()):
    blob = pak.read(chr_path)
    if pak.has(body_mtl):
        materials = ET.fromstring(pak.read(body_mtl)).find('SubMaterials')
        surfaces = [m.get('SurfaceType', '').removeprefix('mat_mech_') for m in materials]
    else:
        # The Roughneck's separate physics MTL is absent; the CHR compiles the same
        # ordered region names and IDs as children of its root material.
        compiled = cryfile.material_names(blob)
        children, = [c for _, _, c in compiled.values() if c]
        surfaces = [compiled[i][0].casefold() for i in children]
        if any(s.removesuffix('_rear') not in REGIONS for s in surfaces):
            raise ValueError(f'{chr_path}: unlabelled compiled physics materials')
    if blob[:6] != b'CryTek' or struct.unpack_from('<I', blob, 12)[0] != 0x745:
        raise ValueError(f'Unsupported skeleton format in {chr_path}')
    table = struct.unpack_from('<I', blob, 16)[0]
    count = struct.unpack_from('<I', blob, table)[0]
    chunks = {kind: (offset, size) for kind, _, offset, _, size in struct.iter_unpack('<5I', blob[table + 4:table + 4 + count * 20])}
    offset, size = chunks[BONE_DESCRIPTORS]
    if (size - 48) % 584:
        raise ValueError('Unexpected compiled bone descriptor size')
    bones, targets = {}, {}
    for start in range(offset + 48, offset + size, 584):
        name = blob[start + 312:start + 568].split(b'\0')[0].decode()
        physics = struct.unpack_from('<i', blob, start + 4)[0]
        matrix = struct.unpack_from('<12f', blob, start + 264)
        if physics >= 0:
            bones[physics] = (name, matrix)
        if name.lower().startswith('target'):          # SD1-O spells them Target01...
            targets[name.lower()] = [round(matrix[i] * 100, 4) for i in (7, 3, 11)]
    offset, size = chunks[PROXIES]
    cursor = offset + 16
    count = struct.unpack_from('<I', blob, cursor)[0]
    cursor += 4
    pieces, proxies = [], []
    for _ in range(count):
        joint, nv, ni, nf = struct.unpack_from('<4I', blob, cursor)
        cursor += 16
        if ni != 3 * nf:
            raise ValueError('Invalid physical proxy index count')
        original, matrix = bones[joint]
        points = []
        for xyz in struct.iter_unpack('<3f', blob[cursor:cursor + nv * 12]):
            v = [sum(xyz[c] * matrix[r * 4 + c] for c in range(3)) + matrix[r * 4 + 3] for r in range(3)]
            points.append([round(v[i] * 100, 4) for i in (1, 0, 2)])
        cursor += nv * 12
        indices = struct.unpack_from(f'<{ni}H', blob, cursor)
        cursor += ni * 2
        labels = [surfaces[m] for m in blob[cursor:cursor + nf]]
        cursor += nf
        relabelled, generic = 0, []
        for faces in components(points, indices, nf):
            # A part of the generic stick carries five or six of the first six materials and nothing else.
            tally = Counter(labels[f] for f in faces)
            if len(tally) >= 5 and set(tally) <= set(surfaces[:6]):
                generic.extend(faces)
        stick = Counter(labels[f] for f in generic)
        is_stick = len(generic) == 24 and stick == Counter({s: 4 for s in surfaces[:6]})
        limb = limb_region(original)
        if is_stick and limb:
            for f in generic:
                labels[f] = limb
            relabelled = len(generic)
        proxies.append(dict(native_bone=original, joint=semantic_joint(original), vertices=nv, faces=nf, generic_stick=is_stick,
                            relabelled_faces=relabelled, labels=dict(Counter(labels)),
                            stick_bounds_cm=[[round(min(points[i][a] for f in generic for i in indices[3 * f:3 * f + 3]), 2) for a in range(3)],
                                             [round(max(points[i][a] for f in generic for i in indices[3 * f:3 * f + 3]), 2) for a in range(3)]] if is_stick else None))
        grouped = defaultdict(list)
        for face, surface in enumerate(labels):
            grouped[surface].extend(indices[3 * face:3 * face + 3])
        for surface, faces in grouped.items():
            region = surface.removesuffix('_rear')
            bone = semantic_joint(original)
            if original == 'Bip01 Spine2':
                bone = {'left_torso': 'Side_L', 'right_torso': 'Side_R', 'head': 'Cockpit'}.get(region, bone)
            unique = sorted(set(faces))
            remap = {idx: i for i, idx in enumerate(unique)}
            pieces.append(dict(source_joint=original, bone=bone, region=REGIONS.index(region), surface=surface,
                               rear=surface.endswith('_rear'), vertices=[points[i] for i in unique], indices=[remap[i] for i in faces]))
    if cursor != offset + size:
        raise ValueError(f'Incomplete collision data in {chr_path}')
    # MechChassis::ERegion order. The client has no head target, so the head uses the centre of its armor.

    body_triangles = sum(len(p['indices']) // 3 for p in pieces)
    attachments = []
    for part, stock in fitted:
        shape_count, triangles = 0, 0
        for points, faces, ids in attachment_physics.surfaces(part.model):
            # Shapes already include the attachment node's local transform. Only its bind placement remains.
            local = points @ part.rotation.T + part.position
            chassis = np.round(local[:, [1, 0, 2]] * 100, 4)
            for material in np.unique(ids):
                if material >= len(surfaces):
                    raise ValueError(f'{part.name}: missing collision material {material}')
                surface = surfaces[int(material)]
                used, indices = np.unique(faces[ids == material].ravel(), return_inverse=True)
                bone = {'Canopy': 'Cockpit', 'HullShell': 'Torso'}.get(part.joint, part.joint)
                pieces.append(dict(source_joint=part.native, attachment=part.name, bone=bone,
                                   region=REGIONS.index(surface.removesuffix('_rear')), surface=surface,
                                   rear=surface.endswith('_rear'), vertices=chassis[used].tolist(), indices=indices.tolist()))
            shape_count += 1
            triangles += len(faces)
        if shape_count:
            attachments.append(dict(name=part.name, bone=part.joint, stock=stock, shapes=shape_count, triangles=triangles))
    centers = []
    for region, name in enumerate(('target01', None, 'target04', 'target05', 'target06', 'target07', 'target03', 'target02')):
        verts = [v for p in pieces if p['region'] == region for v in p['vertices']]
        if not verts:
            raise ValueError(f'{chr_path} has no compiled physical surface for {REGIONS[region]}')
        centers.append(targets[name] if name in targets else [round((max(a)+min(a))/2,4) for a in zip(*verts)])
    return dict(source=chr_path, targets=centers, proxy_count=count, proxies=proxies,
                body_triangles=body_triangles, attachments=attachments,
                relabelled_faces=sum(p['relabelled_faces'] for p in proxies),
                triangles=sum(len(p['indices']) // 3 for p in pieces), pieces=pieces)
