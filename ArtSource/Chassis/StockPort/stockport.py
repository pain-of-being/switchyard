"""Port a stock MWO 'Mech from the original client into Switchyard's authoring formats.

    uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/StockPort/stockport.py <Chassis> "<client>/Game"

<Chassis> accepts Stalker (STK-3F), Centurion (CN9-A), Catapult (CPLT-C1), Trebuchet (TBT-5N) or Locust (LCT-1E), and from
1.4.343.0 the canaries Piranha (PIR-1) and Sunder (SD1-O). Reads the chassis archive, GameData.pak, Objects.pak, generic.pak,
jenner.pak, Textures.pak and any chassis archive whose folder a cockpit map names by its exact path, and writes
private inputs under Saved/StockPort/<Chassis>/ (never into the tracked tree):

    SK_<Chassis>.glb            the exterior in the stock fit, rigidly skinned on Switchyard's posed-biped joints, with each
                                weapon on Port_N_Gun, each empty-mount cover on Port_N_Cover and the optional guns on theirs
    SM_<Chassis>Cockpit.glb     the stock cockpit, its prop and the bound joystick and throttle, in the same feet-origin frame
    Materials.json, Textures/   every material of both meshes in the stock paint, with the client's maps as PNG
    Hits.json                   the CHR body and fitted CGA physical surfaces with armor regions and joints (hitboxes.py)
    <Chassis>.json              the frame, joints, eye, ports, tubes, fit, pieces, regions and counts that were measured

The axes are the Dragon Slayer port's (ArtSource/Chassis/DragonSlayer/convert.py): chassis centimetres +X forward, +Y right,
+Z up from the client's metres (+x right, +y forward, +z up) as (y, x, z) * 100, and glTF Y-up metres as (X, Z, Y) / 100.
"""
import argparse
import hashlib
import json
import os
import re
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(HERE.parent / 'DragonSlayer'))
import convert as vtr                    # the Victor port's axes, textures and material records
import cryfile as cf
from gltfwrite import Glb
sys.path.insert(0, str(HERE))
import hitboxes
sys.path.insert(0, str(ROOT / 'Scripts'))
import rosterfit
from ExportStockChassisStats import client_build, selected_omnipods

GENERATOR = 'Switchyard private stock chassis port'
REGION = vtr.REGION

CHASSIS = dict(
    Stalker=dict(
        pak='mechs/stalker.pak', folder='objects/mechs/stalker', prefix='stk', variant='STK-3F', mdf='stk-3f.mdf',
        loadout='Libs/MechLoadout/stk-3f.xml',
        # The runtime's mount numbers, by the piece each stock weapon selects.
        mounts={'stk_left_arm_forearm_laser_eh1': 0, 'stk_left_arm_forearm_laser_eh2': 2, 'stk_left_arm_forearm_missile10_mh1': 14,
                'stk_right_arm_forearm_laser_eh1': 1, 'stk_right_arm_forearm_laser_eh2': 3, 'stk_right_arm_forearm_missile10_mh1': 15,
                'stk_left_torso_laser_eh1': 4, 'stk_left_torso_missile6_mh1': 7,
                'stk_right_torso_laser_eh1': 6, 'stk_right_torso_missile6_mh1': 8},
        # Empty mounts use (section, item, index within its hardpoint family). Client IDs vary by release.
        optional={11: ('right_torso', '1014', 0)},
        stock={('left_arm', '1001'): 2, ('right_arm', '1001'): 2, ('left_arm', '1027'): 1, ('right_arm', '1027'): 1,
               ('left_torso', '1008'): 1, ('right_torso', '1008'): 1, ('left_torso', '1031'): 1, ('right_torso', '1031'): 1}),
    Centurion=dict(
        pak='mechs/centurion.pak', folder='objects/mechs/centurion', prefix='cn9', variant='CN9-A', mdf='cn9-a.mdf',
        loadout='Libs/MechLoadout/cn9-a.xml',
        mounts={'cn9_centre_torso_laser_eh1': 5, 'cn9_centre_torso_laser_eh2': 16, 'cn9_left_torso_missile10_mh1': 7,
                'cn9_right_arm_forearm_ac10_bh1': 1},
        optional={4: ('left_torso', '1027', 1), 9: ('left_torso', '1027', 2), 11: ('right_torso', '1014', 0)},
        stock={('centre_torso', '1001'): 2, ('left_torso', '1027'): 1, ('right_arm', '1020'): 1}),
    Catapult=dict(
        pak='mechs/catapult.pak', folder='objects/mechs/catapult', prefix='cplt', variant='CPLT-C1', mdf='cplt-c1.mdf',
        loadout='Libs/MechLoadout/cplt-c1.xml', mounts={'cplt_centre_torso_laser_eh1': 5, 'cplt_centre_torso_laser_eh2': 16,
                'cplt_left_torso_laser_eh1': 4, 'cplt_right_torso_laser_eh1': 6, 'cplt_left_arm_upperarm_missile20_mh1': 0,
                'cplt_right_arm_upperarm_missile20_mh1': 1}, optional={11: ('right_torso', '1014', 0)},
        stock={('centre_torso', '1001'): 2, ('left_torso', '1001'): 1, ('right_torso', '1001'): 1,
               ('left_arm', '1028'): 1, ('right_arm', '1028'): 1}),
    Locust=dict(
        pak='mechs/locust.pak', folder='objects/mechs/locust', prefix='lct', variant='LCT-1E', mdf='lct-1e.mdf',
        loadout='Libs/MechLoadout/lct-1e.xml',
        mounts={'lct_left_arm_upperarm_laser_eh1': 0, 'lct_left_arm_upperarm_laser_eh2': 2,
                'lct_right_arm_upperarm_laser_eh1': 1, 'lct_right_arm_upperarm_laser_eh2': 3},
        optional={14: ('left_arm', '1001', 2), 15: ('right_arm', '1001', 2), 11: ('right_torso', '1014', 0)},
        stock={('left_arm', '1001'): 1, ('left_arm', '1003'): 1,
               ('right_arm', '1001'): 1, ('right_arm', '1003'): 1}),
    Trebuchet=dict(
        pak='mechs/trebuchet.pak', folder='objects/mechs/trebuchet', prefix='tbt', variant='TBT-5N', mdf='tbt-5n.mdf',
        loadout='Libs/MechLoadout/tbt-5n.xml', mounts={'tbt_right_torso_missile15_mh1': 8, 'tbt_left_arm_forearm_missile15_mh1': 2,
                'tbt_left_arm_forearm_laser_eh1': 0, 'tbt_right_arm_forearm_laser_eh1': 1, 'tbt_right_arm_forearm_laser_eh2': 3},
        optional={15: ('right_arm', '1001', 2), 11: ('right_torso', '1014', 0)},
        stock={('right_torso', '1028'): 1, ('left_arm', '1028'): 1, ('left_arm', '1001'): 1, ('right_arm', '1001'): 2}),
    # Canaries from 1.4.343.0. Locals follow client order (hardpoint, then WeaponSlot) onto the legacy IDs by section;
    # IDs 17-21 are the runtime's: LT locals 4 and 5, RT local 5, the head, and the Piranha's left-torso AMS.
    Piranha=dict(
        pak='mechs/piranha.pak', folder='objects/mechs/piranha', prefix='pir', variant='PIR-1', mdf='pir-1.mdf',
        loadout='Libs/MechLoadout/pir-1.xml',
        mounts={'pir_left_arm_forearm_laser_eh1': 0, 'pir_right_arm_forearm_laser_eh1': 1, 'pir_centre_torso_laser_eh1': 5,
                **{f'pir_left_torso_mg_bh{n + 1}': m for n, m in enumerate((4, 7, 9, 10, 17, 18))},
                **{f'pir_right_torso_mg_bh{n + 1}': m for n, m in enumerate((6, 8, 11, 12, 13, 19))}},
        optional={21: ('left_torso', '1237', 0)},
        stock={('left_arm', '1212'): 1, ('right_arm', '1212'): 1, ('left_torso', '1209'): 6, ('right_torso', '1209'): 6,
               ('centre_torso', '1211'): 1}),
    Sunder=dict(
        pak='mechs/sunder.pak', folder='objects/mechs/sunder', prefix='sd1', variant='SD1-O', mdf='sd1-o.mdf',
        loadout='Libs/MechLoadout/sd1-o.xml',
        mounts={'sd1_left_arm_forearm_ac20_gh1': 0, 'sd1_right_arm_forearm_laser_eh1': 1, 'sd1_right_arm_forearm_laser_eh2': 3,
                'sd1_left_torso_laser_gh1': 4, 'sd1_right_torso_laser_gh1': 6, 'sd1_centre_torso_missile4_mh1': 5,
                'sd1_centre_torso_missile4_mh2': 16, 'sd1_head_cockpit_missile4_gh1': 20},
        optional={},
        stock={('left_arm', '1000'): 1, ('right_arm', '1008'): 2, ('left_torso', '1001'): 1, ('right_torso', '1001'): 1,
               ('centre_torso', '1004'): 2, ('head', '1004'): 1}),
)

