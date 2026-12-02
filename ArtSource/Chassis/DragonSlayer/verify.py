"""Check the Dragon Slayer exports independently of the converter's own code paths.

    uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/DragonSlayer/verify.py "<client>/Game"

Reads Saved/DragonSlayer/Source back as a glTF consumer would (its own tiny reader), and checks it against the glTF rules,
Switchyard's rig and collision rules (TimberWolfMeshComponent / TimberWolfCollision), the metadata, and the client's own
rigid hit proxies in victor.chr, which the converter does not read. Exits non-zero on the first failure.
"""
import argparse
import itertools
import json
import struct
import sys
import xml.etree.ElementTree as ET
from math import sqrt
from pathlib import Path
from struct import iter_unpack, unpack_from

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUTPUT = ROOT / 'Saved' / 'DragonSlayer' / 'Source'
REQUIRED = ('Root Pelvis Torso Cockpit Side_L Side_R Pod_L Pod_R UpperArm_L UpperArm_R Forearm_L Forearm_R Thigh_L Thigh_R '
            'Shin_L Shin_R Hock_L Hock_R Foot_L Foot_R Exhaust_L Exhaust_R').split()
HELPERS = 'VTR_Eye VTR_PPC VTR_Gauss VTR_SRM VTR_Pulse1 VTR_Pulse2'.split() + [f'VTR_Tube{i:02d}' for i in range(1, 7)]
REGION_JOINTS = dict(Hull={'Torso', 'Pelvis'}, Cockpit={'Cockpit'}, LeftArm={'Torso', 'UpperArm_L', 'Forearm_L'}, RightArm={'Torso', 'UpperArm_R', 'Forearm_R'},
                     LeftLeg={'Pelvis', 'Thigh_L', 'Shin_L', 'Foot_L'}, RightLeg={'Pelvis', 'Thigh_R', 'Shin_R', 'Foot_R'},
                     LeftTorso={'Side_L'}, RightTorso={'Side_R'})
FAILS = []


def check(condition, what):
    print(('  ok    ' if condition else '  FAIL  ') + what)
    if not condition:
        FAILS.append(what)


class Gltf:
    """Just enough of a glTF 2.0 binary reader."""
    TYPES = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
    DTYPES = {5126: '<f4', 5123: '<u2', 5125: '<u4'}

    def __init__(self, path):
        data = Path(path).read_bytes()
        magic, version, length = struct.unpack_from('<4sII', data, 0)
        assert (magic, version, length) == (b'glTF', 2, len(data)), (magic, version, length, len(data))
        n, kind = struct.unpack_from('<I4s', data, 12)
        assert kind == b'JSON' and n % 4 == 0
        self.doc = json.loads(data[20:20 + n])
        o = 20 + n
        m, kind = struct.unpack_from('<I4s', data, o)
        assert kind == b'BIN\0' and m % 4 == 0 and o + 8 + m == len(data)
        self.bin = data[o + 8:o + 8 + m]
        assert self.doc['buffers'][0]['byteLength'] == m

    def accessor(self, i):
        a = self.doc['accessors'][i]
        v = self.doc['bufferViews'][a['bufferView']]
        width = self.TYPES[a['type']]
        arr = np.frombuffer(self.bin, dtype=self.DTYPES[a['componentType']], count=a['count'] * width, offset=v['byteOffset'] + a.get('byteOffset', 0))
        return arr.reshape(a['count'], width) if width > 1 else arr


