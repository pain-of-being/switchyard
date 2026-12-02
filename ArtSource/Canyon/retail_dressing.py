"""Convert the intact Testing Grounds fences, rocks, vegetation and physical proxies.
"""
import collections
import json
import os
import re
import struct
import xml.etree.ElementTree as ET
import zipfile

import numpy as np
from PIL import Image

import retail_materials as textured
import retail_scenery as base

LAYERS = ('main', 'traininggrounds')
MODEL_KEYS = ('objModel', 'object_Model', 'Geometry')
GROUPS = (('cn_rock_rollaway', 'Rock', 'Stone'), ('fence', 'Fence', 'Alloy'), ('cn_flora', 'Flora', 'Foliage'))
MAX_SIDE = 1024


def quaternion_matrix(w, x, y, z):
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mission_placements(level):
    """Model entities on the wanted layers: (group, fallback, model path, 3x3, position, name)."""
    root = ET.fromstring(level.read('mission_mission0.xml'))
    placed, seen, others = [], collections.Counter(), collections.Counter()
    for entity in root.find('Objects'):
        layer = entity.get('Layer', '')
        path = next((node.get(key) for node in entity.iter() for key in MODEL_KEYS if node.get(key)), None)
        if layer not in LAYERS:
            if path:
                others[layer] += 1
            continue
        seen[(layer, entity.get('EntityClass') or entity.get('Type') or entity.tag)] += 1
        if not path or entity.get('HiddenInGame') == '1' or not entity.get('Pos'):
            continue
        low = path.lower()
        group, fallback = next(((g, f) for key, g, f in GROUPS if key in low), ('Prop', 'Alloy'))
        rotation = quaternion_matrix(*[float(v) for v in entity.get('Rotate', '1,0,0,0').split(',')])
        scale = np.array([float(v) for v in entity.get('Scale', '1,1,1').split(',')])
        placed.append(dict(group=group, fallback=fallback, model=low, rotation=rotation * scale,
            position=np.array([float(v) for v in entity.get('Pos').split(',')]), name=entity.get('Name', ''),
            layer=layer, kind=entity.get('EntityClass', '')))
    return placed, seen, others


def groundcover_placements(dat, object_tree):
    """The level's painted vegetation: one record per bush, turned about the vertical only."""
    groups = [dat[36 + i * 336:292 + i * 336].split(b'\0')[0].decode().lower()
        for i in range(struct.unpack_from('<i', dat, 32)[0])]
    placed = []

    def node(at):
        version, mask = struct.unpack_from('<hH', dat, at)
        p, end = at + 32, at + 32 + struct.unpack_from('<i', dat, at + 28)[0]
        while p < end:
            kind = struct.unpack_from('<I', dat, p)[0]
            if kind == 2:
                # The turn is a byte of a full circle. Fitted to the stored boxes, which are only approximate.
                angle = dat[p + 61] / 255. * 2. * np.pi
                c, s = np.cos(angle), np.sin(angle)
                placed.append(dict(group='Groundcover', fallback='Foliage', layer='terrain.dat', kind='Vegetation',
                    model=groups[struct.unpack_from('<H', dat, p + 36)[0]], name='',
                    rotation=np.array([[c, -s, 0.], [s, c, 0.], [0., 0., 1.]]) * struct.unpack_from('<f', dat, p + 56)[0],
                    position=np.array(struct.unpack_from('<3f', dat, p + 44), dtype=np.float64)))
            if kind not in (1, 2, 7, 12):
                break   # A block's bushes come before anything with a variable length.
            p += {1: 104, 2: 64, 7: 120, 12: 72}[kind]
        at = end
        for bit in range(8):
            if mask >> bit & 1:
                at = node(at)
        return at

    node(object_tree)
    return placed


