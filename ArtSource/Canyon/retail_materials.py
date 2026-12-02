"""Map the original brush material slots and diffuse textures to the converted tile meshes.
"""
import collections
import io
import json
import os
import re
import struct
import xml.etree.ElementTree as ET
import zipfile

import numpy as np
from PIL import Image

import retail_scenery as base

MATERIAL_PAKS = ('GameData.pak', 'Objects.pak', 'Textures.pak', 'GameModeAssets.pak') + base.MODEL_PAKS
MAX_SIDE = 1024


def read_model(b):
    """The drawn triangles of a compiled CGF by sub-material index, chosen exactly as the baseline chooses them.

    Returns (default material name, {index: (label, pos, nrm, uv, tri)})."""
    ch = base.read_chunks(b)
    top = min(o for t, v, o in ch.values() if t == base.MTLNAME)
    name = b[top + 24:top + 152].split(b'\0')[0].decode('latin1')
    sub_count = struct.unpack_from('<i', b, top + 156)[0]
    sub_ids = struct.unpack_from('<%di' % sub_count, b, top + 160) if sub_count else ()
    parts = collections.defaultdict(lambda: ([], [], [], []))
    labels = {}
    for i, (t, v, o) in sorted(ch.items()):
        if t != base.NODE:
            continue
        node = b[o + 16:o + 80].split(b'\0')[0].decode('latin1')
        obj = struct.unpack_from('<i', b, o + 80)[0]
        if node.startswith('$') or obj not in ch or ch[obj][0] != base.MESH:
            continue
        mo = ch[obj][2]
        flags, flags2, nverts, nidx, nsub, subsets_id = struct.unpack_from('<6i', b, mo + 16)
        streams = struct.unpack_from('<16i', b, mo + 44)
        if not streams[0] or flags & 1:
            continue

        def stream(kind, width, code):
            if not streams[kind]:
                return None
            so = ch[streams[kind]][2]
            f, typ, count, size = struct.unpack_from('<iiii', b, so + 16)
            if size != width:
                return None
            return np.frombuffer(b, dtype=code, count=count * (width // np.dtype(code).itemsize), offset=so + 40)
        pos = stream(0, 12, '<f4').reshape(-1, 3).astype(np.float64)
        nrm = stream(1, 12, '<f4')
        nrm = nrm.reshape(-1, 3).astype(np.float64) if nrm is not None else np.zeros((len(pos), 3))
        uv = stream(2, 8, '<f4')
        uv = uv.reshape(-1, 2).astype(np.float32) if uv is not None else np.zeros((len(pos), 2), np.float32)
        idx = stream(5, 2, '<u2')
        idx = idx.astype(np.int64) if idx is not None else stream(5, 4, '<u4').astype(np.int64)
        so = ch[subsets_id][2]
        for k in range(struct.unpack_from('<i', b, so + 20)[0]):
            first, count, first_vert, vert_count, mat = struct.unpack_from('<5i', b, so + 32 + k * 36)
            at = ch[sub_ids[mat]][2] if sub_ids and mat < len(sub_ids) else top
            label = b[at + 24:at + 152].split(b'\0')[0].decode('latin1').lower()
            if 'proxy' in label or 'occlu' in label or 'nodraw' in label:
                continue
            labels[mat] = label
            tri = idx[first:first + count].reshape(-1, 3)
            p, n, u, t3 = parts[mat]
            start = sum(len(a) for a in p)
            used, inverse = np.unique(tri, return_inverse=True)
            p.append(pos[used])
            n.append(nrm[used])
            u.append(uv[used])
            t3.append(inverse.reshape(-1, 3) + start)
    return name, {mat: (labels[mat], np.concatenate(p), np.concatenate(n), np.concatenate(u), np.concatenate(t3))
        for mat, (p, n, u, t3) in parts.items()}


class Library:
    """Material files and textures in the client's archives."""

    def __init__(self, game):
        self.files = {}
        for pak in MATERIAL_PAKS:
            archive = zipfile.ZipFile(game / pak)
            for name in archive.namelist():
                low = name.lower().replace('\\', '/')
                if low.endswith(('.mtl', '.dds')):
                    self.files.setdefault(low, (archive, name))
        self.materials = {}

    def material(self, path):
        """The sub-materials of a material file, or None. A file without sub-materials is its own single entry."""
        key = path.lower().replace('\\', '/')
        key = key if key.endswith('.mtl') else key + '.mtl'
        if key not in self.materials:
            entries = None
            if key in self.files:
                root = ET.fromstring(self.files[key][0].read(self.files[key][1]).decode('utf8', 'replace'))
                subs = root.find('SubMaterials')
                entries = [self.entry(m) for m in (subs if subs is not None else [root])]
            self.materials[key] = entries
        return self.materials[key]

    @staticmethod
    def entry(m):
        maps = {}
        tile = [1., 1.]
        backlight = None
        params = m.find('PublicParams')
        if m.get('Shader') == 'Vegetation' and params is not None and params.get('BackDiffuse'):
            multiplier = float(params.get('BackDiffuseMultiplier', 1))
            backlight = tuple(float(v) * multiplier for v in params.get('BackDiffuse').split(','))
        for texture in m.iter('Texture'):
            maps[texture.get('Map')] = texture.get('File', '')
            mod = texture.find('TexMod')
            if texture.get('Map') == 'Diffuse' and mod is not None:
                tile = [float(mod.get('TileU', 1)), float(mod.get('TileV', 1))]
        return dict(name=m.get('Name', ''), shader=m.get('Shader', ''), surface=m.get('SurfaceType', ''),
            tint=[round(float(v), 4) for v in m.get('Diffuse', '1,1,1').split(',')],
            opacity=float(m.get('Opacity', 1)), alpha_test=float(m.get('AlphaTest', 0)), tile=tile, maps=maps,
            features=m.get('StringGenMask', ''), backlight=backlight)

    def texture(self, path):
        key = re.sub(r'\.\w+$', '.dds', path.lower().replace('\\', '/'))
        return key if key in self.files else None

    def image(self, key):
        return Image.open(io.BytesIO(self.files[key][0].read(self.files[key][1])))


def convert(game, output, object_tree):
    library = Library(game)
    level = zipfile.ZipFile(game / 'Levels/canyonnetwork/level.pak')
    placements = base.read_placements(level.read('terrain/terrain.dat'), object_tree)
    sources = {}
    for pak in base.MODEL_PAKS:
        archive = zipfile.ZipFile(game / pak)
        for name in archive.namelist():
            sources.setdefault(name.lower().replace('\\', '/'), (archive, name))
    models = {}

    slots = {}      # Slot name to its record in Materials.json.
    by_key = {}     # What makes two triangles share a slot, to the slot's name.
    taken = collections.Counter()

    def slot_for(entry, label, origin):
        """The slot for one resolved material entry, or the baseline's Stone or Alloy when nothing resolves."""
        fallback = 'Stone' if any(w in label for w in base.STONE_WORDS) else 'Alloy'
        if entry is None:
            key = ('', fallback)
        else:
            diffuse = library.texture(entry['maps'].get('Diffuse', '')) if entry['maps'].get('Diffuse') else None
            hidden = entry['shader'].lower() == 'nodraw'
            cut = entry['alpha_test'] if entry['alpha_test'] > 0. else 0.
            key = (diffuse or '', tuple(entry['tint']), tuple(entry['tile']), cut, entry['opacity'], hidden,
                '' if diffuse else fallback)
        if key not in by_key:
            if entry is None:
                name = fallback
                record = dict(diffuse=None, tint=[1., 1., 1.], tile=[1., 1.], fallback=fallback, resolved=False)
            else:
                stem = os.path.basename(key[0])[:-4] if key[0] else (entry['name'] or fallback)
                stem = 'RC_' + re.sub(r'[^A-Za-z0-9]+', '_', re.sub(r'_(dif|diff|sdf)$', '', stem)).strip('_')
                taken[stem] += 1
                name = stem if taken[stem] == 1 else '%s_v%d' % (stem, taken[stem])
                record = dict(diffuse=None, source_texture=key[0] or None, tint=list(key[1]), tile=list(key[2]),
                    alpha_test=key[3], opacity=key[4], hidden=key[5], fallback=fallback, resolved=True,
                    shader=entry['shader'], surface=entry['surface'], features=entry['features'],
                    other_maps={k: v for k, v in entry['maps'].items() if k != 'Diffuse'})
            record.update(triangles=0, sources=[], groups=[])
            slots[name] = record
            by_key[key] = name
        name = by_key[key]
        if origin not in slots[name]['sources'] and len(slots[name]['sources']) < 12:
            slots[name]['sources'].append(origin)
        return name

    meshes = collections.defaultdict(lambda: collections.defaultdict(lambda: collections.defaultdict(base.Soup)))
    unresolved = collections.Counter()
    for place in sorted(placements, key=lambda p: p['offset']):
        path = place['model']
        group = base.group_of(path.lower())
        if group is None or group == 'Blocker':
            continue
        key = path.lower()
        if key not in models:
            models[key] = read_model(sources[key][0].read(sources[key][1]))
        default, parts = models[key]
        default = default.replace('\\', '/')
        chosen = place['material'] or (default if '/' in default else os.path.dirname(path) + '/' + default)
        entries = library.material(chosen)
        if entries is None:
            unresolved[chosen] += 1
        rotation, shift = place['matrix'][:, :3], place['matrix'][:, 3]
        flip = np.linalg.det(rotation) < 0.
        normal_matrix = np.linalg.inv(rotation)
        centre = place['box'].mean(axis=0)
        mesh = 'SM_RC_%s_X%d_Y%d' % (group, centre[0] // base.TILE, centre[1] // base.TILE)
        for mat, (label, pos, nrm, uv, tri) in parts.items():
            entry = None
            if entries:
                entry = entries[mat] if mat < len(entries) else entries[0] if len(entries) == 1 else None
            slot = slot_for(entry, label, '%s#%d %s' % (chosen, mat, entry['name'] if entry else label))
            normals = nrm @ normal_matrix
            length = np.linalg.norm(normals, axis=1, keepdims=True)
            normals = np.where(length > 1e-9, normals / np.maximum(length, 1e-9), [0., 0., 1.])
            meshes[group][mesh][slot].add(base.to_gltf(pos @ rotation.T + shift), tri[:, ::-1] if flip else tri,
                np.stack([normals[:, 1], normals[:, 2], normals[:, 0]], axis=1), uv)
            slots[slot]['triangles'] += len(tri)
            if group not in slots[slot]['groups']:
                slots[slot]['groups'].append(group)

    os.makedirs(os.path.join(output, 'Textures'), exist_ok=True)
    for name, record in slots.items():
        source = record.get('source_texture')
        if not source:
            continue
        image = library.image(source)
        image.load()
        record['source_size'] = list(image.size)
        # The alpha of these maps is gloss unless the material cuts or fades with it.
        image = image.convert('RGBA' if record['alpha_test'] > 0. or record['opacity'] < 1. else 'RGB')
        if max(image.size) > MAX_SIDE:
            scale = MAX_SIDE / max(image.size)
            image = image.resize((max(1, round(image.size[0] * scale)), max(1, round(image.size[1] * scale))), Image.LANCZOS)
        record['diffuse'] = 'Textures/%s.png' % os.path.basename(source)[:-4]
        record['size'] = list(image.size)
        image.save(os.path.join(output, record['diffuse']))

    # Slots are written into each GLB as plain materials that carry only the tint, in the order of Materials.json.
    order = sorted(slots)
    materials = {}
    for name in order:
        tint = slots[name]['tint']
        materials[name] = dict(pbrMetallicRoughness=dict(baseColorFactor=[tint[0], tint[1], tint[2], 1.],
            metallicFactor=0. if slots[name]['fallback'] == 'Stone' else .5, roughnessFactor=.85))
    files = {}
    for group, tiles in sorted(meshes.items()):
        name = 'Scenery_%s.glb' % group
        base.write_glb(os.path.join(output, name), {m: {s: soup.part() for s, soup in parts.items()} for m, parts in tiles.items()}, materials)
        files[name] = {m: sorted(parts) for m, parts in sorted(tiles.items())}
    document = dict(
        about='Keyed by GLB material slot. diffuse is relative to this folder, or null where the client names no '
            'diffuse map or the material file was not found. tint is the material colour as the client stores it and '
            'multiplies the map. tile repeats the UVs. Slots named Stone or Alloy are the baseline fallbacks.',
        slots={name: slots[name] for name in order}, files=files, unresolved_material_files=dict(unresolved))
    json.dump(document, open(os.path.join(output, 'Materials.json'), 'w'), indent=1)
    textured = sum(r['triangles'] for r in slots.values() if r['diffuse'])
    total = sum(r['triangles'] for r in slots.values())
    print('slots %d, textures %d, triangles %d of %d textured, unresolved material files %s' % (len(slots),
        len({r['diffuse'] for r in slots.values() if r['diffuse']}), textured, total, dict(unresolved)))
