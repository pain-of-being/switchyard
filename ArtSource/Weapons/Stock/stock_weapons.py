"""Import stock weapons from the original 2017 client: the live definition data and each donor weapon model.

    uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Weapons/Stock/stock_weapons.py "<client>/Game" [item ...]

For each requested item (default: every key of WEAPONS) it reads Libs/Items/Weapons/Weapons.xml and Libs/Items/Modules/Ammo.xml
from GameData.pak and holds them to the generated 2017 catalogue, then converts the CGA the client mounts for that weapon into a
standalone mesh in its measured muzzle frame. Unsupported or inconsistent input stops the import; nothing is filled in.

    Source/MechPrototype/WeaponImports2017.inl  per item: the discharge, ammunition and mouth figures the catalogue lacks
    Saved/StockWeapons/SM_<Name>.glb            a donor model: +X along the bore, +Y right, +Z up, centimetres from its Exit
    Saved/StockWeapons/SM_<Name>_Collision.glb  the same donor's compiled physical proxy in that frame: what a fitted gun answers
                                                traces with on any chassis
    Saved/StockWeapons/StockWeapons.json        sockets, frames, provenance and bounds for Scripts/ImportStockWeapons.py
    Saved/StockWeapons/Materials.json, Textures/  the donor slots in their stock paint
    Source/MechPrototype/VictorStockWeaponSeats.inl  where each archived VTR-DS station model stands on the live Victor

The muzzle frame is the donor's first fire helper (+Y along the bore, +X right, +Z up) at the centre of all its mouths. A housing
may hold more mouths than the salvo; every mouth keeps the client's order as Tube_00, Tube_01 ... (fire, fire2 ...).
"""
import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / 'ArtSource' / 'Chassis' / 'DragonSlayer'))
sys.path.insert(0, str(ROOT / 'ArtSource' / 'Chassis' / 'StockPort'))
import attachment_physics                # the compiled physical shapes of a fitted attachment
import convert as vtr                    # axes, textures and material records of the Victor port
import cryfile as cf
from gltfwrite import Glb

OUTPUT = ROOT / 'Saved' / 'StockWeapons'
INLINE = ROOT / 'Source' / 'MechPrototype' / 'WeaponImports2017.inl'
SEATS = ROOT / 'Source' / 'MechPrototype' / 'VictorStockWeaponSeats.inl'
LIVE_VICTOR = ROOT / 'Saved' / 'DragonSlayer' / 'Source' / 'DragonSlayer.json'   # the live Victor skin's measured joints
CATALOGUE = ROOT / 'Source' / 'MechPrototype' / 'WeaponCatalog2017.inl'
GENERATOR = 'Switchyard private stock weapon import'

# Donor models by item: mesh name -> (chassis archive, a variant whose stock fit carries the item, the CGA attachment).
# Cross-checks are further client housings for the same item whose mouths must also cover the salvo.
WEAPONS = {
    1020: dict(meshes={'SM_AutoCannon10': ('centurion', 'cn9-a', 'cn9_right_arm_forearm_ac10_bh1')}),
    1028: dict(meshes={'SM_LRM15': ('trebuchet', 'tbt-5n', 'tbt_left_torso_missile15_mh1'),
                       'SM_LRM15_R': ('trebuchet', 'tbt-5n', 'tbt_right_torso_missile15_mh1')},
               checks=(('catapult', 'cplt-c1', 'cplt_left_arm_upperarm_missile15_mh3'),
                       ('catapult', 'cplt-c1', 'cplt_right_arm_upperarm_missile15_mh3'))),
}

# Archived station models of a chassis that seats the gun at its own hardpoints, by item: the game mount, chassis, variant,
# the client hardpoint slot whose binding the piece is, the piece, the live skeleton joint that carries it, how that joint is
# measured in the archive (a CHR bone or the centre of a CDF piece), and the standalone mesh's name.
STATIONS = {
    1020: [(1, 'victor', 'vtr-ds', 1, 'vtr_right_arm_forearm_ac10_bh1', 'Forearm_R', 'bone:Bip01 R Forearm', 'SM_VTR_AC10_Bh1'),
           (3, 'victor', 'vtr-ds', 2, 'vtr_right_arm_forearm_ac2_bh2', 'Forearm_R', 'bone:Bip01 R Forearm', 'SM_VTR_AC10_Bh2')],
    1028: [(4, 'victor', 'vtr-ds', 1, 'vtr_left_torso_missile15_mh1', 'Side_L', 'piece:vtr_left_torso', 'SM_VTR_LRM15_Mh1'),
           (7, 'victor', 'vtr-ds', 2, 'vtr_left_torso_missile15_mh2', 'Side_L', 'piece:vtr_left_torso', 'SM_VTR_LRM15_Mh2')],
}