# Body materials that later pieces outgrew: those pieces name a slot one past the end of the shipped .mtl. Each piece's
# UVs were checked against the client maps by drawing their wireframes over them.
MATERIAL_REPAIRS = {
    # The Grand Summoner's hero forearms and mh11 missile covers name slot 6. Their islands fill 54% of summoner_geo
    # (slot 5) and trace its painted panels; the Summoner's own geo pieces use 6% of that sheet.
    'objects/mechs/summoner/body/summoner_body': dict(remap={6: 5}),
    # CHP-AP's rear wings name slot 5. champion_geo_* ship in champion.pak, but no material lists them, and the wing
    # islands trace that sheet's panels, bolts and vents.
    'objects/mechs/champion/body/champion_body': dict(geo='champion_geo'),
}


def geo_material(mtl, body, geo):
    """Append the geo slot a body material lacks. The client's geo slots (SUMMONER, COMMANDO) are the body slot without its
    customised skin, drawn with the <geo>_dif/_spc/_ddn maps beside the body maps."""
    text = mtl.decode('utf-8-sig')
    source = re.search(rf'<Material [^>]*Name="{body}".*?</Material>', text, re.S).group(0)
    folder = re.search(r'Map="Diffuse" File="([^"]+)/[^/"]+"', source).group(1)
    entry = source.replace(f'Name="{body}"', f'Name="{geo}"', 1).replace('%CUSTOMIZEDSKIN', '')
    entry = re.sub(r'GenMask="([0-9A-Fa-f]+)"', lambda m: f'GenMask="{int(m.group(1), 16) & ~0x100:X}"', entry, 1)
    entry = re.sub(r' SkinColor(?:Primary|Secondary|Tertiary)="[^"]*"', '', entry)
    for kind, suffix in (('Diffuse', 'dif'), ('Specular', 'spc'), ('Bumpmap', 'ddn')):
        entry = re.sub(rf'(Map="{kind}" File=")[^"]+', rf'\g<1>{folder}/{geo}_{suffix}.dds', entry, 1)
    head, tail = text.rsplit('</SubMaterials>', 1)
    return (head + entry + '\n </SubMaterials>' + tail).encode('utf-8')


# --- the stock fit --------------------------------------------------------------------------------------------

def slot_token(piece):
    """The hardpoint slot a piece fills: eh1, mh2 ... A blank's own b-form (eb1) names the same slot."""
    token = piece.rsplit('_', 1)[1]
    return re.sub(r'b(\d+)$', r'h\1', token)