def convert(game, output, object_tree):
    library = textured.Library(game)
    level = zipfile.ZipFile(game / 'Levels/canyonnetwork/level.pak')
    sources = {}
    for pak in base.MODEL_PAKS:
        archive = zipfile.ZipFile(game / pak)
        for name in archive.namelist():
            sources.setdefault(name.lower().replace('\\', '/'), (archive, name))
    placed, seen, others = mission_placements(level)
    cover = groundcover_placements(level.read('terrain/terrain.dat'), object_tree)

    drawn_models, solid_models = {}, {}

    def drawn(path):
        if path not in drawn_models:
            drawn_models[path] = textured.read_model(sources[path][0].read(sources[path][1])) if path in sources else None
        return drawn_models[path]

    def lite(path):
        reduced = path[:-4] + '_lod1.cgf'
        return reduced if reduced in sources else path

    slots, by_key, taken = {}, {}, collections.Counter()

    def slot_for(entry, fallback, origin):
        if entry is None:
            key = ('', fallback)
        else:
            diffuse = library.texture(entry['maps'].get('Diffuse', '')) if entry['maps'].get('Diffuse') else None
            key = (diffuse or '', tuple(entry['tint']), tuple(entry['tile']), max(entry['alpha_test'], 0.),
                entry['opacity'], entry['shader'].lower() == 'nodraw', fallback, entry['backlight'])
        if key not in by_key:
            if entry is None:
                name = fallback
                record = dict(diffuse=None, tint=[1., 1., 1.], tile=[1., 1.], fallback=fallback, resolved=False)
            else:
                stem = os.path.basename(key[0])[:-4] if key[0] else (entry['name'] or fallback)
                stem = 'RM_' + re.sub(r'[^A-Za-z0-9]+', '_', re.sub(r'_(dif|diff|sdf)$', '', stem)).strip('_')
                taken[stem] += 1
                name = stem if taken[stem] == 1 else '%s_v%d' % (stem, taken[stem])
                record = dict(diffuse=None, source_texture=key[0] or None, tint=list(key[1]), tile=list(key[2]),
                    alpha_test=key[3], opacity=key[4], hidden=key[5], fallback=fallback, resolved=True,
                    shader=entry['shader'], surface=entry['surface'], features=entry['features'], backlight=entry['backlight'],
                    other_maps={k: v for k, v in entry['maps'].items() if k != 'Diffuse'})
            record.update(triangles=0, sources=[], groups=[])
            slots[name] = record
            by_key[key] = name
        name = by_key[key]
        if origin not in slots[name]['sources'] and len(slots[name]['sources']) < 12:
            slots[name]['sources'].append(origin)
        return name

    meshes = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(base.Soup)))
    solid = collections.defaultdict(lambda: collections.defaultdict(base.Soup))
    counts = collections.defaultdict(collections.Counter)
    manifest, missing = [], collections.Counter()

    def add(place, group, path):
        """Bakes one placement of one model into its tile mesh. Returns the triangles added."""
        model = drawn(path)
        if model is None:
            missing[path] += 1
            return 0
        default, parts = model
        default = default.replace('\\', '/')
        entries = library.material(default if '/' in default else os.path.dirname(path) + '/' + default)
        rotation, shift = place['rotation'], place['position']
        flip = np.linalg.det(rotation) < 0.
        normal_matrix = np.linalg.inv(rotation)
        mesh = 'SM_RM_%s_X%d_Y%d' % (group, shift[0] // base.TILE, shift[1] // base.TILE)
        total = 0
        for mat, (label, pos, nrm, uv, tri) in parts.items():
            entry = None
            if entries:
                entry = entries[mat] if mat < len(entries) else entries[0] if len(entries) == 1 else None
            slot = slot_for(entry, place['fallback'], '%s#%d %s' % (path, mat, entry['name'] if entry else label))
            normals = nrm @ normal_matrix
            length = np.linalg.norm(normals, axis=1, keepdims=True)
            normals = np.where(length > 1e-9, normals / np.maximum(length, 1e-9), [0., 0., 1.])
            meshes[group][mesh][slot].add(base.to_gltf(pos @ rotation.T + shift), tri[:, ::-1] if flip else tri,
                np.stack([normals[:, 1], normals[:, 2], normals[:, 0]], axis=1), uv)
            slots[slot]['triangles'] += len(tri)
            if group not in slots[slot]['groups']:
                slots[slot]['groups'].append(group)
            total += len(tri)
        counts[group]['placements'] += 1
        counts[group]['triangles'] += total
        return total

    for place in placed + cover:
        group, path = place['group'], place['model']
        triangles = add(place, group, path)
        if group in ('Flora', 'Groundcover'):
            add(place, group + 'Lite', lite(path))
        proxy = 0
        if group != 'Groundcover' and path in sources:
            if path not in solid_models:
                solid_models[path] = base.read_model(sources[path][0].read(sources[path][1]))['collision']
            if solid_models[path] is not None:
                pos, tri = solid_models[path]
                shift = place['position']
                flip = np.linalg.det(place['rotation']) < 0.
                solid['SM_RM_Collision_%s_X%d_Y%d' % (group, shift[0] // base.TILE, shift[1] // base.TILE)]['Proxy'].add(
                    base.to_gltf(pos @ place['rotation'].T + shift), tri[:, ::-1] if flip else tri)
                proxy = len(tri)
                counts['Collision'][group] += proxy
        manifest.append(dict(group=group, model=path, name=place['name'], layer=place['layer'], kind=place['kind'],
            tile='X%d_Y%d' % (place['position'][0] // base.TILE, place['position'][1] // base.TILE),
            position=[round(float(v), 3) for v in base.to_gltf(place['position'][None])[0]],
            triangles=triangles, collision_triangles=proxy))

    os.makedirs(os.path.join(output, 'Textures'), exist_ok=True)
    for name, record in slots.items():
        source = record.get('source_texture')
        if not source:
            continue
        image = library.image(source)
        image.load()
        record['source_size'] = list(image.size)
        image = image.convert('RGBA' if record['alpha_test'] > 0. or record['opacity'] < 1. else 'RGB')
        if max(image.size) > MAX_SIDE:
            scale = MAX_SIDE / max(image.size)
            image = image.resize((max(1, round(image.size[0] * scale)), max(1, round(image.size[1] * scale))), Image.LANCZOS)
        record['diffuse'] = 'Textures/%s.png' % os.path.basename(source)[:-4]
        record['size'] = list(image.size)
        image.save(os.path.join(output, record['diffuse']))

    order = sorted(slots)
    materials = {}
    for name in order:
        tint = slots[name]['tint']
        materials[name] = dict(pbrMetallicRoughness=dict(baseColorFactor=[tint[0], tint[1], tint[2], 1.],
            metallicFactor=.5 if slots[name]['fallback'] == 'Alloy' else 0., roughnessFactor=.85))
    files = {}
    for group, tiles in sorted(meshes.items()):
        name = 'Mission_%s.glb' % group
        base.write_glb(os.path.join(output, name), {m: {s: soup.part() for s, soup in parts.items()} for m, parts in tiles.items()}, materials)
        files[name] = {m: sorted(parts) for m, parts in sorted(tiles.items())}
    materials = {}
    materials['Proxy'] = dict(pbrMetallicRoughness=dict(baseColorFactor=[.9, .2, .7, 1.], metallicFactor=0., roughnessFactor=1.))
    base.write_glb(os.path.join(output, 'Mission_Collision.glb'), {m: {s: soup.part() for s, soup in parts.items()} for m, parts in solid.items()}, materials)
    files['Mission_Collision.glb'] = {m: ['Proxy'] for m in sorted(solid)}

    document = dict(
        about='Keyed by GLB material slot, as in TexturedScenery. diffuse is relative to this folder. tint is the '
            'material colour as the client stores it and multiplies the map. tile repeats the UVs. A slot with '
            'alpha_test above zero is a cutout and its PNG carries alpha. fallback names a plain material to use '
            'instead: Stone, Alloy or Foliage.',
        slots={name: slots[name] for name in order}, files=files)
    json.dump(document, open(os.path.join(output, 'Materials.json'), 'w'), indent=1)
    json.dump(manifest, open(os.path.join(output, 'Mission_manifest.json'), 'w'), indent=0)
    report = dict(counts={g: dict(c) for g, c in counts.items()}, files={f: len(m) for f, m in files.items()},
        slots=len(slots), textures=len({r['diffuse'] for r in slots.values() if r['diffuse']}),
        layer_entities={'%s %s' % k: v for k, v in sorted(seen.items())}, model_entities_on_other_layers=dict(others),
        missing_models=dict(missing))
    json.dump(report, open(os.path.join(output, 'Mission_report.json'), 'w'), indent=1)
    print(json.dumps(report, indent=1))