# The attributes each supported delivery needs from WeaponStats.
REQUIRED = dict(bullet=('damage', 'heat', 'cooldown', 'speed', 'impulse', 'ammoType', 'ammoPerShot', 'numFiring', 'gravity', 'lifetime'),
                javelin=('damage', 'heat', 'cooldown', 'speed', 'impulse', 'ammoType', 'ammoPerShot', 'numFiring', 'volleydelay',
                         'trackingstrength', 'spread', 'uselock', 'lifetime'))


class Refused(SystemExit):
    def __init__(self, text):
        super().__init__(f'stock weapon import refused: {text}')


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def catalogue_row(item):
    """The generated 2017 catalogue's row for an item: the figures the live definitions already take from it."""
    text = CATALOGUE.read_text()
    match = re.search(r'\{' + str(item) + r', (\d+), "(\w+)", EFaction::(\w+), EHardpoint::(\w+), ([^{]*)\{', text)
    if not match:
        raise Refused(f'item {item} is not in {CATALOGUE.name}')
    numbers = [float(v) for v in match.group(5).split(',') if v.strip()]
    keys = ('tons', 'slots', 'health', 'damage', 'heat', 'cooldown', 'duration', 'speed', 'numFiring', 'volleySize', 'volleyDelay')
    return dict(zip(keys, numbers), name=match.group(2), faction=match.group(3), hardpoint=match.group(4),
                weapons_sha=re.search(r'Weapons.xml SHA-256 (\w+)', text).group(1))


def weapon_record(data, item):
    xml = data.read('Libs/Items/Weapons/Weapons.xml')
    for w in vtr.xml(xml).iter('Weapon'):
        if w.get('id') == str(item):
            stats = w.find('WeaponStats')
            if stats is None:
                raise Refused(f'item {item} has no WeaponStats of its own')
            return w, stats, sha256(xml)
    raise Refused(f'item {item} is not in Weapons.xml')


def ammo_module(data, kind):
    """The full-ton module that holds this ammunition: (module ID, rounds)."""
    xml = data.read('Libs/Items/Modules/Ammo.xml')
    found = [(m.get('id'), int(m.find('AmmoTypeStats').get('numShots'))) for m in vtr.xml(xml).iter('Module')
             if m.find('AmmoTypeStats') is not None and m.find('AmmoTypeStats').get('type') == kind
             and m.find('ModuleStats') is not None and float(m.find('ModuleStats').get('tons', 0)) == 1.]
    if len(found) != 1:
        raise Refused(f'expected one full-ton {kind} module, found {found}')
    return found[0], sha256(xml)


class Donor:
    """A weapon CGA where its chassis CDF places it, with its fire helpers in client order."""

    def __init__(self, game, mech, piece):
        self.pak_path = game / 'mechs' / f'{mech}.pak'
        self.pak = cf.Pak(self.pak_path)
        self.mech, self.name = mech, piece
        folder = f'objects/mechs/{mech}'
        attachment = next((a for a in vtr.xml(self.pak.read(f'{folder}/{mech}.cdf')).iter('Attachment') if a.get('AName') == piece), None)
        if attachment is None:
            raise Refused(f'{piece} is not attached in {mech}.cdf')
        self.rotation = cf.quaternion_matrix(*vtr.floats(attachment.get('Rotation')))
        self.position = vtr.floats(attachment.get('Position'))
        self.material_file = attachment.get('Material', '').lower().replace('\\', '/')
        self.model = cf.Model(self.pak.read(attachment.get('Binding')))
        self.meshes = self.model.drawn()
        self.hardpoints = vtr.xml(self.pak.read(f'{folder}/{mech}-hardpoints.xml'))
        fires = []
        for node, n in self.model.nodes.items():
            match = re.fullmatch(r'fire(\d*)', n['name'].lower())
            if match:
                a, t = self.model.node_matrix(node)
                axes = [vtr.direction_to_chassis((np.eye(3)[i] @ a) @ self.rotation.T) for i in range(3)]
                fires.append((int(match.group(1) or 1), vtr.to_chassis(t @ self.rotation.T + self.position), axes))
        fires.sort(key=lambda f: f[0])
        if [f[0] for f in fires] != list(range(1, len(fires) + 1)):
            raise Refused(f'{piece} fire helpers are not numbered fire, fire2 ...: {[f[0] for f in fires]}')
        self.mouths = [f[1] for f in fires]
        self.axes = fires[0][2] if fires else None

    def selectable_for(self, aliases):
        """Whether the client's hardpoint file offers this piece for a weapon with these aliases."""
        return any(a.get('AName') == self.name and a.get('search') in aliases for a in self.hardpoints.iter('Attachment'))