def node_world(doc):
    """World matrices of every node (column vectors)."""
    nodes = doc['nodes']
    parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
    cache = {}

    def local(n):
        m = np.eye(4)
        if 'rotation' in n:
            x, y, z, w = n['rotation']
            m[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        if 'translation' in n:
            m[:3, 3] = n['translation']
        return m

    def world(i):
        if i not in cache:
            cache[i] = (world(parent[i]) if i in parent else np.eye(4)) @ local(nodes[i])
        return cache[i]
    return [world(i) for i in range(len(nodes))], parent


def gltf_to_chassis(p):
    p = np.asarray(p, dtype=np.float64)
    return np.stack([p[..., 0], p[..., 2], p[..., 1]], -1) * 100.


def signed_volume(pos, tri):
    a, b, c = pos[tri[:, 0]], pos[tri[:, 1]], pos[tri[:, 2]]
    return float(np.einsum('ij,ij->i', a, np.cross(b, c)).sum() / 6)


def proxies(victor_pak):
    """The client's 13 rigid hit proxies in victor.chr, as world-space vertex arrays by bone name."""
    import cryfile as cf
    data = victor_pak.read('objects/mechs/victor/body/victor.chr')
    table = cf.chunks(data)
    bones = cf.bones(data)
    t, v, o, size = next(c for c in table.values() if c[0] == 0xACDC0003)
    count = struct.unpack_from('<I', data, o + 16)[0]
    q, geometry = o + 20, {}
    for _ in range(count):
        pid, npts, nidx, nmat = struct.unpack_from('<IIII', data, q)
        q += 16
        geometry[pid] = np.frombuffer(data, '<f4', npts * 3, q).reshape(-1, 3).astype(np.float64)
        q += 12 * npts + 2 * nidx + nmat
    assert q == o + size
    bt, bv, bo, bsize = next(c for c in table.values() if c[0] == cf.BONES)
    out = {}
    for b in bones:
        gid = struct.unpack_from('<i', data, bo + 48 + b['index'] * 584 + 4)[0]
        if gid in geometry:
            out[b['name']] = geometry[gid] @ b['world'][:, :3].T + b['world'][:, 3]
    return out


def ref_rotation(v, q):
    w, x, y, z = (t / sqrt(sum(c * c for c in q)) for t in q)
    a, bb, c = v
    return (a * (1 - 2 * y * y - 2 * z * z) + bb * 2 * (x * y - z * w) + c * 2 * (x * z + y * w),
            a * 2 * (x * y + z * w) + bb * (1 - 2 * x * x - 2 * z * z) + c * 2 * (y * z - x * w),
            a * 2 * (x * z - y * w) + bb * 2 * (y * z + x * w) + c * (1 - 2 * x * x - 2 * y * y))


def reference_piece(b, origin, quat, after=None):
    """Drawn vertices of a client model placed by its attachment, and its fire/missile helpers, in chassis cm. These are
    measure_native.py's own formulas (its measure_model, rotation and at_attachment), kept to the standard library."""
    def at_attachment(pt, p, q):
        return tuple(v + a for v, a in zip(ref_rotation(pt, q), p))
    assert b[:6] == b'CryTek' and unpack_from('<I', b, 12)[0] == 0x745
    table = unpack_from('<I', b, 16)[0]
    count = unpack_from('<I', b, table)[0]
    chunks = {i: (t & 0xffff, v, o) for t, v, o, i, s in iter_unpack('<5I', b[table + 4:table + 4 + 20 * count])}

    def node_to_model(point, node):
        while node != -1:
            typ, version, offset = chunks[node]
            m = unpack_from('<16f', b, offset + 100)
            point = tuple(m[12 + c] * .01 + sum(point[row] * m[4 * row + c] for row in range(3)) for c in range(3))
            node = unpack_from('<i', b, offset + 84)[0]
        return point
    points, helpers = [], {}
    for i, (t, v, o) in chunks.items():
        if t != 11:
            continue
        name = b[o + 16:o + 80].split(b'\0')[0].decode('latin1')
        obj, parent = unpack_from('<ii', b, o + 80)
        if name.lower().startswith(('fire', 'missile')):
            helpers[name] = at_attachment(node_to_model((0, 0, 0), i), origin, quat)
        if name.startswith('$') or obj not in chunks or chunks[obj][0] != 0:
            continue
        mo = chunks[obj][2]
        flags = unpack_from('<I', b, mo + 16)[0]
        streams = unpack_from('<16i', b, mo + 44)
        if flags & 1 or not streams[0]:
            continue

        def stream(idx):
            so = chunks[streams[idx]][2]
            _, stype, n, width = unpack_from('<4i', b, so + 16)
            return b[so + 40:so + 40 + n * width], width
        raw, width = stream(0)
        verts = list(iter_unpack('<3f', raw))
        raw, width = stream(5)
        used = {v[0] for v in iter_unpack({2: '<H', 4: '<I'}[width], raw)}
        points.extend(at_attachment(node_to_model(verts[k], i), origin, quat) for k in sorted(used))
    place = after or (lambda p: p)
    to_cm = lambda p: (p[1] * 100, p[0] * 100, p[2] * 100)
    return [to_cm(place(p)) for p in points], {k: to_cm(place(v)) for k, v in helpers.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('game', type=Path)
    parser.add_argument('--output', type=Path, default=OUTPUT)
    options = parser.parse_args()
    out = options.output
    sys.path.insert(0, str(HERE))
    import cryfile as cf
    meta = json.loads((out / 'DragonSlayer.json').read_text())
    materials = json.loads((out / 'Materials.json').read_text())

    print('Skeletal mesh, SK_VictorDragonSlayer.glb')
    sk = Gltf(out / 'SK_VictorDragonSlayer.glb')
    doc = sk.doc
    check(len(doc['skins']) == 1 and len(doc['meshes']) == 1, 'one skin and one mesh')
    names = [doc['nodes'][j]['name'] for j in doc['skins'][0]['joints']]
    check(len(set(names)) == len(names), f'{len(names)} joints, all names unique')
    check(all(n in names for n in REQUIRED), 'the 22 bones TimberWolfMeshComponent requires are present')
    check(all(n in names for n in HELPERS), 'VTR_Eye, VTR_PPC, VTR_Gauss, VTR_SRM, VTR_Pulse1, VTR_Pulse2 and VTR_Tube01..06 are present')
    worlds, parent = node_world(doc)
    joint_nodes = doc['skins'][0]['joints']
    ibm = sk.accessor(doc['skins'][0]['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)
    error = max(np.abs(np.linalg.inv(ibm[k]) - worlds[j]).max() for k, j in enumerate(joint_nodes))
    check(error < 1e-5, f'inverse bind matrices agree with the node hierarchy (worst {error:.1e})')
    root = doc['nodes'][joint_nodes[0]]
    check(root['name'] == 'Root' and np.allclose(root['rotation'], [-np.sqrt(.5), 0, 0, np.sqrt(.5)]), "Root is rotated -90 degrees about X, as in Switchyard.glb")
    check(all('rotation' not in doc['nodes'][j] for j in joint_nodes[1:]), 'every other joint has an identity rest rotation')
    positions = {n: gltf_to_chassis(worlds[j][:3, 3]) for n, j in zip(names, joint_nodes)}
    worst = max(np.abs(positions[n] - meta['joints'][n]['position_cm']).max() for n in names)
    check(worst < .01, f'joint positions in the GLB match DragonSlayer.json (worst {worst:.4f} cm)')
    check(abs(positions['Root']).max() == 0 and abs(positions['Foot_L'][2] - 82.02) < .1, 'the CDF root datum is untouched: Root at the origin, ankles at their native height')

    mesh = doc['meshes'][0]
    check(len(mesh['primitives']) == len(doc['materials']) == len(meta['materials']['exterior']), f"{len(mesh['primitives'])} primitives, one per material")
    pos_all, joint_all, region_all, tri_all, nrm_all = [], [], [], [], []
    base = 0
    triangle_report = {}
    for prim in mesh['primitives']:
        a = prim['attributes']
        pos = gltf_to_chassis(sk.accessor(a['POSITION']))
        nrm = np.stack([sk.accessor(a['NORMAL'])[:, 0], sk.accessor(a['NORMAL'])[:, 2], sk.accessor(a['NORMAL'])[:, 1]], 1)
        jt, wt = sk.accessor(a['JOINTS_0']), sk.accessor(a['WEIGHTS_0'])
        uv1 = sk.accessor(a['TEXCOORD_1'])
        tri = sk.accessor(prim['indices']).astype(np.int64).reshape(-1, 3)
        check(jt[:, 1:].max() == 0 and (wt[:, 0] == 1).all() and wt[:, 1:].max() == 0 and jt[:, 0].max() < len(names),
              f"{doc['materials'][prim['material']]['name']}: every vertex has one rigid joint at weight 1 ({len(pos):,} vertices, {len(tri):,} triangles)")
        regions = np.rint(uv1[:, 0] * 7).astype(int)
        check(np.abs(uv1[:, 0] * 7 - regions).max() < 1e-4 and regions.min() >= 0 and regions.max() <= 7 and np.allclose(uv1[:, 1], .5),
              f"{doc['materials'][prim['material']]['name']}: UV1 is (region/7, 0.5)")
        one_joint = (jt[tri[:, 0], 0] == jt[tri[:, 1], 0]).all() and (jt[tri[:, 0], 0] == jt[tri[:, 2], 0]).all()
        one_region = (regions[tri[:, 0]] == regions[tri[:, 1]]).all() and (regions[tri[:, 0]] == regions[tri[:, 2]]).all()
        check(one_joint and one_region, f"{doc['materials'][prim['material']]['name']}: every triangle sits on one joint and in one region")
        for r, j in set(zip(regions.tolist(), jt[:, 0].tolist())):
            triangle_report.setdefault((list(meta['regions'])[r], names[j]), 0)
        pos_all.append(pos); nrm_all.append(nrm); tri_all.append(tri + base); joint_all.append(jt[:, 0]); region_all.append(regions)
        base += len(pos)
    pos, nrm, tri = np.concatenate(pos_all), np.concatenate(nrm_all), np.concatenate(tri_all)
    joint, region = np.concatenate(joint_all), np.concatenate(region_all)
    bad = [(list(meta['regions'])[r], names[j]) for r, j in set(zip(region.tolist(), joint.tolist())) if names[j] not in REGION_JOINTS[list(meta['regions'])[r]]]
    check(not bad, f'every region is carried only by joints that belong to it {bad if bad else ""}')
    check(not any((joint == names.index(n)).any() for n in ('Pod_L', 'Pod_R') + tuple(HELPERS)), 'no vertex is weighted to a Pod or VTR_ joint')
    lo, hi = pos.min(0), pos.max(0)
    check(np.abs(lo - meta['bounds_cm']['exterior'][0]).max() < .01 and np.abs(hi - meta['bounds_cm']['exterior'][1]).max() < .01,
          f'bounds match the metadata: X {lo[0]:.1f}..{hi[0]:.1f}, Y {lo[1]:.1f}..{hi[1]:.1f}, Z {lo[2]:.1f}..{hi[2]:.1f} cm')
    check(lo[2] > -5 and abs(min(pos[joint == names.index('Foot_L')][:, 2].min(), pos[joint == names.index('Foot_R')][:, 2].min())) < 5, 'the soles stand on z = 0 (toe tips at most 4 cm under)')
    # The same checks in glTF's own right-handed axes, where outward faces are counter-clockwise.
    gpos = np.stack([pos[:, 0], pos[:, 2], pos[:, 1]], 1) * .01
    gnrm = np.stack([nrm[:, 0], nrm[:, 2], nrm[:, 1]], 1)
    volume = signed_volume(gpos, tri)
    check(volume > 0, f'the winding is outward overall (signed volume {volume:.3e} m3 in glTF axes)')
    face = np.cross(gpos[tri[:, 1]] - gpos[tri[:, 0]], gpos[tri[:, 2]] - gpos[tri[:, 0]])
    agreement = float(np.mean((face * gnrm[tri].sum(1)).sum(1) > 0))
    check(agreement > .6, f'{agreement:.0%} of faces are wound with the stored normals (the rest are smoothed corners and thin plates)')
    check(np.abs(np.linalg.norm(nrm, axis=1) - 1).max() < 1e-3, 'normals are unit length')

    print('Stock configuration, once')
    pieces = {p['name']: p for p in meta['pieces']}
    expected = ['vtr_left_arm_forearm_ppc_eh1', 'vtr_right_arm_forearm_gauss_bh1', 'vtr_right_torso_laser_eh1', 'vtr_right_torso_laser_eh2', 'vtr_left_torso_missile6_mh1']
    check(all(e in pieces for e in expected), 'PPC (LA), Gauss (RA), two medium pulse lasers (RT) and SRM 6 (LT) are present')
    check(len(pieces) == len(meta['pieces']) == 35 and not any('blank' in n for n in pieces), 'each piece appears once and no blank cover is left under a weapon: ' + ', '.join(meta['removed_blank_pieces']) + ' removed')
    check(sum(p['triangles'] for p in meta['pieces']) == len(tri), f"the pieces' {len(tri):,} triangles are all in the mesh")
    seen, duplicates = set(), 0
    rounded = np.rint(pos * 10).astype(np.int64)
    for p in tri:
        k = tuple(sorted(map(tuple, rounded[p])))
        duplicates += k in seen
        seen.add(k)
    original = sum(p['repeated_triangles'] for p in meta['pieces'])
    check(duplicates == original, f'{duplicates} triangles repeat within 1 mm, all inside single client pieces ({", ".join(p["name"] for p in meta["pieces"] if p["repeated_triangles"])}) and none across pieces')
    for name, tip in meta['tips'].items():
        piece = pieces[tip['piece']]
        check(abs(positions[name] - np.array(tip['position'])).max() < .01, f'{name} joint is the measured tip {tip["position"]}')
        front = piece['bounds_cm'][1][0] if name != 'VTR_SRM' else None
        if front is not None:
            check(abs(front - tip['position'][0]) < .01, f'{name} stands on the front of {tip["piece"]} (X {front:.2f})')
    srm = np.array(meta['tips']['VTR_SRM']['mouths'])
    check(len(srm) == 6 and len({tuple(m) for m in srm.round(2)}) == 6, 'the six SRM mouths are six distinct positions')
    check(all(abs(positions[f'VTR_Tube{i + 1:02d}'] - srm[i]).max() < .01 for i in range(6)) and np.abs(srm.mean(0) - positions['VTR_SRM']).max() < .01, 'VTR_Tube01..06 are the mouths in helper order and VTR_SRM their centroid')
    eye = positions['VTR_Eye']
    check(np.abs(eye - (np.array(meta['eye']['cockpit_bone_cm']) - [8, 0, 0])).max() < .01, f'VTR_Eye {eye.round(2).tolist()} is the COCKPIT bone less the 8 cm view offset')
    for name, parent_name in (('VTR_Eye', 'Cockpit'), ('VTR_PPC', 'Forearm_L'), ('VTR_Gauss', 'Forearm_R'), ('VTR_SRM', 'Side_L'), ('VTR_Pulse1', 'Side_R'), ('VTR_Pulse2', 'Side_R')):
        j = joint_nodes[names.index(name)]
        check(doc['nodes'][parent[j]]['name'] == parent_name, f'{name} is a child of {parent_name}')

    print("Client's own rigid hit proxies in victor.chr (read here, never by the converter)")
    pak = cf.Pak(options.game / 'mechs/victor.pak')
    proxy = proxies(pak)
    check(len(proxy) == 13, f'{len(proxy)} proxies read')
    chassis = {b: np.stack([p[:, 1], p[:, 0], p[:, 2]], 1) * 100. for b, p in proxy.items()}
    by_native = {}
    for piece in meta['pieces']:
        by_native.setdefault(piece['native_bone'], []).append(piece['bounds_cm'])

    def span(bones):
        boxes = [b for bone in bones for b in by_native.get(bone, [])]
        return np.min([b[0] for b in boxes], axis=0), np.max([b[1] for b in boxes], axis=0)
    # The pelvis, spine and torso proxies are authored hulls around the armour; the limb proxies are thin sticks along their bones.
    for bone, native_bones, axes in (('Bip01 Pelvis', ['Bip01 Pelvis'], ((0, 0), (0, 1), (2, 0), (2, 1))), ('Bip01 Spine', ['Bip01 Spine'], ((1, 0), (1, 1), (2, 0), (2, 1), (0, 0))),
                                     ('Bip01 Spine2', ['COCKPIT', 'Bip01 L Clavicle', 'Bip01 R Clavicle'], ((0, 0), (0, 1)))):
        lo, hi = span(native_bones)
        pts = chassis[bone]
        worst = max(abs((pts.min(0) if side == 0 else pts.max(0))[axis] - (lo if side == 0 else hi)[axis]) for axis, side in axes)
        check(worst < 8, f'{bone}: the proxy hull and the rendered armour share their edges to within {worst:.1f} cm (X {pts.min(0)[0]:.0f}..{pts.max(0)[0]:.0f}, Z {pts.min(0)[2]:.0f}..{pts.max(0)[2]:.0f})')
    for side in 'LR':
        for part in ('Thigh', 'Calf', 'Foot', 'UpperArm', 'Forearm'):
            bone = f'Bip01 {side} {part}'
            lo, hi = span([bone] + ([f'Bip01 {side} Knee'] if part == 'Thigh' else []))
            pts = chassis[bone]
            inside = ((pts.min(0) > lo - 10) & (pts.max(0) < hi + 10)).all()
            check(inside, f'{bone}: its proxy stick lies inside the rendered pieces on that bone')
    check(chassis['Bip01 L Forearm'][:, 1].mean() < 0 < chassis['Bip01 R Forearm'][:, 1].mean() and chassis['Bip01 L Foot'][:, 1].mean() < 0 < chassis['Bip01 R Foot'][:, 1].mean(),
          'left proxies land at -Y and right proxies at +Y')
    union = np.concatenate(list(chassis.values()))
    check(union[:, 2].min() > -2 and abs(union[:, 2].min()) < 2, f'the proxies stand on z = 0 too (lowest {union[:, 2].min():.1f} cm)')

    print('Re-derived from the client files with the coordinator\'s measure_native.py formulas (not the converter\'s reader)')
    attachments = {a.get('AName'): a for a in ET.fromstring(pak.read('objects/mechs/victor/victor.cdf').lstrip(b'\xef\xbb\xbf')).iter('Attachment')}
    cell = {}
    for p in pos:
        cell.setdefault(tuple(np.rint(p * 20).astype(np.int64)), 0)
    def present(point):
        c = np.rint(np.asarray(point) * 20).astype(np.int64)
        return any((c[0] + dx, c[1] + dy, c[2] + dz) in cell for dx in (-1, 0, 1) for dy in (-1, 0, 1) for dz in (-1, 0, 1))
    for name in ('vtr_head_cockpit', 'vtr_centre_torso', 'vtr_left_leg_calf', 'vtr_right_arm_forearm', 'vtr_left_arm_forearm_ppc_eh1', 'vtr_left_torso_missile6_mh1', 'vtr_right_torso_laser_eh2'):
        a = attachments[name]
        points, helpers = reference_piece(pak.read(a.get('Binding')), [float(v) for v in a.get('Position').split(',')], [float(v) for v in a.get('Rotation').split(',')])
        missing = sum(not present(c) for c in points)
        check(missing == 0, f'{name}: all {len(points):,} reference vertices are in the GLB at 0.5 mm ({missing} missing)')
        for h, point in helpers.items():
            tip = next((v['mouths'][0 if h == 'fire' else int(h[4:]) - 1] for v in meta['tips'].values() if v['piece'] == name and (h == 'fire' or v['piece'].endswith('missile6_mh1'))), None)
            if tip is not None:
                check(np.abs(np.array(tip) - point).max() < .01, f'{name}: helper {h} {np.round(point, 2).tolist()} is the exported tip')

    print('Cockpit silhouette (CockpitDoll)')
    doll = json.loads(doc['nodes'][1]['extras']['CockpitDoll'])
    check(len(doll) == 35 and all(d['bone'] in names for d in doll) and {d['region'] for d in doll} == set(range(8)), f'{len(doll)} parts, one per piece, on real joints, covering all eight regions')
    closed = True
    for d in doll:
        edges = {}
        t = np.array(d['indices']).reshape(-1, 3)
        for a, b, c in t:
            for e in ((a, b), (b, c), (c, a)):
                edges[e] = edges.get(e, 0) + 1
        closed &= all(edges.get((b, a)) == n for (a, b), n in edges.items()) and max(edges.values()) == 1 and t.max() < len(d['points'])
    check(closed, 'every silhouette is a closed, consistently wound hull')

    print('Cockpit interior and bound controls, SM_DragonSlayerCockpit.glb')
    ck = Gltf(out / 'SM_DragonSlayerCockpit.glb')
    cd = ck.doc
    check('skins' not in cd and len(cd['meshes']) == 1 and cd['nodes'][0].get('mesh') == 0 and len(cd['nodes']) == 1, 'one static mesh node with no transform of its own')
    prims = cd['meshes'][0]['primitives']
    per_prim = []
    for prim in prims:
        a = prim['attributes']
        p = gltf_to_chassis(ck.accessor(a['POSITION']))
        t = ck.accessor(prim['indices']).astype(np.int64).reshape(-1, 3)
        uv = ck.accessor(a['TEXCOORD_0'])
        check(np.isfinite(uv).all() and t.max() < len(p), f"{cd['materials'][prim['material']]['name']}: {len(p):,} vertices, {len(t):,} triangles")
        per_prim.append((p, t))
    shell_count = len(meta['materials']['cockpit']) - len(meta['controls'])
    cpos = np.concatenate([p for p, _ in per_prim])
    shell_triangles = sum(len(t) for _, t in per_prim[:shell_count])
    control_triangles = sum(len(t) for _, t in per_prim[shell_count:])
    check(shell_triangles == meta['triangles']['cockpit_shell'] == 19177, f'the shell keeps its {shell_triangles:,} client triangles, in the first {shell_count} primitives and the same material order')
    check(control_triangles == meta['triangles']['cockpit_controls'] == 726 and len(prims) == shell_count + 2, f'the controls add {control_triangles} triangles in two more primitives')
    check(np.abs(cpos.min(0) - meta['bounds_cm']['cockpit'][0]).max() < .01 and np.abs(cpos.max(0) - meta['bounds_cm']['cockpit'][1]).max() < .01, 'bounds match the metadata')
    eye_inside = ((cpos.min(0) < eye) & (eye < cpos.max(0))).all()
    check(eye_inside, f'the eye {eye.round(1).tolist()} is inside the interior\'s bounds {cpos.min(0).round(0).tolist()} .. {cpos.max(0).round(0).tolist()}')
    cockpit_bone = np.array(meta['eye']['cockpit_bone_cm'])
    check(np.abs((cpos.min(0) + cpos.max(0)) / 2 - cockpit_bone).max() < 60, 'the interior is centred on the COCKPIT bone: one feet-origin transform registers it with the exterior')
    check([m['name'] for m in cd['materials']] == meta['materials']['cockpit'], 'material slots are the client\'s cockpit sub-materials, then control_joystick and control_throttle')
    shell_pos = np.concatenate([p for p, _ in per_prim[:shell_count]])

    cockpit_att = attachments['cockpit']
    cockpit_q = [float(v) for v in cockpit_att.get('Rotation').split(',')]
    cockpit_p = [float(v) for v in cockpit_att.get('Position').split(',')]
    after = lambda pt: tuple(v + a for v, a in zip(ref_rotation(pt, cockpit_q), cockpit_p))
    pilot_cdf = ET.fromstring(pak.read('objects/mechs/victor/cockpit_standard/victor_a_cockpit_standard.cdf').lstrip(b'\xef\xbb\xbf'))
    pilot_bones = {b['name']: b for b in cf.bones(cf.Pak(options.game / 'Objects.pak').read('objects/characters/pilot/pilot.chr'))}
    objects = cf.Pak(options.game / 'Objects.pak')
    cockpit_cells = {tuple(np.rint(p * 20).astype(np.int64)) for p in cpos}
    for index, att in enumerate(a for a in pilot_cdf.iter('Attachment') if a.get('AName') in ('control_joystick', 'control_throttle')):
        name = att.get('AName')
        position = [float(v) for v in att.get('Position').split(',')]
        bone = pilot_bones[att.get('BoneName')]['world'][:, 3]
        check(np.abs(np.array(position) - bone).max() < 1e-4, f'{name}: the CDF attachment is bone {att.get("BoneName")} of pilot.chr at its bind pose {np.round(position, 3).tolist()} m (the neutral pose)')
        points, _ = reference_piece(objects.read(att.get('Binding')), position, [float(v) for v in att.get('Rotation').split(',')], after)
        record = meta['controls'][name]
        control_pos, control_tri = per_prim[shell_count + index]
        check(cd['materials'][prims[shell_count + index]['material']]['name'] == name == record['material'], f'{name}: has its own material slot, primitive {shell_count + index}')
        missing = sum(not any((c[0] + dx, c[1] + dy, c[2] + dz) in {tuple(np.rint(q * 20).astype(np.int64)) for q in control_pos} for dx in (-1, 0, 1) for dy in (-1, 0, 1) for dz in (-1, 0, 1))
                      for c in (np.rint(np.asarray(pt) * 20).astype(np.int64) for pt in points))
        check(missing == 0 and len(control_pos) == record['vertices'], f'{name}: all {len(points)} reference vertices (measure_native.py formulas, mech COCKPIT attachment applied) are in the GLB at 0.5 mm')
        centre = (control_pos.min(0) + control_pos.max(0)) / 2
        check(np.abs(control_pos.min(0) - np.array(record['bounds_cm'][0])).max() < .01 and np.abs(control_pos.max(0) - np.array(record['bounds_cm'][1])).max() < .01, f'{name}: bounds {record["bounds_cm"][0]} .. {record["bounds_cm"][1]} match the metadata')
        side_ok = centre[1] > 0 if name == 'control_joystick' else centre[1] < 0
        check(side_ok and centre[2] < eye[2] - 30 and (cpos.min(0) < control_pos.min(0)).all() and (control_pos.max(0) < cpos.max(0)).all(),
              f'{name}: {"right" if name == "control_joystick" else "left"} of the pilot, {eye[2] - centre[2]:.0f} cm below the eye, inside the interior')
        gap = min(np.sqrt(((shell_pos[::5] - q) ** 2).sum(1)).min() for q in control_pos[::10])
        check(gap < 60, f'{name}: stands {gap:.0f} cm from the nearest shell surface (on the console, not floating)')

    print('Materials and textures')
    for skin in ('stock', 'hero_a'):
        slots = materials['skins'][skin]['slots']
        check(set(meta['materials']['exterior']) <= set(slots), f'{skin}: every exterior material slot has a record')
        for slot, rec in slots.items():
            for kind, m in rec['maps'].items():
                if m['file'] and kind in ('Diffuse', 'Specular', 'Bumpmap', 'SubSurface'):
                    check((out / m['file']).exists(), f'{skin}/{slot}/{kind}: {m["file"]} ({m["format"]}, {m["size"][0]}x{m["size"][1]})')
                elif kind in ('Diffuse', 'Specular', 'Bumpmap', 'SubSurface'):
                    check(False, f'{skin}/{slot}/{kind}: {m["client_path"]} {m["note"]}')
    p = materials['skins']['hero_a']['paint_stats']
    print(f"        Dragon Slayer paint: primary {p['primary_srgb']}, secondary {p['secondary_srgb']}, tertiary {p['tertiary_srgb']}")
    for slot, rec in materials['cockpit']['slots'].items():
        for kind, m in rec['maps'].items():
            if kind in ('Diffuse',) and m['file']:
                check((out / m['file']).exists(), f'cockpit/{slot}/{kind}: {m["file"]}')
    panels = materials['cockpit']['slots']['cockpit_sharedpanels']
    for slot in ('control_joystick', 'control_throttle'):
        rec = materials['cockpit']['slots'][slot]
        files = {k: m['file'] for k, m in rec['maps'].items() if k in ('Diffuse', 'Specular', 'Bumpmap')}
        check(rec['client_sub_material'] == 'cockpit_sharedpanels' and rec['override_material'].endswith('jenner_a_cockpit_standard') and all(files.values()) and all((out / f).exists() for f in files.values()),
              f'{slot}: the client binds it to sub-material cockpit_sharedpanels of {rec["override_material"].split("/")[-1]}; maps {sorted(f.split("/")[-1] for f in files.values())} exist')
        check(files == {k: m['file'] for k, m in panels['maps'].items() if k in files} and rec['tint'] == panels['tint'] and rec['shader'].lower() == panels['shader'].lower(),
              f'{slot}: its maps and tint are the shell\'s own cockpit_sharedpanels')
    print('\n' + ('ALL CHECKS PASSED' if not FAILS else f'{len(FAILS)} CHECKS FAILED'))
    return 1 if FAILS else 0


if __name__ == '__main__':
    sys.exit(main())
