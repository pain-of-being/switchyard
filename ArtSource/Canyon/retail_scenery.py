"""Read Canyon brush placements, model geometry and physical proxies from a local MWO client.
"""
import collections
import json
import os
import struct
import zipfile

import numpy as np

MODEL_PAKS = ('Desert_ig.pak', 'ForestColony_ig.pak', 'CausticValley_ig.pak', 'RiverCity_ig.pak', 'FrozenCity_ig.pak')
TILE = 512.
ORIGIN = np.array([2048., 2048., 180.])  # MWO x, y, z of the glTF origin.

NODE, MESH, STREAM, SUBSETS, MTLNAME, PHYS = 0xCCCC000B, 0xCCCC0000, 0xCCCC0016, 0xCCCC0017, 0xCCCC0014, 0xCCCC0018
PHYS_DEFAULT = 0x1000

# Model path fragments, first match wins. None drops the model.
GROUPS = (
    ('skyboxes/', None),                    # Sky cards, distant cities and the terrain shadow sheets.
    ('rivercity_oilstreak', None),          # Flat stain sheets.
    ('cn_sludgestream', None),              # Flowing sludge sheet.
    ('engineassets/', None),                # The engine's missing-model placeholder.
    ('%level%', 'Blocker'),                 # The level's invisible collision boxes.
    ('cn_rockbridges/', 'RockBridge'),
    ('cn_railway/', 'Rail'),
    ('forestcolony_rock', 'Rock'), ('forestcolony_cliffs/', 'Rock'), ('ap_rockfield/', 'Rock'),
    ('cn_scrapyard/', 'Debris'), ('cn_dumptruck', 'Debris'), ('td_debris', 'Debris'), ('td_mechs_damage', 'Debris'),
    ('cn_flora', 'Debris'),
    ('', 'Structure'),
)
STONE_WORDS = ('rock', 'cliff', 'hoodo', 'conc', 'sidewalk', 'asphalt', 'sulfur', 'stone', 'cement')


def group_of(model):
    for key, group in GROUPS:
        if key in model:
            return group


# --- Level placements ------------------------------------------------------------------------------------------

def asset_tables(dat):
    assert dat[0] == 24 and struct.unpack_from('<i', dat, 4)[0] == len(dat)
    o = 32
    o += 4 + 336 * struct.unpack_from('<i', dat, o)[0]
    count = struct.unpack_from('<i', dat, o)[0]
    models = [dat[o + 4 + i * 256:o + 260 + i * 256].split(b'\0')[0].decode() for i in range(count)]
    o += 4 + 256 * count
    count = struct.unpack_from('<i', dat, o)[0]
    materials = [dat[o + 4 + i * 256:o + 260 + i * 256].split(b'\0')[0].decode() for i in range(count)]
    return models, materials


def read_placements(dat, object_tree):
    """Every static brush in terrain.dat: model path, 3x4 world matrix, placed box and material override."""
    models, materials = asset_tables(dat)
    sizes = {1: 104, 2: 64, 7: 120, 12: 72}
    placements = []

    def node(at):
        version, mask = struct.unpack_from('<hH', dat, at)
        block = struct.unpack_from('<i', dat, at + 28)[0]
        assert version == 4
        p, end = at + 32, at + 32 + block
        while p < end:
            kind = struct.unpack_from('<I', dat, p)[0]
            if kind == 1:
                index = struct.unpack_from('<H', dat, p + 36)[0]
                material = struct.unpack_from('<i', dat, p + 96)[0]
                placements.append(dict(offset=p, model=models[index],
                    matrix=np.array(struct.unpack_from('<12f', dat, p + 44), dtype=np.float64).reshape(3, 4),
                    box=np.array(struct.unpack_from('<6f', dat, p + 4), dtype=np.float64).reshape(2, 3),
                    material=materials[material] if 0 <= material < len(materials) else ''))
            if kind in sizes:
                p += sizes[kind]
            elif kind == 9:     # Water volume: fixed part, then its vertices. Step to the next record that parses.
                p += 124 + 12 * struct.unpack_from('<I', dat, p + 120)[0]
                while p < end and not plausible(p):
                    p += 4
            else:               # Roads and anything else with a variable tail.
                p += 44
                while p < end and not plausible(p):
                    p += 4
        at = end
        for bit in range(8):
            if mask >> bit & 1:
                at = node(at)
        return at

    def plausible(p):
        kind = struct.unpack_from('<I', dat, p)[0]
        box = struct.unpack_from('<6f', dat, p + 4)
        return (1 <= kind <= 30 and all(np.isfinite(box)) and all(abs(v) < 2e5 for v in box)
            and all(box[i] <= box[i + 3] for i in range(3)) and struct.unpack_from('<I', dat, p + 40)[0] == 0)

    if node(object_tree) != len(dat):
        raise ValueError('The object tree does not end with the terrain file')
    return placements