def stock_carries(data, variant, item):
    loadout = vtr.xml(data.read(f'Libs/MechLoadout/{variant}.xml'))
    return any(w.get('ItemID') == str(item) for w in loadout.iter('Weapon'))


def muzzle_frame(donor):
    """Origin at the centre of the mouths; forward, right and up from the first fire helper."""
    x, y, z = (np.asarray(v, dtype=np.float64) for v in donor.axes)
    forward = y / np.linalg.norm(y)
    up = z - (z @ forward) * forward
    up /= np.linalg.norm(up)
    right = np.cross(up, forward)
    if right @ (x / np.linalg.norm(x)) < .999:
        raise Refused(f'{donor.name} fire helper is not a right-handed +Y forward, +Z up frame')
    origin = np.mean(donor.mouths, axis=0)
    return origin, np.stack([forward, right, up])


def ray_hits(starts, direction, triangles):
    """Distance along a unit direction from each start to the nearest triangle, either side; inf for a miss."""
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    e1, e2 = b - a, c - a
    p = np.cross(direction, e2)
    det = (e1 * p).sum(1)
    ok = np.abs(det) > 1e-9
    inv = np.where(ok, 1. / np.where(ok, det, 1.), 0.)
    best = np.full(len(starts), np.inf)
    for i, start in enumerate(starts):
        s = start - a
        u = (s * p).sum(1) * inv
        q = np.cross(s, e1)
        v = (q @ direction) * inv
        t = (q * e2).sum(1) * inv
        hit = ok & (u >= 0) & (v >= 0) & (u + v <= 1) & (t > 0)
        if hit.any():
            best[i] = t[hit].min()
    return best


def collision_probe(render, proxy):
    """A ray that tells the physical proxy from the visible surface and keeps doing so a centimetre either way: a native trace
    that stops at the proxy distance proves the cooked collision is the proxy's. The first choice meets both surfaces at least
    3 cm apart; a proxy that hugs its model instead gives a ray that meets the proxy where nothing is drawn, or at least 1 cm off it."""
    points = np.concatenate([render.reshape(-1, 3), proxy.reshape(-1, 3)])
    low, high = points.min(0), points.max(0)

    def search(minimum, render_miss):
        best = None
        for axis in range(3):
            for sign in (-1., 1.):
                direction = np.zeros(3)
                direction[axis] = sign
                across = [i for i in range(3) if i != axis]
                steps = [np.linspace(low[i] + 1, high[i] - 1, 40) for i in across]
                grid = np.array([[u, v] for u in steps[0] for v in steps[1]])
                starts = np.zeros((len(grid), 3))
                starts[:, across[0]], starts[:, across[1]] = grid[:, 0], grid[:, 1]
                starts[:, axis] = (low[axis] - 50.) if sign > 0 else (high[axis] + 50.)
                t_render, t_proxy = ray_hits(starts, direction, render), ray_hits(starts, direction, proxy)
                with np.errstate(invalid='ignore'):
                    if render_miss:
                        # Deepest into the proxy's extent first, so the ray is well inside the drawn silhouette's gap.
                        gap = np.where(np.isfinite(t_proxy) & ~np.isfinite(t_render), (high - low).max() - t_proxy, -1.)
                    else:
                        gap = np.where(np.isfinite(t_render) & np.isfinite(t_proxy), np.abs(t_render - t_proxy), -1.)
                for i in np.argsort(-gap)[:40]:
                    if gap[i] < 0 or (not render_miss and gap[i] < minimum) or (best and gap[i] <= best['score']):
                        break
                    nudges = starts[i] + np.array([[0, 0, 0]] + [list(np.eye(3)[j] * d) for j in across for d in (-1., 1.)])
                    near_proxy = np.abs(ray_hits(nudges, direction, proxy) - t_proxy[i]).max() < .25
                    nudged_render = ray_hits(nudges, direction, render)
                    near_render = (~np.isfinite(nudged_render)).all() if render_miss else np.abs(nudged_render - t_render[i]).max() < .25
                    if near_proxy and near_render:
                        best = dict(start_cm=vtr.r3(starts[i], 3), direction=direction.tolist(), proxy_cm=round(float(t_proxy[i]), 3),
                                    render_cm=None if render_miss else round(float(t_render[i]), 3),
                                    gap_cm=None if render_miss else round(float(gap[i]), 3), score=float(gap[i]),
                                    end_cm=vtr.r3(starts[i] + direction * (high - low).max() * 2 + direction * 100., 3))
                        break
        return best
    best = search(3., False) or search(None, True) or search(1., False)
    if not best:
        raise Refused('no ray tells the physical proxy from the visible surface')
    best.pop('score')
    return best