def resolve_fit(spec, pak, data):
    """The stock pieces, the guns on their mounts, each mount's cover and the optional guns.

    Returns (body, guns, covers, removed): body pieces as (name, component); guns as dicts with mount, piece, item and
    hardpoint; covers as mount -> (name, component); removed, the MDF blanks a stock gun replaces."""
    mdf = vtr.xml(pak.read(f"{spec['folder']}/{spec['mdf']}"))
    loadout = vtr.xml(data.read(spec['loadout']))
    kinds, aliases, names = {}, {}, {}
    for w in vtr.xml(data.read('Libs/Items/Weapons/Weapons.xml')).iter('Weapon'):
        aliases[w.get('id')] = set(w.get('HardpointAliases', '').split(','))
        names[w.get('id')] = w.get('name')
        stats = w.find('WeaponStats')
        if stats is not None and stats.get('type') in vtr.HARDPOINT_TYPE:
            kinds[w.get('id')] = vtr.HARDPOINT_TYPE[stats.get('type')]
    hardpoints = {}
    for h in vtr.xml(pak.read(f"{spec['folder']}/{Path(spec['folder']).name}-hardpoints.xml")).findall('Hardpoint'):
        hardpoints[h.get('id')] = dict(slots=[[(a.get('AName'), a.get('search')) for a in s.findall('Attachment')] for s in h.findall('WeaponSlot')],
                                       empty=h.get('NoWeaponAName'))

    def cover_of(hid, slot):
        options = hardpoints[hid]['slots'][slot]
        default = next((a for a, search in options if search == 'Default'), None)
        return hardpoints[hid]['empty'] or default

    def piece_at(hid, slot, item):
        piece = next((a for a, search in hardpoints[hid]['slots'][slot] if a and search in aliases[item]), None)
        if piece is None:
            raise ValueError(f'{spec["variant"]}: item {item} has no attachment at hardpoint {hid}, slot {slot + 1}')
        return piece

    body, guns, covers, removed, counted = [], [], {}, [], {}
    components = {c.attrib['Name']: c for c in mdf.find('ComponentList')}
    stock = {c.attrib['Name']: c for c in loadout.iter('component')}
    pods = selected_omnipods(pak, data, spec['folder'], components, stock)
    if "row" in spec:
        return rosterfit.resolve(spec, mdf, loadout, hardpoints, pods)
    slots = {}
    used = {}
    for name, comp in components.items():
        _, pod = pods.get(name, (None, ()))
        contents = (*comp, *pod)
        for point in (h for h in contents if h.tag == 'Hardpoint'):
            hid, kind = point.attrib['ID'], int(point.attrib['Type'])
            slots.setdefault((name, kind), []).extend((hid, i) for i in range(len(hardpoints[hid]['slots'])))
        stock_component = stock.get(name)
        for weapon in stock_component.findall('Weapon') if stock_component is not None else ():
            wid = weapon.get('ItemID')
            key = (name, kinds.get(wid))
            ordinal = used.get(key, 0)
            if ordinal >= len(slots.get(key, ())):
                raise ValueError(f'{spec["variant"]} {name}: no fitted hardpoint for stock item {wid}')
            hid, slot = slots[key][ordinal]
            guns.append(dict(component=name, item=wid, weapon=names[wid], hardpoint=hid, slot=slot + 1,
                             piece=piece_at(hid, slot, wid), group=weapon.get('WeaponGroup', '0'),
                             cover=cover_of(hid, slot), stock=True))
            counted[(name, wid)] = counted.get((name, wid), 0) + 1
            used[key] = ordinal + 1
        for child in contents:
            for att in child.iter('Attachment'):
                if att.get('AName'):
                    body.append((att.get('AName'), name, att.get('permanentPiece') == '1'))
    assert counted == spec['stock'], counted
    for mount, (name, wid, ordinal) in spec['optional'].items():
        key = (name, kinds.get(wid))
        if ordinal < used.get(key, 0) or ordinal >= len(slots.get(key, ())):
            raise ValueError(f'{spec["variant"]} {name}: no empty hardpoint {ordinal + 1} for item {wid}')
        hid, slot = slots[key][ordinal]
        guns.append(dict(component=name, item=wid, weapon=names[wid], hardpoint=hid, slot=slot + 1, piece=piece_at(hid, slot, wid),
                         group=None, cover=cover_of(hid, slot), stock=False, mount=mount))
    filled = {(g['component'], slot_token(g['piece'])) for g in guns if g['stock']}
    removed = [n for n, c, _ in body if 'blank' in n and (c, slot_token(n)) in filled]
    body = [(n, c, permanent) for n, c, permanent in body if n not in removed]
    for index, gun in enumerate(g for g in guns if g['stock']):
        gun['mount'] = spec['mounts'][gun['piece']] if spec['mounts'] else index
    mounts = [g['mount'] for g in guns]
    assert len(set(mounts)) == len(mounts), mounts
    for gun in guns:
        # A hardpoint without its own empty piece falls back to the MDF blank the stock gun replaced in that slot.
        section = gun['piece'].rsplit('_', 2)[0]          # cn9_left_torso of cn9_left_torso_missile10_mh1
        gun['cover'] = gun['cover'] or next((n for n in removed if n.startswith(section + '_') and slot_token(n) == slot_token(gun['piece'])), None)
        if gun['cover']:
            covers[gun['mount']] = (gun['cover'], gun['component'])
    pieces = [n for n, _, _ in body] + [g['piece'] for g in guns]
    assert len(set(pieces)) == len(pieces), pieces
    return body, guns, covers, removed, loadout.get('MechID')


# --- skeleton -------------------------------------------------------------------------------------------------

# Rig joints and the native bones whose pieces they may carry.
NATIVE_OF = dict(Pelvis=('Pelvis', 'Hip'), Torso=('COCKPIT', 'Spine', 'Clavicle'), HullShell=('COCKPIT', 'Spine2'), Canopy=('COCKPIT',),
                 Side=('COCKPIT', 'Spine2'), UpperArm=('UpperArm',), Forearm=('Forearm',), Thigh=('Thigh', 'Knee'), Shin=('Calf',),
                 Foot=('Foot', 'Toe0', 'talon', 'Heel', 'pinky', 'index'))


def section_joint(prefix, piece, component, native):
    """The joint that carries a body piece: one rigid influence, on the joint that moves its native bone."""
    side = 'L' if component.startswith('left') else 'R' if component.startswith('right') else None
    part = piece[len(prefix) + 1:]
    if component == 'head':
        joint = 'Canopy'
    elif component.startswith('centre_torso'):
        joint = 'Pelvis' if 'pelvis' in part else 'HullShell' if part == 'centre_torso' else 'Torso'
    elif '_torso' in component:
        joint = 'Side_' + side
    elif component.endswith('_arm'):
        # A clavicle or the SD1's shoulder pauldron rides COCKPIT and twists with the torso.
        joint = 'Torso' if 'clavicle' in part or 'shoulder' in part else 'UpperArm_' + side if 'upperarm' in part else 'Forearm_' + side
    elif component.endswith('_leg'):
        joint = next(j for key, j in (('hip', 'Pelvis'), ('thigh', 'Thigh_'), ('knee', 'Thigh_'), ('calf', 'Shin_'),
                                      ('foot', 'Foot_'), ('toe', 'Foot_'), ('talon', 'Foot_'), ('heel', 'Foot_'),
                                      ('pinky', 'Foot_'), ('index', 'Foot_')) if key in part)
        joint = joint + side if joint.endswith('_') else joint
    else:
        raise KeyError(piece)
    base = joint.split('_')[0]
    assert any(k.lower() in native.lower() for k in NATIVE_OF[base]), (piece, native, joint)
    return joint


class Piece:
    """One CGA placed by its CDF attachment: an absolute bind-pose transform in client space."""

    def __init__(self, pak, attachments, name, component):
        a = attachments[name]
        self.name, self.component, self.native = name, component, a.get('BoneName')
        self.region = vtr.COMPONENT_REGION[component]
        self.material_file = a.get('Material', '').lower().replace('\\', '/')
        self.rotation = cf.quaternion_matrix(*vtr.floats(a.get('Rotation')))
        self.position = vtr.floats(a.get('Position'))
        self.model = cf.Model(pak.read(a.get('Binding')))
        self.meshes = self.model.drawn()

    def placed(self, mesh):
        world = (mesh['pos'] @ mesh['a'] + mesh['t']) @ self.rotation.T + self.position
        n = (mesh['normal'] @ mesh['a']) @ self.rotation.T
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        return vtr.to_chassis(world), vtr.direction_to_chassis(n)

    def points(self):
        return np.concatenate([self.placed(m)[0] for m in self.meshes])

    def bounds(self):
        p = self.points()
        return p.min(0), p.max(0)

    def fires(self):
        """The fire helpers in client order (fire, fire2 ... fireN): chassis cm origins and unit axes."""
        found = []
        for node, n in self.model.nodes.items():
            m = re.fullmatch(r'fire(\d*)', n['name'].lower())
            if m:
                a, t = self.model.node_matrix(node)
                axes = [vtr.direction_to_chassis((np.eye(3)[i] @ a) @ self.rotation.T) for i in range(3)]
                found.append((int(m.group(1) or 1), vtr.to_chassis(t @ self.rotation.T + self.position), [ax / np.linalg.norm(ax) for ax in axes]))
        found.sort(key=lambda f: f[0])
        assert [f[0] for f in found] == list(range(1, len(found) + 1)), (self.name, [f[0] for f in found])
        return [(origin, axes) for _, origin, axes in found]

    def triangles(self):
        return int(sum(len(m['tri']) for m in self.meshes))


