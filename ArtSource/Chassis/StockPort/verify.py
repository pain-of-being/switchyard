"""Re-read a stock port's GLBs with an independent glTF reader and check them against its report.

    uv run --offline --python 3.11 --with numpy python ArtSource/Chassis/StockPort/verify.py <Chassis>

Checks the rig the runtime requires, the ports, tubes, guns and covers, the eye, the pilot-view joints, that each joint carries
the triangles the report says, that every joint's world bind position matches the report, the cockpit's triangle count, the
material slots and their converted maps, and the hit model's regions.
"""
import argparse
import json
import struct
import sys
from collections import Counter
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[3]
REQUIRED = ('Root', 'Pelvis', 'Torso', 'Cockpit', 'Side_L', 'Side_R', 'Pod_L', 'Pod_R', 'UpperArm_L', 'UpperArm_R', 'Forearm_L',
            'Forearm_R', 'Thigh_L', 'Thigh_R', 'Shin_L', 'Shin_R', 'Hock_L', 'Hock_R', 'Foot_L', 'Foot_R', 'Exhaust_L', 'Exhaust_R')
TYPES = {5126: '<f4', 5123: '<u2', 5125: '<u4'}
WIDTH = dict(SCALAR=1, VEC2=2, VEC3=3, VEC4=4, MAT4=16)


def read_glb(path):
    data = path.read_bytes()
    magic, version, length = struct.unpack_from('<4sII', data)
    assert magic == b'glTF' and version == 2 and length == len(data), path
    size, kind = struct.unpack_from('<I4s', data, 12)
    document = json.loads(data[20:20 + size])
    blob = data[20 + size + 8:]

    def accessor(i):
        a = document['accessors'][i]
        view = document['bufferViews'][a['bufferView']]
        return np.frombuffer(blob, TYPES[a['componentType']], a['count'] * WIDTH[a['type']], view['byteOffset']).reshape(a['count'], -1)
    return document, accessor