def slot_label(mech, name):
    """A material slot named for its chassis, so one donor's 'generic' or 'decals' cannot overwrite another's finish."""
    return name if mech in name.lower() else f'{mech}_{name}'


def station_binding(donor, variant, hardpoint_type, aliases, slot):
    """Each (component, hardpoint, piece) the variant's hardpoints of this type select for the weapon in a client slot."""
    mdf = vtr.xml(donor.pak.read(f'objects/mechs/{donor.mech}/{variant}.mdf'))
    records = {h.get('id'): h for h in donor.hardpoints.findall('Hardpoint')}
    found = []
    for comp in mdf.find('ComponentList'):
        for h in comp.findall('Hardpoint'):
            slots = records[h.get('ID')].findall('WeaponSlot') if int(h.get('Type')) == hardpoint_type else []
            if slot <= len(slots):
                found.append((comp.get('Name'), h.get('ID'),
                              next((a.get('AName') for a in slots[slot - 1].findall('Attachment') if a.get('search') in aliases), None)))
    return found


def archived_joint(donor, measure):
    """A live joint's archived counterpart in chassis centimetres: a CHR bone, or the centre of a CDF piece."""
    kind, name = measure.split(':', 1)
    if kind == 'bone':
        bones = {b['name']: b['world'] for b in cf.bones(donor.pak.read(f'objects/mechs/{donor.mech}/body/{donor.mech}.chr'))}
        return vtr.to_chassis(bones[name][:, 3])
    piece = Donor(donor.pak_path.parents[1], donor.mech, name)
    points = np.concatenate([vtr.to_chassis((m['pos'] @ m['a'] + m['t']) @ piece.rotation.T + piece.position) for m in piece.meshes])
    return (points.min(0) + points.max(0)) / 2


def quaternion(basis):
    """x, y, z, w of the rotation that takes a standalone mesh's axes (rows of basis: forward, right, up) to mech coordinates."""
    m = basis.T
    trace = np.trace(m)
    if trace > 0:
        k = 2 * np.sqrt(1 + trace)
        q = [(m[2, 1] - m[1, 2]) / k, (m[0, 2] - m[2, 0]) / k, (m[1, 0] - m[0, 1]) / k, k / 4]
    else:
        i = int(np.argmax(np.diag(m)))
        j, l = (i + 1) % 3, (i + 2) % 3
        k = 2 * np.sqrt(1 + m[i, i] - m[j, j] - m[l, l])
        q = [0., 0., 0., (m[l, j] - m[j, l]) / k]
        q[i], q[j], q[l] = k / 4, (m[j, i] + m[i, j]) / k, (m[l, i] + m[i, l]) / k
    q = np.array(q) / np.linalg.norm(q)
    v, w = q[:3], q[3]
    for axis in range(3):     # q v q* on each mesh axis must give that row of the basis
        e = np.eye(3)[axis]
        t = 2 * np.cross(v, e)
        if np.abs(e + w * t + np.cross(v, t) - basis[axis]).max() > 1e-6:
            raise Refused('the muzzle frame is not a proper rotation')
    return q