# --- Models ----------------------------------------------------------------------------------------------------

def read_chunks(b):
    assert b[:6] == b'CryTek', b[:8]
    kind, version, table = struct.unpack_from('<III', b, 8)
    assert version == 0x745, hex(version)
    count = struct.unpack_from('<I', b, table)[0]
    return {i: (t, v, o) for t, v, o, i, s in (struct.unpack_from('<IIIII', b, table + 4 + k * 20) for k in range(count))}


def read_model(b):
    """A compiled static CGF as triangle soups in the model's own frame, metres.

    Returns dict(visual={'Stone': (pos, nrm, uv, tri), 'Alloy': ...}, collision=(pos, tri), stats)."""
    ch = read_chunks(b)
    top = min(o for t, v, o in ch.values() if t == MTLNAME)
    sub_count = struct.unpack_from('<i', b, top + 156)[0]
    sub_ids = struct.unpack_from('<%di' % sub_count, b, top + 160) if sub_count else ()

    def material(index):
        at = ch[sub_ids[index]][2] if sub_ids and index < len(sub_ids) else top
        return b[at + 24:at + 152].split(b'\0')[0].decode('latin1').lower(), struct.unpack_from('<i', b, at + 152)[0]

    visual = collections.defaultdict(lambda: ([], [], [], []))
    solid_pos, solid_tri, solid_count = [], [], 0
    stats = dict(nodes=[], proxies=0, boxes=0, shared=0)
    boxes = []  # The box each drawn mesh stores for itself, which the engine places.

    def add_solid(pos, tri):
        nonlocal solid_count
        solid_pos.append(pos)
        solid_tri.append(tri + solid_count)
        solid_count += len(pos)

    for i, (t, v, o) in sorted(ch.items()):
        if t != NODE:
            continue
        name = b[o + 16:o + 80].split(b'\0')[0].decode('latin1')
        obj = struct.unpack_from('<i', b, o + 80)[0]
        if obj not in ch or ch[obj][0] != MESH:
            continue
        mo = ch[obj][2]
        flags, flags2, nverts, nidx, nsub, subsets_id = struct.unpack_from('<6i', b, mo + 16)
        streams = struct.unpack_from('<16i', b, mo + 44)
        drawn = bool(streams[0]) and not flags & 1
        pos = nrm = uv = idx = subsets = None
        if drawn:
            def stream(kind, width, code):
                if not streams[kind]:
                    return None
                so = ch[streams[kind]][2]
                f, typ, count, size = struct.unpack_from('<iiii', b, so + 16)
                assert typ == kind
                if size != width:
                    return None
                return np.frombuffer(b, dtype=code, count=count * (width // np.dtype(code).itemsize), offset=so + 40)
            pos = stream(0, 12, '<f4').reshape(-1, 3).astype(np.float64)
            nrm = stream(1, 12, '<f4')
            nrm = nrm.reshape(-1, 3).astype(np.float64) if nrm is not None else None
            uv = stream(2, 8, '<f4')
            uv = uv.reshape(-1, 2).astype(np.float32) if uv is not None else np.zeros((len(pos), 2), np.float32)
            idx = stream(5, 2, '<u2')
            idx = idx.astype(np.int64) if idx is not None else stream(5, 4, '<u4').astype(np.int64)
            so = ch[subsets_id][2]
            subsets = [struct.unpack_from('<5i', b, so + 32 + k * 36) for k in range(struct.unpack_from('<i', b, so + 20)[0])]
        # Helper meshes ($physics_proxy, $occlusion, $lod) are never drawn.
        if drawn and not name.startswith('$'):
            for first, count, first_vert, vert_count, mat in subsets:
                label, phys = material(mat)
                if 'proxy' in label or 'occlu' in label or 'nodraw' in label:
                    continue
                slot = 'Stone' if any(w in label for w in STONE_WORDS) else 'Alloy'
                tri = idx[first:first + count].reshape(-1, 3)
                p, n, u, k = visual[slot]
                base = sum(len(a) for a in p)
                used, inverse = np.unique(tri, return_inverse=True)
                p.append(pos[used])
                n.append(nrm[used] if nrm is not None else np.zeros((len(used), 3)))
                u.append(uv[used])
                k.append(inverse.reshape(-1, 3) + base)
            stats['nodes'].append(name)
            stored = struct.unpack_from('<6f', b, mo + 124)
            boxes.append((np.array(stored[:3], dtype=np.float64), np.array(stored[3:], dtype=np.float64)))
        for pid in struct.unpack_from('<4i', b, mo + 108):
            if not pid:
                continue
            po = ch[pid][2]
            d = b[po + 40:po + 40 + struct.unpack_from('<i', b, po + 16)[0]]
            kind = struct.unpack_from('<i', d, 68)[0]
            if kind == 1 and d[88] == 0:
                # Its own vertex array, already in the model's frame.
                nv, nt = struct.unpack_from('<2i', d, 72)
                tri = np.frombuffer(d, '<u2', nt * 3, 90 + nv * 12).astype(np.int64).reshape(-1, 3)
                assert tri.max() < nv
                add_solid(np.frombuffer(d, '<f4', nv * 3, 90).reshape(-1, 3).astype(np.float64), tri)
                stats['proxies'] += 1
            elif kind == 1:
                # Shares the drawn mesh's vertices: the physicalized subsets are the collision.
                assert drawn
                nt = struct.unpack_from('<i', d, 76)[0]
                chosen = [idx[f:f + c] for f, c, fv, vc, mat in subsets if material(mat)[1] == PHYS_DEFAULT]
                tri = np.concatenate(chosen).reshape(-1, 3) if chosen else idx.reshape(-1, 3)
                assert len(tri) == nt, (name, len(tri), nt)
                used, inverse = np.unique(tri, return_inverse=True)
                add_solid(pos[used], inverse.reshape(-1, 3))
                stats['shared'] += 1
            elif kind == 0:
                basis = np.array(struct.unpack_from('<9f', d, 72), dtype=np.float64).reshape(3, 3)
                centre = np.array(struct.unpack_from('<3f', d, 112), dtype=np.float64)
                half = np.array(struct.unpack_from('<3f', d, 124), dtype=np.float64)
                corners = np.array([[x, y, z] for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)]) * half
                add_solid(centre + corners @ basis, BOX_TRIANGLES)
                stats['boxes'] += 1
            else:
                raise ValueError('physics primitive %d in %s' % (kind, name))
    out = {slot: (np.concatenate(p), np.concatenate(n), np.concatenate(u), np.concatenate(k))
        for slot, (p, n, u, k) in visual.items()}
    if boxes:
        stats['box'] = np.array([np.min([low for low, high in boxes], axis=0), np.max([high for low, high in boxes], axis=0)])
    collision = (np.concatenate(solid_pos), np.concatenate(solid_tri)) if solid_pos else None
    return dict(visual=out, collision=collision, stats=stats)


BOX_TRIANGLES = np.array([[0, 1, 3], [0, 3, 2], [4, 6, 7], [4, 7, 5], [0, 4, 5], [0, 5, 1],
    [2, 3, 7], [2, 7, 6], [0, 2, 6], [0, 6, 4], [1, 5, 7], [1, 7, 3]])


# --- Output ----------------------------------------------------------------------------------------------------

def to_gltf(points):
    """MWO world metres (x, y, z up) to glTF metres (x, y up, z). A cyclic swap, so handedness is kept."""
    moved = points - ORIGIN
    return np.stack([moved[:, 1], moved[:, 2], moved[:, 0]], axis=1)


MATERIALS = {
    'Stone': dict(pbrMetallicRoughness=dict(baseColorFactor=[.56, .44, .34, 1.], metallicFactor=0., roughnessFactor=.92)),
    'Alloy': dict(pbrMetallicRoughness=dict(baseColorFactor=[.42, .44, .47, 1.], metallicFactor=.6, roughnessFactor=.55)),
    'Proxy': dict(pbrMetallicRoughness=dict(baseColorFactor=[.9, .2, .7, 1.], metallicFactor=0., roughnessFactor=1.)),
    'Blocker': dict(pbrMetallicRoughness=dict(baseColorFactor=[.2, .8, .9, 1.], metallicFactor=0., roughnessFactor=1.)),
}


def write_glb(path, meshes, materials=MATERIALS):
    """meshes: {name: {slot: dict(pos, tri, nrm?, uv?)}}. One identity node per mesh."""
    blob = bytearray()
    views, accessors, gltf_meshes, nodes = [], [], [], []
    slots = [s for s in materials if any(s in m for m in meshes.values())]

    def view(data, target):
        while len(blob) % 4:
            blob.append(0)
        views.append(dict(buffer=0, byteOffset=len(blob), byteLength=len(data), target=target))
        blob.extend(data)
        return len(views) - 1

    def accessor(array, kind, component, target, bounds=False):
        entry = dict(bufferView=view(array.tobytes(), target), componentType=component, count=len(array), type=kind)
        if bounds:
            entry['min'] = [float(v) for v in array.min(axis=0)]
            entry['max'] = [float(v) for v in array.max(axis=0)]
        accessors.append(entry)
        return len(accessors) - 1

    for name in sorted(meshes):
        primitives = []
        for slot in slots:
            part = meshes[name].get(slot)
            if part is None:
                continue
            attributes = dict(POSITION=accessor(part['pos'].astype('<f4'), 'VEC3', 5126, 34962, True))
            if 'nrm' in part:
                attributes['NORMAL'] = accessor(part['nrm'].astype('<f4'), 'VEC3', 5126, 34962)
                attributes['TEXCOORD_0'] = accessor(part['uv'].astype('<f4'), 'VEC2', 5126, 34962)
            primitives.append(dict(attributes=attributes, material=slots.index(slot), mode=4,
                indices=accessor(part['tri'].astype('<u4').reshape(-1), 'SCALAR', 5125, 34963)))
        nodes.append(dict(name=name, mesh=len(gltf_meshes)))
        gltf_meshes.append(dict(name=name, primitives=primitives))
    while len(blob) % 4:
        blob.append(0)
    document = dict(asset=dict(version='2.0', generator='Switchyard private Canyon scenery port'),
        scene=0, scenes=[dict(name='Scenery', nodes=list(range(len(nodes))))], nodes=nodes, meshes=gltf_meshes,
        materials=[dict(name=s, **materials[s]) for s in slots], accessors=accessors, bufferViews=views,
        buffers=[dict(byteLength=len(blob))])
    text = json.dumps(document, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    with open(path, 'wb') as f:
        f.write(struct.pack('<4sII', b'glTF', 2, 28 + len(text) + len(blob)))
        f.write(struct.pack('<I4s', len(text), b'JSON') + text)
        f.write(struct.pack('<I4s', len(blob), b'BIN\0') + bytes(blob))


class Soup:
    """Triangles gathered for one mesh slot."""

    def __init__(self):
        self.pos, self.nrm, self.uv, self.tri, self.count = [], [], [], [], 0

    def add(self, pos, tri, nrm=None, uv=None):
        self.pos.append(pos)
        self.tri.append(tri + self.count)
        self.count += len(pos)
        if nrm is not None:
            self.nrm.append(nrm)
            self.uv.append(uv)

    def part(self):
        out = dict(pos=np.concatenate(self.pos), tri=np.concatenate(self.tri))
        if self.nrm:
            out['nrm'] = np.concatenate(self.nrm)
            out['uv'] = np.concatenate(self.uv)
        return out


def convert(game, output, object_tree):
    output.mkdir(parents=True, exist_ok=True)
    level = zipfile.ZipFile(game / 'Levels/canyonnetwork/level.pak')
    placements = read_placements(level.read('terrain/terrain.dat'), object_tree)
    level_files = {n.lower(): n for n in level.namelist()}
    sources = {}
    for pak in MODEL_PAKS:
        archive = zipfile.ZipFile(game / pak)
        for name in archive.namelist():
            sources.setdefault(name.lower().replace('\\', '/'), (archive, name))

    models, missing = {}, collections.Counter()

    def model(path):
        key = path.lower()
        if key not in models:
            if key.startswith('%level%/'):
                data = level.read(level_files[key[8:]])
            elif key in sources:
                data = sources[key][0].read(sources[key][1])
            else:
                models[key] = None
                return None
            models[key] = read_model(data)
        return models[key]

    visual = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(Soup)))
    solid = collections.defaultdict(lambda: collections.defaultdict(Soup))
    manifest, skipped, box_error = [], collections.Counter(), []
    counts = collections.defaultdict(lambda: collections.Counter())
    for place in sorted(placements, key=lambda p: p['offset']):
        path = place['model']
        group = group_of(path.lower())
        if group is None:
            skipped[path] += 1
            continue
        source = model(path)
        if source is None:
            missing[path] += 1
            continue
        rotation, shift = place['matrix'][:, :3], place['matrix'][:, 3]
        flip = np.linalg.det(rotation) < 0.
        centre = place['box'].mean(axis=0)
        tile = 'X%d_Y%d' % (centre[0] // TILE, centre[1] // TILE)
        entry = dict(model=path, group=group, tile=tile, record=place['offset'], material=place['material'],
            position=[round(float(v), 3) for v in to_gltf(shift[None])[0]],
            box_min=[round(float(v), 3) for v in to_gltf(place['box'][:1])[0]],
            box_max=[round(float(v), 3) for v in to_gltf(place['box'][1:])[0]], triangles=0, collision_triangles=0)
        drawn = []
        if group != 'Blocker':
            normal_matrix = np.linalg.inv(rotation)
            for slot, (pos, nrm, uv, tri) in source['visual'].items():
                world = pos @ rotation.T + shift
                normals = nrm @ normal_matrix
                length = np.linalg.norm(normals, axis=1, keepdims=True)
                normals = np.where(length > 1e-9, normals / np.maximum(length, 1e-9), [0., 0., 1.])
                drawn.append(world)
                visual[group]['SM_RC_%s_%s' % (group, tile)][slot].add(to_gltf(world), tri[:, ::-1] if flip else tri,
                    np.stack([normals[:, 1], normals[:, 2], normals[:, 0]], axis=1), uv)
                entry['triangles'] += len(tri)
                counts[group][slot] += len(tri)
        if source['collision'] is not None:
            pos, tri = source['collision']
            slot = 'Blocker' if 'entitiesonly' in place['material'].lower() else 'Proxy'
            solid['SM_RC_Collision_%s' % tile][slot].add(to_gltf(pos @ rotation.T + shift), tri[:, ::-1] if flip else tri)
            entry['collision_triangles'] = len(tri)
            counts['Collision'][slot] += len(tri)
        if drawn:
            # The level stores each placement's world box: the box around the model's own stored box once placed.
            # The converted model must give the same one, and no converted vertex may lie outside it.
            low, high = source['stats']['box']
            corners = np.array([[x, y, z] for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])])
            corners = corners @ rotation.T + shift
            points = np.concatenate(drawn)
            error = max(np.abs(corners.min(axis=0) - place['box'][0]).max(), np.abs(corners.max(axis=0) - place['box'][1]).max(),
                (place['box'][0] - points.min(axis=0)).max(), (points.max(axis=0) - place['box'][1]).max())
            entry['box_error'] = round(float(error), 4)
            box_error.append((float(error), path, place['offset']))
        counts[group]['placements'] += 1
        manifest.append(entry)

    written = {}
    for group, meshes in sorted(visual.items()):
        name = 'Scenery_%s.glb' % group
        write_glb(os.path.join(output, name), {m: {s: soup.part() for s, soup in slots.items()} for m, slots in meshes.items()})
        written[name] = sorted(meshes)
    if solid:
        write_glb(os.path.join(output, 'Scenery_Collision.glb'),
            {m: {s: soup.part() for s, soup in slots.items()} for m, slots in solid.items()})
        written['Scenery_Collision.glb'] = sorted(solid)
    box_error.sort(reverse=True)
    without_collision = collections.Counter(e['model'] for e in manifest if not e['collision_triangles'])
    report = dict(placements_in_level=len(placements), converted=len(manifest),
        counts={g: dict(c) for g, c in counts.items()}, files=written,
        skipped_by_rule=dict(skipped), missing_models=dict(missing), without_collision=dict(without_collision),
        box_check=dict(placements=len(box_error), worst_metres=[dict(error=round(e, 4), model=m, record=r) for e, m, r in box_error[:12]],
            within_5cm=sum(e <= .05 for e, m, r in box_error), within_50cm=sum(e <= .5 for e, m, r in box_error)))
    json.dump(manifest, open(os.path.join(output, 'Scenery_manifest.json'), 'w'), indent=0)
    json.dump(report, open(os.path.join(output, 'Scenery_report.json'), 'w'), indent=1)
    print(f"Wrote {len(manifest)} scenery placements to {output}")