# --- writers --------------------------------------------------------------------------------------------------

def add_mesh(slots, piece, joint_index):
    for mesh in piece.meshes:
        pos, nrm = piece.placed(mesh)
        flat = mesh['tri'].reshape(-1)
        for first, count, mat in mesh['subsets']:
            tri = flat[first:first + count].reshape(-1, 3)
            used, inverse = np.unique(tri, return_inverse=True)
            b = slots.setdefault(mat, dict(pos=[], nrm=[], uv=[], uv1=[], joint=[], tri=[], count=0))
            b['pos'].append(pos[used]); b['nrm'].append(nrm[used]); b['uv'].append(mesh['uv'][used])
            b['uv1'].append(np.tile([REGION[piece.region] / 7., .5], (len(used), 1)))
            b['joint'].append(np.full(len(used), joint_index))
            b['tri'].append(inverse.reshape(-1, 3) + b['count']); b['count'] += len(used)


def write_skin(path, title, joints, slots, slot_names):
    """Switchyard.glb's skeleton structure: Root rotated -90 degrees about X over Blender-axes translations, every other
    joint with an identity rest rotation, so bind rotations import as the Timber Wolf's do."""
    glb = Glb(GENERATOR)
    names = list(joints)
    primitives, materials = [], []
    for mat in sorted(slots):
        b = slots[mat]
        count = b['count']
        joint_ids = np.zeros((count, 4), dtype=np.int64)
        joint_ids[:, 0] = np.concatenate(b['joint'])
        weights = np.zeros((count, 4))
        weights[:, 0] = 1.
        primitives.append(glb.primitive(len(materials), vtr.chassis_to_gltf(np.concatenate(b['pos'])), vtr.direction_to_gltf(np.concatenate(b['nrm'])),
                                        np.concatenate(b['uv']), np.concatenate(b['tri']), np.concatenate(b['uv1']), joint_ids, weights))
        materials.append(dict(name=slot_names[mat], pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1], metallicFactor=.5, roughnessFactor=.5)))
    nodes = [dict(name=title, children=[1, 2]), dict(name=path.stem, mesh=0, skin=0)]
    joint_node = {n: 2 + i for i, n in enumerate(names)}
    for n in names:
        parent, position, _ = joints[n]
        node = dict(name=n)
        if parent is None:
            node['rotation'] = [-.7071067690849304, 0, 0, .7071067690849304]
        else:
            d = position - joints[parent][1]
            node['translation'] = [float(d[0] * .01), float(-d[1] * .01), float(d[2] * .01)]
        children = [joint_node[c] for c in names if joints[c][0] == n]
        if children:
            node['children'] = children
        nodes.append(node)
    root_inverse = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], dtype=np.float64).T
    inverse = []
    for n in names:
        m = np.eye(4)
        m[:3, :3] = root_inverse
        m[:3, 3] = -root_inverse @ vtr.chassis_to_gltf(joints[n][1])
        inverse.append(m.T.reshape(-1))
    ibm = glb.accessor(np.array(inverse, dtype='<f4'), 'MAT4', 5126)
    skins = [dict(name=title, inverseBindMatrices=ibm, joints=[joint_node[n] for n in names])]
    glb.save(path, nodes, [dict(name=path.stem, primitives=primitives)], materials, [0], skins, title)
    return sorted(slots)


def add_static(buckets, model, transform, rotation, slot_key):
    """A model's triangles placed by transform (client metres -> client metres) into buckets keyed by material slot."""
    lo, hi, triangles = np.full(3, np.inf), np.full(3, -np.inf), 0
    for mesh in model.drawn():
        world = transform(mesh['pos'] @ mesh['a'] + mesh['t'])
        n = rotation(mesh['normal'] @ mesh['a'])
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        pos = vtr.to_chassis(world)
        lo, hi = np.minimum(lo, pos.min(0)), np.maximum(hi, pos.max(0))
        flat = mesh['tri'].reshape(-1)
        for first, count, mat in mesh['subsets']:
            tri = flat[first:first + count].reshape(-1, 3)
            used, inv = np.unique(tri, return_inverse=True)
            b = buckets.setdefault(slot_key(mat), dict(pos=[], nrm=[], uv=[], tri=[], count=0))
            b['pos'].append(pos[used]); b['nrm'].append(vtr.direction_to_chassis(n[used])); b['uv'].append(mesh['uv'][used])
            b['tri'].append(inv.reshape(-1, 3) + b['count']); b['count'] += len(used)
            triangles += len(tri)
    return lo, hi, triangles


# --- main -----------------------------------------------------------------------------------------------------