def convert_mesh(name, donor, slot_names, output):
    origin, basis = muzzle_frame(donor)
    labels = [slot_label(donor.mech, n) for n in slot_names]

    def local(points):
        return (np.asarray(points) - origin) @ basis.T
    buckets, low, high = {}, np.full(3, np.inf), np.full(3, -np.inf)
    for mesh in donor.meshes:
        world = vtr.to_chassis((mesh['pos'] @ mesh['a'] + mesh['t']) @ donor.rotation.T + donor.position)
        n = vtr.direction_to_chassis((mesh['normal'] @ mesh['a']) @ donor.rotation.T)
        n = (n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)) @ basis.T
        pos = local(world)
        low, high = np.minimum(low, pos.min(0)), np.maximum(high, pos.max(0))
        flat = mesh['tri'].reshape(-1)
        for first, count, mat in mesh['subsets']:
            if mat >= len(slot_names):
                raise Refused(f'{donor.name} uses sub-material {mat} beyond {slot_names}')
            compiled = donor.model.sub_materials[mat]
            if compiled != slot_names[mat] and not re.fullmatch(r'Material #\d+', compiled):
                raise Refused(f'{donor.name} sub-material {mat} is {compiled}, the material file says {slot_names[mat]}')
            tri = flat[first:first + count].reshape(-1, 3)
            used, inverse = np.unique(tri, return_inverse=True)
            b = buckets.setdefault(mat, dict(pos=[], nrm=[], uv=[], tri=[], count=0))
            b['pos'].append(pos[used]); b['nrm'].append(n[used]); b['uv'].append(mesh['uv'][used])
            b['tri'].append(inverse.reshape(-1, 3) + b['count']); b['count'] += len(used)
    mouths = local(donor.mouths)
    sockets = {'Exit': [0., 0., 0.]}
    if len(mouths) > 1:
        sockets.update({f'Tube_{i:02d}': vtr.r3(m, 4) for i, m in enumerate(mouths)})
    all_points = np.concatenate([np.concatenate(b['pos']) for b in buckets.values()])
    # One corner no mirrored or turned copy would have, so the importer can tell the axes survived.
    probe = max(all_points.tolist(), key=lambda v: (round(v[0] + .61 * v[1] + .37 * v[2], 3), v[1], v[2]))
    fitting = dict(sockets=sockets, low=vtr.r3(low, 3), high=vtr.r3(high, 3), probe=vtr.r3(probe, 3))
    glb = Glb(GENERATOR)
    primitives, materials = [], []
    for mat in sorted(buckets):
        b = buckets[mat]
        count = b['count']
        primitives.append(glb.primitive(len(materials), vtr.chassis_to_gltf(np.concatenate(b['pos'])), vtr.direction_to_gltf(np.concatenate(b['nrm'])),
                                        np.concatenate(b['uv']), np.concatenate(b['tri']), np.tile([0., .5], (count, 1))))
        materials.append(dict(name=labels[mat], pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1], metallicFactor=.5, roughnessFactor=.5)))
    glb.save(output / f'{name}.glb', [dict(name=name, mesh=0, extras=dict(Fitting=json.dumps(fitting, separators=(',', ':'))))],
             [dict(name=name, primitives=primitives)], materials, [0], None, name)

    # The physical proxy the client fitted with this piece. Its serialized vertices already hold the CGA node transform,
    # so only the CDF attachment places it, then the same muzzle frame. Flat faces, one material, never drawn.
    shapes = list(attachment_physics.surfaces(donor.model))
    if not shapes:
        raise Refused(f'{donor.name} carries no physical proxy')
    proxy = np.concatenate([local(vtr.to_chassis(points.astype(np.float64) @ donor.rotation.T + donor.position))[indices]
                            for points, indices, _ in shapes])
    render = np.concatenate([np.concatenate(b['pos'])[np.concatenate(b['tri'])] for b in buckets.values()])
    face = np.cross(proxy[:, 1] - proxy[:, 0], proxy[:, 2] - proxy[:, 0])
    face /= np.maximum(np.linalg.norm(face, axis=1, keepdims=True), 1e-12)
    flat = proxy.reshape(-1, 3)
    collision_name = f'{name}_Collision'
    cg = Glb(GENERATOR)
    cg.save(output / f'{collision_name}.glb', [dict(name=collision_name, mesh=0)],
            [dict(name=collision_name, primitives=[cg.primitive(0, vtr.chassis_to_gltf(flat), vtr.direction_to_gltf(np.repeat(face, 3, axis=0)),
                                                              np.zeros((len(flat), 2)), np.arange(len(flat)).reshape(-1, 3),
                                                              np.tile([0., .5], (len(flat), 1)))])],
            [dict(name='Collision', pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1]))], [0], None, collision_name)
    collision = dict(mesh=collision_name, triangles=len(proxy), shapes=len(shapes),
                     materials=sorted({int(m) for _, _, ids in shapes for m in ids}),
                     low=vtr.r3(flat.min(0), 3), high=vtr.r3(flat.max(0), 3), probe=collision_probe(render, proxy))
    return dict(fitting=fitting, collision=collision, slots=[labels[m] for m in sorted(buckets)], basis=basis,
                triangles=int(sum(len(np.concatenate(b['tri'])) for b in buckets.values())),
                frame=dict(origin_cm=vtr.r3(origin), forward=vtr.r3(basis[0], 6), right=vtr.r3(basis[1], 6), up=vtr.r3(basis[2], 6)),
                mouths=len(mouths), donor=dict(mech=donor.mech, piece=donor.name, pak=f'mechs/{donor.mech}.pak',
                                              pak_sha256=sha256(donor.pak_path.read_bytes())))