def check(chassis, reports=ROOT / 'Saved/StockPort'):
    folder = reports / chassis
    report = json.loads((folder / f'{chassis}.json').read_text())
    problems = []

    def need(ok, text):
        if not ok:
            problems.append(text)

    document, accessor = read_glb(folder / f'SK_{chassis}.glb')
    nodes = document['nodes']
    skin = document['skins'][0]
    names = [nodes[j]['name'] for j in skin['joints']]
    parent = {nodes[c]['name']: n['name'] for n in nodes for c in n.get('children', [])}
    for name in REQUIRED + ('Port_Eye', 'Canopy', 'HullShell'):
        need(name in names, f'missing joint {name}')
    for name, joint in report['joints'].items():
        need(parent.get(name) == joint['parent'] or (joint['parent'] is None and name == 'Root'), f'{name} parent {parent.get(name)} != {joint["parent"]}')
    # World bind positions: Root rotates Blender axes into glTF; children translate in Blender axes (x fwd, y left, z up, metres).
    world = {}
    for name in names:
        node = next(n for n in nodes if n['name'] == name)
        t = np.array(node.get('translation', [0, 0, 0])) * 100
        world[name] = (world[parent[name]] if parent.get(name) in world else np.zeros(3)) + np.array([t[0], -t[1], t[2]])
    for name, joint in report['joints'].items():
        need(np.abs(world[name] - joint['position_cm']).max() < .01, f'{name} at {world[name]} != {joint["position_cm"]}')
    # Each inverse bind matrix (column-major) undoes Root's rotation and the joint's glTF position.
    ibm = accessor(skin['inverseBindMatrices']).reshape(-1, 4, 4)
    root_inverse = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], dtype=np.float64).T
    for i, name in enumerate(names):
        m = ibm[i].T
        gltf = np.array([world[name][0], world[name][2], world[name][1]]) * .01
        need(np.abs(m[:3, :3] - root_inverse).max() < 1e-6 and np.abs(m[:3, 3] + root_inverse @ gltf).max() < 1e-4, f'{name} inverse bind')
    # Triangles carried by each joint.
    carried = Counter()
    for prim in document['meshes'][0]['primitives']:
        joints = accessor(prim['attributes']['JOINTS_0'])[:, 0]
        weights = accessor(prim['attributes']['WEIGHTS_0'])
        need(np.allclose(weights[:, 0], 1) and np.allclose(weights[:, 1:], 0), 'non-rigid weights')
        tri = accessor(prim['indices']).reshape(-1, 3)
        per = joints[tri]
        need((per == per[:, :1]).all(), 'a triangle spans two joints')
        for j, n in Counter(per[:, 0].tolist()).items():
            carried[names[j]] += n
    expected = Counter()
    for piece in report['pieces']:
        expected[piece['joint']] += piece['triangles']
    need(carried == expected, f'joint triangles {dict(carried)} != {dict(expected)}')
    need(sum(carried.values()) == report['triangles']['exterior_all'], 'exterior triangle total')
    for pv, total in report['pilot_view']['triangles'].items():
        need(carried[pv] == total and total > 0, f'pilot-view joint {pv} carries {carried[pv]}')
    for joint in ('Cockpit', 'Pod_L', 'Pod_R', 'Exhaust_L', 'Exhaust_R', 'Hock_L', 'Hock_R', 'Port_Eye'):
        need(carried[joint] == 0, f'{joint} should carry nothing')
    tubes = 0
    for mount, port in report['ports'].items():
        base = f'Port_{mount}'
        need(base in names and f'{base}_Gun' in names and carried[f'{base}_Gun'] > 0, f'{base} or its gun missing')
        need((f'{base}_Cover' in names) == bool(port['cover']) and (not port['cover'] or carried[f'{base}_Cover'] > 0), f'{base} cover')
        need(parent[base] == port['section'] and parent[f'{base}_Gun'] == port['section'], f'{base} parent')
        count = len([n for n in names if n.startswith(base + '_Tube_')])
        need(count == len(port['tubes']), f'{base} has {count} tubes')
        tubes += count
    eye = report['eye']
    w, *xyz = eye['cockpit_rotation_wxyz']
    v = np.array(eye['view_offset_m'])
    axis = np.array(xyz)
    turned = v + 2 * np.cross(axis, np.cross(axis, v) + w * v) / (w * w + axis @ axis)
    offset = turned[[1, 0, 2]] * 100
    need(np.abs(world['Port_Eye'] - (np.array(eye['cockpit_attachment_cm']) + offset)).max() < .01, 'Port_Eye != COCKPIT + ViewOffset')
    materials = json.loads((folder / 'Materials.json').read_text())
    need([m['name'] for m in document['materials']] == materials['exterior_slot_order'], 'exterior slot order')
    for slot in materials['exterior_slot_order']:
        for role, spec in materials['skins']['stock']['slots'][slot]['maps'].items():
            need(spec.get('file') is None or (folder / spec['file']).is_file(), f'{slot} {role} file')

    cockpit, cockpit_accessor = read_glb(folder / f'SM_{chassis}Cockpit.glb')
    cockpit_triangles = sum(len(cockpit_accessor(p['indices'])) // 3 for p in cockpit['meshes'][0]['primitives'])
    need(cockpit_triangles == report['triangles']['cockpit'], f'cockpit triangles {cockpit_triangles}')
    need([m['name'] for m in cockpit['materials']] == materials['cockpit_slot_order'], 'cockpit slot order')

    hits = json.loads((folder / 'Hits.json').read_text())
    need({p['region'] for p in hits['pieces']} == set(range(8)), 'hit regions')
    need(all(p['bone'] in names for p in hits['pieces']), 'hit bones')
    need(sum(len(p['indices']) // 3 for p in hits['pieces']) == hits['triangles'], 'hit triangles')
    expected = {a['name']: a['triangles'] for a in hits['attachments']}
    emitted = Counter()
    for hit in hits['pieces']:
        if 'attachment' in hit:
            emitted[hit['attachment']] += len(hit['indices']) // 3
    need(emitted == expected and sum(emitted.values()) + hits['body_triangles'] == hits['triangles'], 'fitted hit surfaces')
    need(len(hits['targets']) == 8, 'target centres')
    print(f'{chassis}: {len(names)} joints, {sum(carried.values()):,} skinned and {cockpit_triangles:,} cockpit triangles, '
          f'{len(report["ports"])} ports with {tubes} tubes, {hits["triangles"]} hit triangles -',
          'OK' if not problems else f'{len(problems)} problems')
    for p in problems:
        print('  ', p)
    return not problems


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chassis', nargs='*', default=['Stalker', 'Centurion', 'Catapult', 'Trebuchet', 'Locust'])
    parser.add_argument('--reports', type=Path, default=ROOT / 'Saved/StockPort')
    options = parser.parse_args()
    sys.exit(0 if all([check(c, options.reports) for c in options.chassis]) else 1)