def port(chassis, game, output, skip_textures=False, spec=None):
    spec = spec or CHASSIS[chassis]
    automated = 'row' in spec
    folder, prefix = spec['folder'], spec['prefix']
    mech = Path(folder).name
    output.mkdir(parents=True, exist_ok=True)
    pak = cf.Pak(game / spec['pak'])
    data = cf.Pak(game / 'GameData.pak')
    objects = cf.Pak(game / 'Objects.pak')
    generic = cf.Pak(game / 'mechs/generic.pak')
    jenner = cf.Pak(game / 'mechs/jenner.pak')
    textures_pak = cf.Pak(game / 'Textures.pak')

    cdf = vtr.xml(pak.read(f'{folder}/{mech}.cdf'))
    attachments = {a.get('AName').casefold(): a for a in cdf.iter('Attachment')}
    if prefix is None:
        prefix = next(n.rsplit('_centre_torso', 1)[0] for n in attachments if n.endswith('_centre_torso'))
    if automated:
        primary = pak
        pak = rosterfit.DonorArchives(pak, game, cf.Pak)
    chr_path = cdf.find('Model').get('File')
    chr_mtl = cdf.find('Model').get('Material') + '.mtl'
    skeleton = {b['name']: b for b in cf.bones(pak.read(chr_path))}
    mdf = vtr.xml(pak.read(f"{folder}/{spec['mdf']}"))
    twist = {int(t.attrib['Mode']): t.attrib['Joint'] for t in mdf.iter('TwistJoint')}
    yaw_joint = { 'BONE_SPINE': 'Bip01 Spine', 'BONE_SPINE2': 'Bip01 Spine2' }[twist.get(3) or twist[1]]
    body_entries, guns, covers, removed, mech_id = resolve_fit(spec, pak, data)

    absent_body = [n for n, _, _ in body_entries if n not in attachments]
    if automated:
        body_entries = [(n, c, p) for n, c, p in body_entries if n in attachments]
    body = [Piece(pak, attachments, n, c) for n, c, _ in body_entries]
    permanent = [n for n, _, p in body_entries if p]
    gun_pieces = {g['mount']: Piece(pak, attachments, g['piece'], g['component']) for g in guns}
    if automated:
        # Some XML records name a nonexistent empty cover. An empty station exposes the underlying chassis.
        covers = {m: c for m, c in covers.items() if c[0] in attachments and pak.has(attachments[c[0]].get('Binding'))}
    cover_pieces = {m: Piece(pak, attachments, n, c) for m, (n, c) in covers.items()}
    body_material = f'{folder}/body/{mech}_body'
    if automated:
        body_folder = Path(chr_path.lower().replace('\\','/')).parent
        exterior_mech = body_folder.parent.name
        candidate = attachments[prefix+'_centre_torso'].get('Material', '').replace('\\','/').lower()
        body_material = candidate if candidate and pak.has(candidate+'.mtl') else str(body_folder / (exterior_mech+'_body'))
    body_mtl_path = body_material + '.mtl'
    body_mtl = pak.read(body_mtl_path)
    slot_names = vtr.sub_material_names(body_mtl)
    exterior_pieces = body + list(gun_pieces.values()) + list(cover_pieces.values())
    repair = MATERIAL_REPAIRS.get(body_material.lower().replace('\\', '/')) if automated else None
    if repair and max(s[2] for p in exterior_pieces for m in p.meshes for s in m['subsets']) >= len(slot_names):
        for m in (m for p in exterior_pieces for m in p.meshes):
            m['subsets'] = [(first, count, repair.get('remap', {}).get(mat, mat)) for first, count, mat in m['subsets']]
        if 'geo' in repair:
            body_mtl = geo_material(body_mtl, slot_names[0], repair['geo'])
            slot_names = vtr.sub_material_names(body_mtl)
    for p in exterior_pieces:
        if not automated and p.material_file != body_material and not p.material_file.endswith('/' + body_material):
            # Some later CDFs name a compiled placeholder with no standalone MTL.
            # These pieces still use the body material's subset indices, as they do in the older CDF.
            material = Path(p.material_file)
            placeholder = re.fullmatch(r'(?:material #\d+|\d+ - default|multimat_\d+)', material.name)
            if (material.parent != Path(body_material).parent or not placeholder or pak.has(p.material_file + '.mtl')
                    or p.model.material_file.lower().replace('\\', '/') != 'objects/mechs/skins/mechdefault.mtl'):
                raise ValueError(f'{p.name}: unsupported body material {p.material_file}')
        assert max(s[2] for m in p.meshes for s in m['subsets']) < len(slot_names), p.name

    # --- joints, parent before child, in chassis centimetres ---
    def native(name):
        return vtr.to_chassis(skeleton[name]['world'][:, 3])

    by_name = {p.name: p for p in body}
    joints = {}

    def joint(name, parent, position, note):
        joints[name] = (parent, np.asarray(position, dtype=np.float64), note)

    joint('Root', None, (0, 0, 0), 'the CDF root datum, z = 0 on nominal ground')
    joint('Pelvis', 'Root', native('Bip01 Pelvis'), 'Bip01 Pelvis')
    joint('Torso', 'Pelvis', native(yaw_joint), yaw_joint + ', the MDF twist joint')
    joint('HullShell', 'Torso', native('Bip01 Spine2'), f'render only: {prefix}_centre_torso, hidden in the pilot view')
    joint('Cockpit', 'Torso', native('COCKPIT'), 'COCKPIT')
    joint('Canopy', 'Cockpit', native('COCKPIT'), 'render only: the head pieces, hidden in the pilot view')
    def torso_bounds(component):
        regular = by_name.get(f'{prefix}_{component}')
        if regular is not None:
            return regular.bounds()
        pieces = [p.bounds() for p in body if p.component == component]
        if not pieces:
            raise ValueError(f'{spec["variant"]}: no donor mesh for {component}')
        return np.min([p[0] for p in pieces], axis=0), np.max([p[1] for p in pieces], axis=0)

    jets = {('L' if skeleton[n]['world'][0, 3] < 0 else 'R'): n for n in skeleton if re.fullmatch(r'jet\d+_m', n)}
    for s, label in (('L', 'left'), ('R', 'right')):
        lo, hi = torso_bounds(f'{label}_torso')
        centre = (lo + hi) / 2
        joint('Side_' + s, 'Torso', np.round(centre, 2), f'centre of {prefix}_{label}_torso (no native bone)')
        joint('Pod_' + s, 'Side_' + s, np.round([centre[0], centre[1], hi[2]], 2), f'top centre of {prefix}_{label}_torso; never skinned')
        if s in jets:
            joint('Exhaust_' + s, 'Torso', native(jets[s]), jets[s])
        else:
            rear = torso_bounds(f'{label}_torso_rear')
            joint('Exhaust_' + s, 'Torso', np.round((rear[0] + rear[1]) / 2, 2),
                  f'no jump jets: centre of {prefix}_{label}_torso_rear; never skinned')
        joint('UpperArm_' + s, 'Torso', native(f'Bip01 {s} UpperArm'), f'Bip01 {s} UpperArm')
        joint('Forearm_' + s, 'UpperArm_' + s, native(f'Bip01 {s} Forearm'), f'Bip01 {s} Forearm')
        joint('Thigh_' + s, 'Pelvis', native(f'Bip01 {s} Thigh'), f'Bip01 {s} Thigh')
        joint('Shin_' + s, 'Thigh_' + s, native(f'Bip01 {s} Calf'), f'Bip01 {s} Calf')
        joint('Hock_' + s, 'Shin_' + s, native(f'Bip01 {s} Foot'), f'Bip01 {s} Foot: the native calf is one rigid link, so this joint sits on the ankle')
        joint('Foot_' + s, 'Hock_' + s, native(f'Bip01 {s} Foot'), f'Bip01 {s} Foot')

    # --- the first-person eye ---
    cockpit_attachment = attachments['cockpit']
    view_offset = vtr.floats(mdf.find('Cockpit').get('ViewOffset'))
    cockpit_rotation = cf.quaternion_matrix(*vtr.floats(cockpit_attachment.get('Rotation')))
    cockpit_origin = vtr.floats(cockpit_attachment.get('Position'))
    # A CDF cockpit can be offset from its parent joint (CPLT-C1). Its absolute bind
    # placement and MDF view offset locate the pilot, including on a rotated attachment.
    eye = vtr.to_chassis(cockpit_origin + cockpit_rotation @ view_offset)
    joint('Port_Eye', 'Cockpit', eye, f'COCKPIT attachment + the MDF view offset {view_offset.tolist()} m')

    # --- ports ---
    def posed_joint(piece):
        def from_section():
            return section_joint(prefix, piece.name, piece.component, piece.native)
        return rosterfit.body_joint(piece, skeleton, from_section) if automated else from_section()

    for p in body:
        p.joint = posed_joint(p)
    ports = {}
    for g in sorted(guns, key=lambda g: g['mount']):
        mount, gun = g['mount'], gun_pieces[g['mount']]
        section = posed_joint(gun)
        section = {'HullShell': 'Torso', 'Canopy': 'Cockpit'}.get(section, section)
        fires = gun.fires()
        assert fires, gun.name
        tip = np.mean([o for o, _ in fires], axis=0) if len(fires) > 1 else fires[0][0]
        lo, hi = gun.bounds()
        base = f'Port_{mount}'
        joint(base, section, tip, f'{"centroid of the fire helpers" if len(fires) > 1 else "fire helper"} of {gun.name}')
        for i, (origin, _) in enumerate(fires if len(fires) > 1 else []):
            joint(f'{base}_Tube_{i:02d}', base, origin, f'fire{i + 1 if i else ""} of {gun.name}')
        joint(f'{base}_Gun', section, (lo + hi) / 2, f'centre of {gun.name}; carries it')
        gun.joint = f'{base}_Gun'
        if mount in cover_pieces:
            cover = cover_pieces[mount]
            clo, chi = cover.bounds()
            joint(f'{base}_Cover', section, (clo + chi) / 2, f'centre of {cover.name}; carries it, shown while mount {mount} is empty')
            cover.joint = f'{base}_Cover'
        ports[mount] = dict(weapon=g['weapon'], item=g['item'], stock=g['stock'], component=g['component'], hardpoint=g['hardpoint'],
                            slot=g['slot'], group=g['group'], piece=gun.name, cover=covers.get(mount, (None,))[0], section=section,
                            position_cm=vtr.r3(tip), tubes=[vtr.r3(o) for o, _ in fires] if len(fires) > 1 else [],
                            axes=[vtr.r3(ax, 5) for ax in fires[0][1]], forward=vtr.r3(fires[0][1][1], 5))
    names = list(joints)
    index = {n: i for i, n in enumerate(names)}

    # --- exterior: body and stock guns once each; covers and optional guns on their own joints ---
    slots, owner, report_pieces = {}, {}, []
    stock_parts = body + [gun_pieces[g['mount']] for g in guns if g['stock']]
    extra_parts = [gun_pieces[g['mount']] for g in guns if not g['stock']] + list(cover_pieces.values())
    for piece in stock_parts + extra_parts:
        if not automated and piece in stock_parts:
            for mesh in piece.meshes:
                rounded = np.rint(piece.placed(mesh)[0] * 100).astype(np.int64)
                for t in mesh['tri']:
                    key = tuple(sorted(map(tuple, rounded[t])))
                    assert owner.setdefault(key, piece.name) == piece.name, f'{piece.name} repeats a triangle of {owner[key]}'
        add_mesh(slots, piece, index[piece.joint])
        lo, hi = piece.bounds()
        report_pieces.append(dict(name=piece.name, component=piece.component, region=piece.region, native_bone=piece.native,
                                  joint=piece.joint, stock=piece in stock_parts, permanent=piece.name in permanent,
                                  triangles=piece.triangles(), bounds_cm=[vtr.r3(lo, 2), vtr.r3(hi, 2)]))
    skin_path = output / f'SK_{chassis}.glb'
    used_slots = write_skin(skin_path, chassis, joints, slots, slot_names)

    # --- cockpit: the shell, its prop and the two bound controls, through the COCKPIT attachment ---
    pilot_cdf = vtr.xml(pak.read(cockpit_attachment.get('Binding')))
    pilot_atts = {a.get('AName'): a for a in pilot_cdf.iter('Attachment')}
    shell_att = pilot_atts['cockpit']
    assert vtr.floats(shell_att.get('Position')).tolist() == [0, 0, 0] and vtr.floats(shell_att.get('Rotation')).tolist() == [1, 0, 0, 0]
    shell_mtl_path = shell_att.get('Material').lower().replace('\\', '/') + '.mtl'
    shell_mtl = pak.read(shell_mtl_path)
    cockpit_slots = vtr.sub_material_names(shell_mtl)
    shell = cf.Model(pak.read(shell_att.get('Binding')))
    # The client binds sub-materials by index. A compiled placeholder name ('Material #0') takes the .mtl's name, as do the
    # names of a cockpit the shell was built from (SD1-O keeps the Adder's) while most slots still match in place.
    placeholders = {i: c for i, (m, c) in enumerate(zip(cockpit_slots, shell.sub_materials)) if m != c}
    borrowed = [c for c in placeholders.values() if not re.fullmatch(r'Material #\d+', c)]
    assert automated or len(cockpit_slots) == len(shell.sub_materials) and (not borrowed or 2 * len(placeholders) < len(cockpit_slots)), \
        (cockpit_slots, shell.sub_materials)

    unbound_slots = {}
    if automated:
        maximum = max(k for m in shell.drawn() for _, _, k in m['subsets'])
        while len(cockpit_slots) <= maximum:
            cockpit_slots.append(None)
        for i, name in enumerate(cockpit_slots):
            if not name:
                cockpit_slots[i] = f'UnboundShell_{i}'
                unbound_slots[cockpit_slots[i]] = dict(name=cockpit_slots[i], shader='Unbound', maps={}, params={},
                                                        tint=[.18,.18,.18], opacity=1., specular=[0,0,0], shininess=0, glow=0, features='')
    def mech_space(local):
        return local @ cockpit_rotation.T + cockpit_origin

    buckets = {}
    lo, hi, shell_triangles = add_static(buckets, shell, mech_space, lambda n: n @ cockpit_rotation.T, lambda m: cockpit_slots[m])
    bounds = [lo, hi]
    props = {}
    for piece in mdf.find('Cockpit').iter('Attachment'):
        name = piece.get('AName')
        if name == 'cockpit':
            continue
        att = attachments[name]
        model = cf.Model(pak.read(att.get('Binding')))
        rotation, position = cf.quaternion_matrix(*vtr.floats(att.get('Rotation'))), vtr.floats(att.get('Position'))
        # A prop is drawn with the cockpit's material or the exterior body's, and shares that material's slots.
        stem = Path(model.material_file.replace('\\', '/')).stem.lower()
        prop_slots = cockpit_slots if stem == Path(shell_mtl_path).stem.lower() else slot_names if stem == f'{mech}_body' else None
        if automated:
            chosen = att.get('Material',model.material_file).replace('\\','/').lower()
            prop_slots = slot_names if '/body/' in chosen else cockpit_slots
        assert prop_slots and (automated or model.sub_materials == prop_slots[:len(model.sub_materials)]), (name, model.material_file, model.sub_materials)
        # A mech CDF attachment is already an absolute bind-pose transform; only the pilot CDF's contents go through COCKPIT.
        plo, phi, tris = add_static(buckets, model, lambda p: p @ rotation.T + position, lambda n: n @ rotation.T,
                                    lambda m, prop_slots=prop_slots: prop_slots[m])
        bounds = [np.minimum(bounds[0], plo), np.maximum(bounds[1], phi)]
        props[name] = dict(binding=att.get('Binding'), material_file=model.material_file, triangles=tris,
                           slots=sorted({prop_slots[s[2]] for m in model.drawn() for s in m['subsets']}), bounds_cm=[vtr.r3(plo, 2), vtr.r3(phi, 2)])
    pilot_bones = {b['name']: b for b in cf.bones(objects.read('objects/characters/pilot/pilot.chr'))}
    controls, control_slots = {}, {}
    for name in ('control_joystick', 'control_throttle'):
        att = pilot_atts[name]
        rotation, position = cf.quaternion_matrix(*vtr.floats(att.get('Rotation'))), vtr.floats(att.get('Position'))
        bone = pilot_bones[att.get('BoneName')]['world']
        assert np.abs(position - bone[:, 3]).max() < 1e-4 and np.abs(rotation - bone[:, :3]).max() < 1e-4, name
        model = cf.Model(objects.read(att.get('Binding')))
        override = att.get('Material').lower().replace('\\', '/') + '.mtl'
        # The Jenner's shared cockpit material, unless the chassis ships its own (PIR-1).
        if automated and not pak.has(override) and not jenner.has(override):
            # The Hellspawn pilot CDF points into its own folder with the Jenner material's full filename.
            shared = 'objects/mechs/jenner/cockpit_standard/' + Path(override).name
            if jenner.has(shared):
                override = shared
        override_mtl = (pak if pak.has(override) else jenner).read(override)
        override_names = vtr.sub_material_names(override_mtl)
        used = {s[2] for m in model.drawn() for s in m['subsets']}
        assert len(used) == 1 and (automated or all(override_names[m] == model.sub_materials[m] for m in used)), (name, used)
        (mat,) = used
        clo, chi, tris = add_static(buckets, model, lambda p, r=rotation, t=position: mech_space(p @ r.T + t),
                                    lambda n, r=rotation: (n @ r.T) @ cockpit_rotation.T, lambda m, n=name: n)
        bounds = [np.minimum(bounds[0], clo), np.maximum(bounds[1], chi)]
        control_slots[name] = dict(client_sub_material=override_names[mat], override_material=att.get('Material'),
                                   mtl_entry=vtr.read_materials(override_mtl)[mat])
        controls[name] = dict(binding=att.get('Binding'), bone=att.get('BoneName'), triangles=tris, bounds_cm=[vtr.r3(clo, 2), vtr.r3(chi, 2)])
    # The shell's slots, then any exterior slots a prop borrows, then one slot per control.
    order = [s for s in cockpit_slots if s in buckets] + [s for s in slot_names if s in buckets and s not in cockpit_slots] + list(controls)
    cg = Glb(GENERATOR)
    prims, materials = [], []
    for slot in order:
        b = buckets[slot]
        prims.append(cg.primitive(len(materials), vtr.chassis_to_gltf(np.concatenate(b['pos'])), vtr.direction_to_gltf(np.concatenate(b['nrm'])),
                                  np.concatenate(b['uv']), np.concatenate(b['tri'])))
        materials.append(dict(name=slot, pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1], metallicFactor=.5, roughnessFactor=.5)))
    cockpit_name = f'SM_{chassis}Cockpit'
    cg.save(output / f'{cockpit_name}.glb', [dict(name=cockpit_name, mesh=0)], [dict(name=cockpit_name, primitives=prims)],
            materials, [0], None, cockpit_name)
    cockpit_triangles = sum(len(np.concatenate(buckets[s]['tri'])) for s in order)

    # --- materials and textures ---
    stock_materials = vtr.read_materials(body_mtl)
    cockpit_materials = [m for m in vtr.read_materials(shell_mtl) if m['name']] + list(unbound_slots.values())
    wanted = set()
    for group in (stock_materials, cockpit_materials, [c['mtl_entry'] for c in control_slots.values()]):
        for m in group:
            wanted.update(m['maps'].values())
    # A cockpit can borrow another chassis's maps (PIR-1's come from the Cougar and the Mad Cat Mk II). Each resolves by its
    # exact client path in the archive that owns its folder (objects/mechs/<name>/ -> mechs/<name>.pak), never by file name.
    owners = sorted({m.group(1) for path in wanted if (m := re.match(r'objects/mechs/([^/]+)/', path.lower().replace('\\', '/')))}
                    - {mech, 'generic', 'jenner'})
    borrowed = [cf.Pak(game / f'mechs/{o}.pak') for o in owners if (game / f'mechs/{o}.pak').is_file()]
    primary_paks = [primary, *(p for p in pak.others.values() if p)] if automated else [pak]
    index_tex = vtr.TextureIndex([*primary_paks, generic, textures_pak, jenner, objects, *borrowed])
    # Converted maps are named by file stem alone, so two different client textures must not share one.
    stems = {}
    for path in wanted:
        if index_tex.find(path):
            stems.setdefault(Path(path).stem.lower(), set()).add(re.sub(r'\.\w+$', '', path.lower().replace('\\', '/')))
    clashes = {stem: sorted(paths) for stem, paths in stems.items() if len(paths) > 1}
    if clashes:
        raise ValueError(f'different client textures would share a converted file: {clashes}')
    if automated and not skip_textures:
        # The roster batch exports each asset in a private Work/<task>/<asset> directory.
        cache_parent = output.parents[2] if output.parent.parent.name == 'Work' else output.parent
        cache = Path(os.environ.get('STOCK_TEXTURE_CACHE', cache_parent / '.StockTextureCache'))
        files = rosterfit.cached_textures(index_tex, wanted, output / 'Textures', cache, vtr)
    else:
        files = {} if skip_textures else vtr.convert_textures(index_tex, wanted, output / 'Textures')
    paint_xml = data.read('Libs/Items/PaintStats.xml').decode('utf-8-sig', 'replace')
    paint_rows = [dict(re.findall(r'(\w+)="([^"]*)"', r)) for r in re.findall(r'<PaintStats [^>]*/>', paint_xml) if 'PermanentID="5000"' in r]
    groups = [mech, exterior_mech] if automated else [mech]
    paint = next((r for group in groups for r in paint_rows if r.get('MechGroup','').lower() == group), None)
    if paint is None:
        if not automated:
            raise ValueError(f'{mech}: no stock paint')
        paint = dict(PermanentID='5000', MechGroup=mech, MTL=body_material)
    assert automated or paint['MTL'].lower() == f'{folder}/body/{mech}_body', paint
    paint_stats = dict(permanent_id=paint['PermanentID'], mech_group=paint['MechGroup'], mtl=paint['MTL'])
    # A body material whose skin colours are exactly pure red, green and blue (SD1-O) is a placeholder: the factory paint is
    # this row's p, s and t, each defaulting to the file's DefaultColor. Bodies with their own colours keep the old manifest.
    body_name = exterior_mech if automated else mech
    body_slot = next((m for m in stock_materials if m['name'] and m['name'].lower() == f'{body_name}_body'), None)
    skins = [[float(v) for v in body_slot['params'][k].split(',')] if body_slot and k in body_slot['params'] else None
             for k in ('SkinColorPrimary', 'SkinColorSecondary', 'SkinColorTertiary')]
    if skins == [[1., 0., 0.], [0., 1., 0.], [0., 0., 1.]]:
        default = re.search(r'<PaintStats\s[^>]*\bDefaultColor="([^"]+)"', paint_xml).group(1)
        paint_stats['rgb'] = [paint.get(channel, default) for channel in 'pst']
        paint_stats['rgb_note'] = (f'{body_slot["name"]} skin colours are the pure RGB placeholders; rgb is the factory primary, secondary '
                                   f'and tertiary from PaintStats.xml, missing channels inheriting DefaultColor {default}, as the client writes them (0xRRGGBB)')
    document = dict(
        about='Keyed by the client material slot names, which are also the GLB material names. Texture files are relative to this '
              'folder; *_alpha files hold a map\'s alpha where it has one (specular alpha is gloss). Normal maps are the client\'s '
              'ATI2 x/y with z rebuilt, y as stored. The stock paint is the body material\'s own skin colours (skin_colors_linear).',
        skins=dict(stock=dict(mtl=body_mtl_path, paint_stats=paint_stats,
                              slots={m['name']: vtr.material_record(m, files) for m in stock_materials})),
        cockpit=dict(mtl=shell_mtl_path, slots={**{m['name']: vtr.material_record(m, files) for m in cockpit_materials},
                                                **{n: dict(vtr.material_record(c['mtl_entry'], files), client_sub_material=c['client_sub_material'],
                                                           override_material=c['override_material']) for n, c in control_slots.items()}}),
        exterior_slot_order=[slot_names[m] for m in used_slots], cockpit_slot_order=order)
    (output / 'Materials.json').write_text(json.dumps(document, indent=1))

    # --- the armor surfaces ---
    hits = hitboxes.extract(pak, chr_path, chr_mtl,
                            [(piece, piece in stock_parts) for piece in stock_parts + extra_parts])
    (output / 'Hits.json').write_text(json.dumps(hits, separators=(',', ':')))

    # --- report ---
    exterior = np.array([b for p in report_pieces if p['stock'] for b in p['bounds_cm']])
    pilot_view = {j: [p['name'] for p in report_pieces if p['joint'] == j] for j in ('Canopy', 'HullShell')}
    meta = dict(
        chassis=chassis, variant=spec['variant'], mech_id=int(mech_id),
        client_build=client_build(game), absent_body_attachments=absent_body,
        pak=spec['pak'], pak_sha256=hashlib.sha256((game / spec['pak']).read_bytes()).hexdigest(),
        frame=dict(units='centimetres', axes='+X forward, +Y right, +Z up', datum='the CDF root: origin between the feet, z = 0 on nominal ground; nothing recentred',
                   from_client='chassis = (y, x, z) * 100 of the client model space (+x right, +y forward, +z up, metres)',
                   glb="glTF Y-up metres: (X, Z, Y) / 100, Switchyard.glb's convention; winding and normals unchanged",
                   rest_rotations='identity on every joint but Root'),
        eye=dict(port_eye_cm=vtr.r3(eye), includes_view_offset=True, cockpit_attachment_cm=vtr.r3(vtr.to_chassis(cockpit_origin)),
                 view_offset_m=view_offset.tolist(), cockpit_rotation_wxyz=vtr.floats(cockpit_attachment.get('Rotation')).tolist()),
        pilot_view=dict(bones=pilot_view, triangles={j: sum(p['triangles'] for p in report_pieces if p['joint'] == j) for j in pilot_view},
                        note='render-only joints carrying the exterior pieces around the eye; the hit model does not use them'),
        ports={str(m): v for m, v in sorted(ports.items())}, removed_blank_pieces=removed, permanent_pieces=permanent,
        joints={n: dict(parent=joints[n][0], position_cm=vtr.r3(joints[n][1]), source=joints[n][2]) for n in names},
        regions=REGION, pieces=report_pieces,
        bounds_cm=dict(exterior=[vtr.r3(exterior.min(0), 2), vtr.r3(exterior.max(0), 2)], cockpit=[vtr.r3(bounds[0], 2), vtr.r3(bounds[1], 2)]),
        materials=dict(exterior=[slot_names[m] for m in used_slots], cockpit=order,
                       compiled_placeholder_names={cockpit_slots[i]: c for i, c in placeholders.items()}), cockpit_props=props, controls=controls,
        hits=dict(proxies=hits['proxy_count'], body_triangles=hits['body_triangles'], attachments=hits['attachments'],
                  triangles=hits['triangles'], relabelled_box_faces=hits['relabelled_faces'],
                  per_proxy=hits['proxies'], targets_cm=hits['targets']),
        triangles=dict(exterior_stock=sum(p['triangles'] for p in report_pieces if p['stock']),
                       exterior_all=int(sum(len(np.concatenate(slots[m]['tri'])) for m in slots)),
                       cockpit_shell=int(shell_triangles), cockpit=int(cockpit_triangles)))
    if 'row' in spec:
        (output / 'Slots.json').write_text(json.dumps(rosterfit.slots_document(spec, ports, mech_id), indent=1))
    (output / f'{chassis}.json').write_text(json.dumps(meta, indent=1))
    return meta


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('chassis', help='registered chassis or alphanumeric asset key')
    parser.add_argument('--variant', help='exact variant key in the staged roster')
    parser.add_argument('--roster', type=Path, help='staged Roster.json')
    parser.add_argument('game', type=Path, help='MWO Game folder')
    parser.add_argument('--output', type=Path, help='default Saved/StockPort/<chassis>')
    parser.add_argument('--skip-textures', action='store_true')
    options = parser.parse_args()
    output = options.output or ROOT / 'Saved' / 'StockPort' / options.chassis
    if bool(options.roster) != bool(options.variant):
        parser.error('--variant and --roster must be supplied together')
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9]*', options.chassis):
        parser.error('asset key must be alphanumeric and start with a letter')
    spec = rosterfit.specification(json.loads(options.roster.read_text()), options.variant) if options.roster else None
    if spec and client_build(options.game) != spec['client_build']:
        parser.error('roster and game build differ')
    if not spec and options.chassis not in CHASSIS:
        parser.error('unknown chassis; use --variant and --roster for generated assets')
    meta = port(options.chassis, options.game, output, options.skip_textures, spec)
    t = meta['triangles']
    print(f"{meta['variant']}: {len(meta['pieces'])} pieces ({t['exterior_stock']:,} stock / {t['exterior_all']:,} skinned triangles), "
          f"{len(meta['joints'])} joints, {len(meta['ports'])} ports, cockpit {t['cockpit']:,} triangles -> {output}")
    print('eye', meta['eye']['port_eye_cm'], 'pilot view', meta['pilot_view']['triangles'])
    print('hits', meta['hits']['proxies'], 'proxies,', meta['hits']['triangles'], 'triangles,', meta['hits']['relabelled_box_faces'], 'generic stick faces labelled by their limb bone')
    for m, p in meta['ports'].items():
        print(f"  Port_{m:>2} {p['weapon']:<22} {p['piece']:<40} tubes={len(p['tubes'])} cover={p['cover']} stock={p['stock']}")


if __name__ == '__main__':
    main()