def import_item(game, item, data, output):
    if item not in WEAPONS:
        raise Refused(f'item {item} has no donor model configured')
    weapon, stats, weapons_sha = weapon_record(data, item)
    row = catalogue_row(item)
    if weapons_sha != row['weapons_sha']:
        raise Refused(f'Weapons.xml {weapons_sha[:12]} is not the catalogue\'s source {row["weapons_sha"][:12]}')
    kind = stats.get('projectileclass')
    if kind not in REQUIRED:
        raise Refused(f'item {item} {weapon.get("name")} fires {kind}, which the live game does not model')
    missing = [k for k in REQUIRED[kind] if stats.get(k) in (None, '')]
    if missing:
        raise Refused(f'item {item} lacks {missing}')
    value = {k: stats.get(k) for k in REQUIRED[kind]}
    number = {k: float(v) for k, v in value.items() if k not in ('ammoType', 'gravity')}
    for key in ('damage', 'heat', 'cooldown', 'speed', 'numFiring'):
        if abs(number[key] - row[key]) > 1e-6:
            raise Refused(f'item {item} {key} {number[key]} disagrees with the catalogue {row[key]}')
    salvo = int(number['numFiring'])
    if kind == 'bullet' and salvo != 1:
        raise Refused(f'item {item} fires {salvo} shells per pull; only single-shell cannons are modelled')
    if kind == 'javelin' and (number['uselock'] != 1 or int(number['ammoPerShot']) != salvo):
        raise Refused(f'item {item} is not a locking rack that spends one round per missile')
    gravity = vtr.floats(value['gravity']) if kind == 'bullet' else np.zeros(3)
    (module, rounds), ammo_sha = ammo_module(data, value['ammoType'])
    aliases = set(weapon.get('HardpointAliases', '').split(','))
    meshes = {}
    config = WEAPONS[item]
    for name, (mech, variant, piece) in list(config['meshes'].items()) + [(None, c) for c in config.get('checks', ())]:
        donor = Donor(game, mech, piece)
        if not donor.selectable_for(aliases):
            raise Refused(f'{piece} is not offered for item {item} by {mech}-hardpoints.xml')
        if not stock_carries(data, variant, item):
            raise Refused(f'{variant} does not carry item {item} in its stock fit')
        if len(donor.mouths) < salvo:
            raise Refused(f'{piece} has {len(donor.mouths)} mouths for a salvo of {salvo}')
        if name is None:
            continue
        body = f'objects/mechs/{mech}/body/{mech}_body'
        if donor.material_file != body:
            raise Refused(f'{piece} is drawn with {donor.material_file}, not {body}')
        slot_names = vtr.sub_material_names(donor.pak.read(body + '.mtl'))
        meshes[name] = dict(convert_mesh(name, donor, slot_names, output), variant=variant, material_file=body + '.mtl')
    stations = []
    for mount, mech, variant, slot, piece, joint, measure, name in STATIONS.get(item, ()):
        donor = Donor(game, mech, piece)
        binding = station_binding(donor, variant, vtr.HARDPOINT_TYPE[stats.get('type')], aliases, slot)
        if [b[2] for b in binding] != [piece]:
            raise Refused(f'{variant} binds item {item} in hardpoint slot {slot} to {binding}, not {piece}')
        if len(donor.mouths) < salvo:
            raise Refused(f'{piece} has {len(donor.mouths)} mouths for a salvo of {salvo}')
        if not LIVE_VICTOR.is_file():
            raise Refused(f'{LIVE_VICTOR} is missing, so the live {mech} frame cannot be checked')
        live = np.array(json.loads(LIVE_VICTOR.read_text())['joints'][joint]['position_cm'])
        archived = archived_joint(donor, measure)
        if np.abs(live - archived).max() > 1.:
            raise Refused(f'{joint} of the live {mech} is at {live.tolist()}, the archive\'s {measure} at {vtr.r3(archived)}')
        body = f'objects/mechs/{mech}/body/{mech}_body'
        if donor.material_file != body:
            raise Refused(f'{piece} is drawn with {donor.material_file}, not {body}')
        record_mesh = convert_mesh(name, donor, vtr.sub_material_names(donor.pak.read(body + '.mtl')), output)
        meshes[name] = dict(record_mesh, variant=variant, material_file=body + '.mtl')
        stations.append(dict(mount=mount, mesh=name, joint=joint, piece=piece, hardpoint=binding[0][1], component=binding[0][0],
                             client_slot=slot, position_cm=record_mesh['frame']['origin_cm'],
                             rotation_xyzw=[round(float(c), 7) for c in quaternion(record_mesh['basis'])],
                             joint_check_cm=round(float(np.abs(live - archived).max()), 3)))
    for mesh in meshes.values():
        mesh.pop('basis')
    record = dict(item=item, name=weapon.get('name'), faction=weapon.get('faction'), projectile=kind, salvo=salvo,
                  impulse=number['impulse'], ammo=dict(type=value['ammoType'], per_shot=int(number['ammoPerShot']), module=int(module),
                                                       rounds_per_ton=rounds),
                  spread=number.get('spread', 0.), tracking=number.get('trackingstrength', 0.), volley_delay=number.get('volleydelay', 0.),
                  lifetime=number['lifetime'], falls=bool(np.any(gravity)), mesh=next(iter(config['meshes'])), meshes=meshes,
                  stations=stations)
    return record, dict(weapons_xml=weapons_sha, ammo_xml=ammo_sha)


def write_inline(records, sources, build):
    rows = []
    for r in records:
        rows.append(f'\t{{{r["item"]}, "{r["ammo"]["type"]}", {r["ammo"]["per_shot"]}, {r["ammo"]["module"]}, {r["ammo"]["rounds_per_ton"]}, '
                    f'{r["impulse"]:g}, {r["spread"]:g}, {r["tracking"]:g}, {r["volley_delay"]:g}, {r["lifetime"]:g}, '
                    f'{max(m["mouths"] for m in r["meshes"].values())}, "{r["mesh"]}"}},')
    INLINE.write_text('\n'.join([
        f'// Generated by ArtSource/Weapons/Stock/stock_weapons.py from MWO client {build}.',
        f'// Weapons.xml SHA-256 {sources["weapons_xml"]}',
        f'// Ammo.xml SHA-256 {sources["ammo_xml"]}',
        f'inline constexpr std::array<FImport, {len(rows)}> Imports = {{{{', *rows, '}};', '']), newline='\n')


def write_seats(records, build):
    rows = sorted(((s, r['item']) for r in records for s in r['stations']), key=lambda row: row[0]['mount'])
    lines = [f'// Generated by ArtSource/Weapons/Stock/stock_weapons.py from MWO client {build}: the archived VTR-DS station models.',
             '// {game mount, client item, mesh in /Game/LocalPlaytests/StockWeapons, live skeleton joint that carries it, the mesh\'s Exit',
             '//  (fire helper or mouth centroid) in live Victor feet-origin centimetres, rotation from the mesh\'s axes to the mech\'s}.',
             '// The archive\'s Bip01 R Forearm and left torso centre equal the live Forearm_R and Side_L within 1 cm.']
    for station, item in rows:
        x, y, z = station['position_cm']
        qx, qy, qz, qw = (round(c, 7) + 0. for c in station['rotation_xyzw'])   # no negative zeros in the table
        lines.append(f'{{{station["mount"]}, {item}, TEXT("{station["mesh"]}"), TEXT("{station["joint"]}"), '
                     f'FVector({x:.3f}, {y:.3f}, {z:.3f}), FQuat({qx:.7f}, {qy:.7f}, {qz:.7f}, {qw:.7f})}},')
    SEATS.write_text('\n'.join(lines) + '\n', newline='\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('game', type=Path, help='MWO Game folder')
    parser.add_argument('items', type=int, nargs='*', help='client item IDs (default: every configured weapon)')
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--skip-textures', action='store_true')
    options = parser.parse_args()
    items = options.items or sorted(WEAPONS)
    output = options.output
    output.mkdir(parents=True, exist_ok=True)
    data = cf.Pak(options.game / 'GameData.pak')
    records, sources = [], None
    for item in items:
        record, sources = import_item(options.game, item, data, output)
        records.append(record)

    # The donor slots in their stock paint: the body material's own skin colours, as the chassis ports use.
    slots, wanted, paks = {}, set(), []
    for r in records:
        for mesh in r['meshes'].values():
            pak = cf.Pak(options.game / mesh['donor']['pak'])
            paks.append(pak)
            for m in vtr.read_materials(pak.read(mesh['material_file'])):
                label = slot_label(mesh['donor']['mech'], m['name'])
                if label in mesh['slots']:
                    slots[label] = m
                    wanted.update(m['maps'].values())
    index = vtr.TextureIndex(paks + [cf.Pak(options.game / 'mechs/generic.pak'), cf.Pak(options.game / 'Textures.pak')])
    files = {} if options.skip_textures else vtr.convert_textures(index, wanted, output / 'Textures')
    (output / 'Materials.json').write_text(json.dumps(dict(
        about='Keyed by the donor material slot names, which are also the GLB material names. The stock paint is each slot\'s own '
              'skin colours (skin_colors_linear); maps are PNG relative to this folder, specular alpha is gloss.',
        slots={n: vtr.material_record(m, files) for n, m in slots.items()}), indent=1))
    build_file = options.game.parent / 'build_info.xml'
    build = vtr.ET.parse(build_file).findtext('BuildVersion') if build_file.exists() else 'unknown'
    (output / 'StockWeapons.json').write_text(json.dumps(dict(client_build=build, sources=sources, weapons=records), indent=1))
    # The generated definitions name every configured item, so a partial run leaves them as they are.
    if sorted(items) == sorted(WEAPONS):
        write_inline(records, sources, build)
        write_seats(records, build)
    else:
        print(f'partial run: {INLINE.relative_to(ROOT)} and {SEATS.relative_to(ROOT)} left unchanged')
    for r in records:
        for name, mesh in r['meshes'].items():
            f = mesh['fitting']
            c = mesh['collision']
            print(f"{r['item']} {r['name']}: {name} from {mesh['donor']['piece']}, {mesh['triangles']:,} triangles, {mesh['mouths']} mouths "
                  f"for a salvo of {r['salvo']}, {f['low'][0]:.1f} to {f['high'][0]:.1f} cm along the bore, slots {mesh['slots']}")
            print(f"   collision {c['mesh']}: {c['triangles']} proxy triangles; probe along {c['probe']['direction']} meets the proxy at "
                  f"{c['probe']['proxy_cm']} cm and the visible surface at {c['probe']['render_cm']} cm")
        for st in r['stations']:
            print(f"   station {st['mount']} {st['mesh']} on {st['joint']}: Exit {st['position_cm']}, rotation {st['rotation_xyzw']} "
                  f"(hardpoint {st['hardpoint']} slot {st['client_slot']}, live joint within {st['joint_check_cm']} cm)")
        print(f"   ammo {r['ammo']['type']} module {r['ammo']['module']}: {r['ammo']['rounds_per_ton']} per ton, {r['ammo']['per_shot']} per shot; "
              f"impulse {r['impulse']}, spread {r['spread']}, tracking {r['tracking']}, volley delay {r['volley_delay']}")
    print(f'wrote {output}')


if __name__ == '__main__':
    main()
