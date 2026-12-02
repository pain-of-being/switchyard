"""Port the installed MWO Victor VTR-DS (Dragon Slayer) into Switchyard's authoring formats.

    uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/DragonSlayer/convert.py "<client>/Game"

Reads victor.pak, hero.pak, generic.pak, Textures.pak and GameData.pak from the installed client, and writes private
inputs under Saved/DragonSlayer/Source (never into the tracked tree):

    SK_VictorDragonSlayer.glb   the exterior as one rigidly skinned mesh in the stock fit, on Switchyard's semantic bones
    SM_DragonSlayerCockpit.glb  the stock cockpit interior and the two bound controls (joystick, throttle) at their neutral
                                transforms, in the same feet-origin frame so one transform registers all of it
    Materials.json, Textures/   every material the two meshes use, in the stock and Dragon Slayer hero paints
    DragonSlayer.json           the frame, bones, eye, weapon tips and tube helpers, regions and bounds that were measured

Axes. The client's model space is metres, +x right, +y forward, +z up, with z = 0 on nominal ground and the CDF
root at the origin. Switchyard's chassis space is centimetres, +X forward, +Y right, +Z up: chassis = (y, x, z) * 100.
The GLBs are glTF Y-up metres exactly as Switchyard.glb is, so a vertex is (X, Z, Y) / 100, a cyclic permutation of
the client's axes: handedness, winding and the stored normals' sense all survive unchanged. Nothing is recentred.
"""
import argparse
import hashlib
import io
import itertools
import json
import re
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cryfile as cf
from gltfwrite import Glb

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUTPUT = ROOT / 'Saved' / 'DragonSlayer' / 'Source'
GENERATOR = 'Switchyard private Dragon Slayer port'

MDF = 'objects/mechs/victor/vtr-ds.mdf'
CDF = 'objects/mechs/victor/victor.cdf'
CHR = 'objects/mechs/victor/body/victor.chr'
HARDPOINTS = 'objects/mechs/victor/victor-hardpoints.xml'
LOADOUT = 'Libs/MechLoadout/vtr-ds.xml'
MECH_ID = '87'

# MechChassis::ERegion order.
REGION = dict(Hull=0, Cockpit=1, LeftArm=2, RightArm=3, LeftLeg=4, RightLeg=5, LeftTorso=6, RightTorso=7)
COMPONENT_REGION = dict(head='Cockpit', centre_torso='Hull', centre_torso_rear='Hull', left_torso='LeftTorso',
                        left_torso_rear='LeftTorso', right_torso='RightTorso', right_torso_rear='RightTorso',
                        left_arm='LeftArm', right_arm='RightArm', left_leg='LeftLeg', right_leg='RightLeg')
HARDPOINT_TYPE = dict(Ballistic=0, Energy=1, Missile=2, AMS=4)

# Use the stock Dragon Slayer, each weapon once.
CONTROLS = ('control_joystick', 'control_throttle')      # the cockpit CDF's bound controls, each its own material slot

EXPECTED_STOCK = {('left_arm', '1009', 'vtr_left_arm_forearm_ppc_eh1'), ('right_arm', '1021', 'vtr_right_arm_forearm_gauss_bh1'),
                  ('right_torso', '1011', 'vtr_right_torso_laser_eh1'), ('right_torso', '1011', 'vtr_right_torso_laser_eh2'),
                  ('left_torso', '1031', 'vtr_left_torso_missile6_mh1')}


# --- axes -----------------------------------------------------------------------------------------------------

def to_chassis(p):
    """Client model metres (x right, y forward, z up) to chassis centimetres (X forward, Y right, Z up)."""
    p = np.asarray(p, dtype=np.float64)
    return np.stack([p[..., 1], p[..., 0], p[..., 2]], -1) * 100. + 0.   # + 0 turns -0.0 into 0.0


def chassis_to_gltf(c):
    """Chassis centimetres to glTF Y-up metres, the convention of Switchyard.glb."""
    c = np.asarray(c, dtype=np.float64)
    return np.stack([c[..., 0], c[..., 2], c[..., 1]], -1) * .01


def direction_to_chassis(v):
    v = np.asarray(v, dtype=np.float64)
    return np.stack([v[..., 1], v[..., 0], v[..., 2]], -1)


def direction_to_gltf(v):
    v = np.asarray(v, dtype=np.float64)
    return np.stack([v[..., 0], v[..., 2], v[..., 1]], -1)


def xml(data):
    return ET.fromstring(data.lstrip(b'\xef\xbb\xbf'))


def r3(values, digits=3):
    return [round(float(v), digits) + 0. for v in values]


def floats(text):
    return np.array([float(v) for v in text.split(',')])


# --- the stock fit --------------------------------------------------------------------------------------------

def stock_fit(victor, data):
    """The pieces of VTR-DS in its stock loadout, each once: the MDF's own pieces, less the blank covers over slots
    that carry a weapon, plus each weapon's model. Returns (pieces, weapons, removed blanks)."""
    mdf = xml(victor.read(MDF))
    loadout = xml(data.read(LOADOUT))
    kinds, aliases, names = {}, {}, {}
    for w in xml(data.read('Libs/Items/Weapons/Weapons.xml')).iter('Weapon'):
        stats = w.find('WeaponStats')
        # The October 2017 client lists some entries without stats; they never occupy a hardpoint.
        if stats is None: continue
        aliases[w.get('id')] = set(w.get('HardpointAliases', '').split(','))
        kinds[w.get('id')] = HARDPOINT_TYPE[stats.get('type')]
        names[w.get('id')] = w.get('name')
    hardpoints = {h.get('id'): [[(a.get('AName'), a.get('search')) for a in slot.findall('Attachment')] for slot in h.findall('WeaponSlot')]
                  for h in xml(victor.read(HARDPOINTS)).findall('Hardpoint')}

    pieces, mounted, covered = [], [], set()
    for comp in mdf.find('ComponentList'):
        name = comp.get('Name')
        slots = [(int(h.get('ID')), int(h.get('Type'))) for h in comp.findall('Hardpoint')]
        used = {hid: 0 for hid, _ in slots}
        stock = next((c for c in loadout.iter('component') if c.get('Name') == name), None)
        for weapon in (stock.findall('Weapon') if stock is not None else []):
            wid = weapon.get('ItemID')
            hid = next(h for h, t in slots if t == kinds[wid] and used[h] < len(hardpoints[str(h)]))
            options = hardpoints[str(hid)][used[hid]]
            piece = next(a for a, search in options if search in aliases[wid])
            mounted.append(dict(component=name, item_id=wid, weapon=names[wid], hardpoint=hid, slot=used[hid] + 1, piece=piece))
            covered.add((name, re.sub(r'h(\d+)$', r'b\1', piece.rsplit('_', 1)[1])))
            used[hid] += 1
        for att in comp.iter('Attachment'):
            if att.get('AName'):
                pieces.append(dict(name=att.get('AName'), component=name))
    removed = [p['name'] for p in pieces if 'blank' in p['name'] and (p['component'], p['name'].rsplit('_', 1)[1]) in covered]
    pieces = [p for p in pieces if p['name'] not in removed]
    for m in mounted:
        pieces.append(dict(name=m['piece'], component=m['component'], weapon=m['item_id']))
    found = {(m['component'], m['item_id'], m['piece']) for m in mounted}
    assert found == EXPECTED_STOCK, found ^ EXPECTED_STOCK
    assert len({p['name'] for p in pieces}) == len(pieces)
    return pieces, mounted, removed


# --- skeleton -------------------------------------------------------------------------------------------------

def semantic_bone(name, native):
    """The Switchyard rig joint that carries a piece. One rigid influence per piece, on the joint that moves the
    native bone the piece is attached to."""
    side = 'L' if '_left_' in name else 'R' if '_right_' in name else None
    s = name.replace('vtr_', '')
    if s == 'head_cockpit':
        return 'Cockpit'
    if s.startswith(('centre_torso_pelvis', 'left_leg_hip', 'right_leg_hip')):
        return 'Pelvis'
    if s.startswith('centre_torso'):
        return 'Torso'                       # the waist twist piece rides the native Spine, which turns with the torso
    if '_torso' in s:
        return 'Side_' + side                # side torsos, their rear plates and the guns they carry
    if '_clavicle' in s:
        return 'Torso'                       # permanent, not shed with the arm; the native clavicle turns with the torso
    if '_upperarm' in s:
        return 'UpperArm_' + side
    if '_arm_forearm' in s:
        return 'Forearm_' + side
    for part, joint in (('_thigh', 'Thigh_'), ('_knee', 'Thigh_'), ('_calf', 'Shin_'), ('_foot', 'Foot_'), ('_toe0', 'Foot_'), ('_talon1', 'Foot_')):
        if part in s:
            return joint + side              # the native Knee bone is a child of the Thigh
    raise KeyError(name)


# --- geometry -------------------------------------------------------------------------------------------------

def sub_material_names(mtl):
    root = ET.fromstring(mtl)
    subs = root.find('SubMaterials')
    return [m.get('Name') for m in (subs if subs is not None else [root])]


class Piece:
    """One CGA placed by its CDF attachment: an absolute bind-pose transform in client space."""

    def __init__(self, victor, attachments, entry, joint=None):
        a = attachments[entry['name']]
        self.name, self.component = entry['name'], entry['component']
        self.region = COMPONENT_REGION[self.component]
        self.native_bone = a.get('BoneName')
        self.joint = joint or semantic_bone(self.name, self.native_bone)
        self.material_file = re.sub(r'^.*(objects[\\/]mechs[\\/][^\\]*[\\/]body[\\/])', r'\1', a.get('Material', '')).lower().replace('\\', '/')
        self.rotation = cf.quaternion_matrix(*floats(a.get('Rotation')))
        self.position = floats(a.get('Position'))
        self.model = cf.Model(victor.read(a.get('Binding')))
        self.meshes = self.model.drawn()

    def to_world(self, p):
        return p @ self.rotation.T + self.position

    def placed(self, mesh):
        """The mesh's vertices and normals in chassis space: positions in cm, unit normals."""
        world = self.to_world(mesh['pos'] @ mesh['a'] + mesh['t'])
        normal = None
        if mesh['normal'] is not None:
            n = self.to_world_direction(mesh['normal'] @ mesh['a'])
            normal = direction_to_chassis(n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12))
        return to_chassis(world), normal

    def to_world_direction(self, v):
        return v @ self.rotation.T

    def helper(self, name):
        node = next(i for i, n in self.model.nodes.items() if n['name'] == name)
        a, t = self.model.node_matrix(node)
        origin = to_chassis(self.to_world(t))
        axes = [direction_to_chassis(self.to_world_direction(np.eye(3)[i] @ a)) for i in range(3)]
        return origin, [ax / np.linalg.norm(ax) for ax in axes]


def convex_hull(points):
    """Triangles of the convex hull of a few points (incremental, so always closed), wound outward. Returns (points, indices)."""
    pts = np.unique(np.round(np.asarray(points, dtype=np.float64), 2), axis=0)
    if np.linalg.matrix_rank(pts - pts.mean(0), tol=1e-3) < 3:
        spread = np.linalg.svd(pts - pts.mean(0))[2][-1]       # a flat piece gets half a millimetre of thickness
        pts = np.concatenate([pts + spread * .05, pts - spread * .05])
    eps = 1e-6
    a = 0
    b = int(np.argmax(np.linalg.norm(pts - pts[a], axis=1)))
    c = int(np.argmax(np.linalg.norm(np.cross(pts - pts[a], pts[b] - pts[a]), axis=1)))
    normal = np.cross(pts[b] - pts[a], pts[c] - pts[a])
    d = int(np.argmax(np.abs((pts - pts[a]) @ normal)))
    faces = [(a, b, c), (a, c, d), (a, d, b), (b, d, c)]
    centre = pts[[a, b, c, d]].mean(0)
    faces = [f if np.dot(np.cross(pts[f[1]] - pts[f[0]], pts[f[2]] - pts[f[0]]), centre - pts[f[0]]) < 0 else (f[0], f[2], f[1]) for f in faces]
    for k in range(len(pts)):
        if k in (a, b, c, d):
            continue
        visible = [f for f in faces if np.dot(np.cross(pts[f[1]] - pts[f[0]], pts[f[2]] - pts[f[0]]), pts[k] - pts[f[0]]) > eps]
        if not visible:
            continue
        edges = {e for f in visible for e in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0]))}
        faces = [f for f in faces if f not in visible] + [(e0, e1, k) for e0, e1 in edges if (e1, e0) not in edges]
    used = sorted({i for f in faces for i in f})
    remap = {old: new for new, old in enumerate(used)}
    return [[round(float(c), 2) for c in pts[i]] for i in used], [remap[i] for f in faces for i in f]


def doll_part(piece, points, glass):
    """The cockpit silhouette of one rigid piece: the hull of its extreme points along 26 directions."""
    corners = set()
    for direction in itertools.product((-1, 0, 1), repeat=3):
        if any(direction):
            corners.add(tuple(np.round(points[np.argmax(points @ np.array(direction, dtype=np.float64))], 2)))
    hull_points, indices = convex_hull(sorted(corners))
    return dict(bone=piece.joint, region=REGION[piece.region], glass=glass, points=hull_points, indices=indices)


# --- textures and materials -----------------------------------------------------------------------------------

class TextureIndex:
    def __init__(self, paks):
        self.files = {}
        for pak in paks:
            for low, name in pak.names.items():
                if low.endswith('.dds'):
                    self.files.setdefault(low, (pak, name))

    def find(self, path):
        key = re.sub(r'\.\w+$', '.dds', path.lower().replace('\\', '/'))
        return self.files.get(key)


def decode(texture):
    """The images a client DDS holds, as PNG-ready arrays: dict(kind -> PIL image). Normal maps (ATI2/BC5) carry only
    x and y; z is rebuilt. Colour and specular keep any alpha as a separate grey map."""
    pak, name = texture
    data = pak.zip.read(name)
    fourcc = data[84:88]
    image = Image.open(io.BytesIO(data))
    image.load()
    out = {}
    if fourcc == b'ATI2':
        rg = np.asarray(image.convert('RGB'), dtype=np.float64)[..., :2] / 255. * 2 - 1
        z = np.sqrt(np.clip(1 - (rg ** 2).sum(-1), 0, 1))
        out[''] = Image.fromarray(np.clip(np.dstack([rg, z]) * .5 + .5, 0, 1).__mul__(255).round().astype(np.uint8), 'RGB')
        return out, fourcc.decode()
    rgba = image.convert('RGBA')
    out[''] = rgba.convert('RGB')
    alpha = np.asarray(rgba)[..., 3]
    if alpha.min() != alpha.max():
        out['_alpha'] = Image.fromarray(alpha, 'L')
    return out, fourcc.decode() or 'uncompressed'


def convert_textures(index, wanted, folder):
    """Write each wanted texture (a client path) once. Returns client path -> dict(file, alpha, source, format, size)."""
    folder.mkdir(parents=True, exist_ok=True)
    done = {}
    for path in sorted(wanted):
        texture = index.find(path)
        if texture is None:
            done[path] = None
            continue
        stem = Path(path).stem.lower()
        images, fmt = decode(texture)
        record = dict(source=f'{Path(texture[0].zip.filename).name}:{texture[1]}', format=fmt, size=list(images[''].size))
        for suffix, image in images.items():
            file = f'Textures/{stem}{suffix}.png'
            image.save(folder / f'{stem}{suffix}.png', compress_level=3)
            record['file' if not suffix else 'alpha'] = file
        done[path] = record
    return done


def read_materials(mtl_bytes):
    """Sub-materials of a client .mtl: name, shader, colours, maps and the parameters the mech shader reads."""
    root = ET.fromstring(mtl_bytes.decode('utf8', 'replace'))
    subs = root.find('SubMaterials')
    out = []
    for m in (subs if subs is not None else [root]):
        params = m.find('PublicParams')
        out.append(dict(name=m.get('Name'), shader=m.get('Shader'), tint=[float(v) for v in m.get('Diffuse', '1,1,1').split(',')],
                        specular=[float(v) for v in m.get('Specular', '1,1,1').split(',')], shininess=float(m.get('Shininess', 0)),
                        opacity=float(m.get('Opacity', 1)), glow=float(m.get('GlowAmount', 0)), features=m.get('StringGenMask', ''),
                        maps={t.get('Map'): t.get('File') for t in m.iter('Texture')},
                        params={k: v for k, v in (params.attrib if params is not None else {}).items()}))
    return out


def srgb(value):
    return [round(((value >> s) & 255) / 255., 6) for s in (16, 8, 0)]


def material_record(entry, files):
    record = {k: v for k, v in entry.items() if k != 'maps'}
    record['maps'] = {}
    for kind, path in entry['maps'].items():
        converted = files.get(path)
        record['maps'][kind] = dict(client_path=path, **(converted or dict(file=None, note='not in the installed client')))
    for key in ('SkinColorPrimary', 'SkinColorSecondary', 'SkinColorTertiary'):
        if key in entry['params']:
            record.setdefault('skin_colors_linear', {})[key] = [float(v) for v in entry['params'][key].split(',')]
    return record


# --- main -----------------------------------------------------------------------------------------------------

def add_skin_mesh(slots, piece, mesh, pos, nrm, bone_index):
    flat = mesh['tri'].reshape(-1)
    for first, count, mat in mesh['subsets']:
        tri = flat[first:first + count].reshape(-1, 3)
        used, inverse = np.unique(tri, return_inverse=True)
        bucket = slots.setdefault(mat, dict(pos=[], nrm=[], uv=[], uv1=[], joint=[], tri=[], count=0))
        bucket['pos'].append(pos[used])
        bucket['nrm'].append(nrm[used])
        bucket['uv'].append(mesh['uv'][used])
        bucket['uv1'].append(np.tile([REGION[piece.region] / 7., .5], (len(used), 1)))
        bucket['joint'].append(np.full(len(used), bone_index))
        bucket['tri'].append(inverse.reshape(-1, 3) + bucket['count'])
        bucket['count'] += len(used)



def write_skin(output, joints, slots, slot_names, doll, mesh_name='SK_VictorDragonSlayer'):
    glb = Glb(GENERATOR)
    names = list(joints)
    primitives, materials, used_slots = [], [], sorted(slots)
    for mat in used_slots:
        b = slots[mat]
        count = len(np.concatenate(b['joint']))
        joint_ids = np.zeros((count, 4), dtype=np.int64)
        joint_ids[:, 0] = np.concatenate(b['joint'])
        weights = np.zeros((count, 4))
        weights[:, 0] = 1.
        primitives.append(glb.primitive(len(materials), chassis_to_gltf(np.concatenate(b['pos'])), direction_to_gltf(np.concatenate(b['nrm'])),
                                        np.concatenate(b['uv']), np.concatenate(b['tri']), np.concatenate(b['uv1']), joint_ids, weights))
        materials.append(dict(name=slot_names[mat], pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1], metallicFactor=.5, roughnessFactor=.5)))
    # Joint nodes: Switchyard.glb's structure, a Root rotated -90 degrees about X over Blender-axes translations.
    nodes = [dict(name=mesh_name.removeprefix('SK_'), children=[1, 2]),
             dict(name=mesh_name, mesh=0, skin=0, extras=dict(CockpitDoll=json.dumps(doll, separators=(',', ':'))))]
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
    inverse = []
    root_inverse = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], dtype=np.float64).T      # Rroot^-1; Rroot maps (x, y, z) to (x, z, -y)
    for n in names:
        p = chassis_to_gltf(joints[n][1])
        m = np.eye(4)
        m[:3, :3] = root_inverse
        m[:3, 3] = -root_inverse @ p
        inverse.append(m.T.reshape(-1))
    ibm = glb.accessor(np.array(inverse, dtype='<f4'), 'MAT4', 5126)
    skins = [dict(name='VictorDragonSlayer', inverseBindMatrices=ibm, joints=[joint_node[n] for n in names])]
    glb.save(output / (mesh_name + '.glb'), nodes, [dict(name=mesh_name, primitives=primitives)], materials, [0], skins, mesh_name)
    return used_slots



# Native weapon aliases and covers for the eight VTR-DS hardpoints. The second ballistic
# station uses the client's generic ballistic housing when it has no weapon-specific mesh.
LAB_PIECES = (
    (0, 'left_arm', 'Laser', 'vtr_left_arm_forearm_laser_eh1'),
    (0, 'left_arm', 'PPC', 'vtr_left_arm_forearm_ppc_eh1'),
    (1, 'right_arm', 'Gauss', 'vtr_right_arm_forearm_gauss_bh1'),
    (3, 'right_arm', 'Gauss', 'vtr_right_arm_forearm_ac5_bh2'),
    (4, 'left_torso', 'SRM', 'vtr_left_torso_missile6_mh1'),
    (7, 'left_torso', 'SRM', 'vtr_left_torso_missile6_mh2'),
    (6, 'right_torso', 'Laser', 'vtr_right_torso_laser_eh1'),
    (6, 'right_torso', 'PPC', 'vtr_right_torso_ppc_eh1'),
    (6, 'right_torso', 'Empty', 'vtr_right_torso_blank_eb1'),
    (8, 'right_torso', 'Laser', 'vtr_right_torso_laser_eh2'),
    (8, 'right_torso', 'PPC', 'vtr_right_torso_ppc_eh2'),
    (8, 'right_torso', 'Empty', 'vtr_right_torso_blank_eb2'),
    (11, 'right_torso', 'AMS', 'vtr_right_torso_ams_ah1'),
)


def write_mechlab_skin(output, victor, attachments, stock, base_joints, slot_names, doll):
    # The stock survey keeps its original pieces and triangle counts. The playable skin
    # shares their geometry, with an independent rigid joint for each swappable attachment.
    joints = dict(base_joints)
    variants = {name for _, _, _, name in LAB_PIECES}
    parts = [(piece, piece.joint) for piece in stock if piece.name not in variants]
    originals = {piece.name: piece for piece in stock}
    for mount, section, kind, name in LAB_PIECES:
        piece = originals.get(name) or Piece(victor, attachments, dict(name=name, component=section))
        bone = f'VTR_Lab{mount}_{kind}'
        position = joints[piece.joint][1]
        if kind != 'Empty':
            position = piece.helper('fire')[0]
        if kind == 'SRM':
            mouths = [piece.helper('fire' if i == 1 else f'fire{i}')[0] for i in range(1, 7)]
            position = np.mean(mouths, axis=0)
            if mount == 7:
                for i, tip in enumerate(mouths, 1):
                    joints[f'VTR_TubeB{i:02d}'] = (piece.joint, tip, name)
        joints[bone] = (piece.joint, position, name)
        parts.append((piece, bone))
    indices = {name: i for i, name in enumerate(joints)}
    slots = {}
    for piece, bone in parts:
        for mesh in piece.meshes:
            pos, nrm = piece.placed(mesh)
            add_skin_mesh(slots, piece, mesh, pos, nrm, indices[bone])
    destination = output / 'MechLab'
    destination.mkdir(exist_ok=True)
    write_skin(destination, joints, slots, slot_names, doll)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('game', type=Path, help='MWO Game folder')
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--skip-textures', action='store_true')
    options = parser.parse_args()
    game, output = options.game, options.output
    output.mkdir(parents=True, exist_ok=True)

    victor = cf.Pak(game / 'mechs/victor.pak')
    hero = cf.Pak(game / 'hero.pak')
    generic = cf.Pak(game / 'mechs/generic.pak')
    textures_pak = cf.Pak(game / 'Textures.pak')
    data = cf.Pak(game / 'GameData.pak')
    objects = cf.Pak(game / 'Objects.pak')
    jenner = cf.Pak(game / 'mechs/jenner.pak')

    cdf = xml(victor.read(CDF))
    attachments = {a.get('AName'): a for a in cdf.iter('Attachment')}
    skeleton = {b['name']: b for b in cf.bones(victor.read(CHR))}
    entries, mounted, removed = stock_fit(victor, data)
    pieces = [Piece(victor, attachments, e) for e in entries]
    by_name = {p.name: p for p in pieces}

    # --- materials named by the body material file ---
    body_mtl = victor.read('objects/mechs/victor/body/victor_body.mtl')
    slot_names = sub_material_names(body_mtl)
    for p in pieces:
        assert p.material_file.endswith('victor_body'), (p.name, p.material_file)
        names = p.model.sub_materials
        used = {s[2] for m in p.meshes for s in m['subsets']}
        assert max(used) < len(slot_names), (p.name, used)

    # --- joints, in parent-before-child order, as chassis centimetres ---
    def native(name):
        return to_chassis(skeleton[name]['world'][:, 3])

    def centre(piece_name):
        pts = np.concatenate([by_name[piece_name].placed(m)[0] for m in by_name[piece_name].meshes])
        return (pts.min(0) + pts.max(0)) / 2, pts.max(0)

    side = {}
    for s in 'LR':
        centre_xyz, top = centre('vtr_left_torso' if s == 'L' else 'vtr_right_torso')
        side[s] = (np.round(centre_xyz, 2), np.round(np.array([centre_xyz[0], centre_xyz[1], top[2]]), 2))
    joints = {}                          # name -> (parent, chassis cm, source note)

    def joint(name, parent, position, note):
        joints[name] = (parent, np.asarray(position, dtype=np.float64), note)

    joint('Root', None, (0, 0, 0), 'the CDF root datum, z = 0 on nominal ground')
    joint('Pelvis', 'Root', native('Bip01 Pelvis'), 'Bip01 Pelvis')
    joint('Torso', 'Pelvis', native('Bip01 Spine2'), 'Bip01 Spine2, the torso yaw joint')
    joint('Cockpit', 'Torso', native('COCKPIT'), 'COCKPIT')
    for s, label in (('L', 'left'), ('R', 'right')):
        joint('Side_' + s, 'Torso', side[s][0], f'centre of the {label} torso piece (no native bone; it carries the piece and its guns)')
        joint('Pod_' + s, 'Side_' + s, side[s][1], f'top centre of the {label} torso piece (no native bone; unused, never skinned)')
        joint('UpperArm_' + s, 'Torso', native(f'Bip01 {s} UpperArm'), f'Bip01 {s} UpperArm')
        joint('Forearm_' + s, 'UpperArm_' + s, native(f'Bip01 {s} Forearm'), f'Bip01 {s} Forearm')
        joint('Exhaust_' + s, 'Torso', native('jet1_m' if s == 'L' else 'jet2_m'), 'jet1_m' if s == 'L' else 'jet2_m')
        joint('Thigh_' + s, 'Pelvis', native(f'Bip01 {s} Thigh'), f'Bip01 {s} Thigh')
        joint('Shin_' + s, 'Thigh_' + s, native(f'Bip01 {s} Calf'), f'Bip01 {s} Calf')
        joint('Hock_' + s, 'Shin_' + s, native(f'Bip01 {s} Foot'), f'Bip01 {s} Foot: the native calf is one rigid link, so this joint sits on the ankle')
        joint('Foot_' + s, 'Hock_' + s, native(f'Bip01 {s} Foot'), f'Bip01 {s} Foot')

    # --- the first-person eye and the weapon tips ---
    cockpit_attachment = attachments['cockpit']
    mdf = xml(victor.read(MDF))
    view_offset = floats(mdf.find('Cockpit').get('ViewOffset'))
    cockpit_rotation = cf.quaternion_matrix(*floats(cockpit_attachment.get('Rotation')))
    cockpit_origin = floats(cockpit_attachment.get('Position'))
    assert np.abs(cockpit_origin - skeleton['COCKPIT']['world'][:, 3]).max() < 1e-4
    eye = to_chassis(cockpit_origin + cockpit_rotation @ view_offset)
    tips, helpers = {}, {}
    for key, piece_name, helper_names in (('VTR_PPC', 'vtr_left_arm_forearm_ppc_eh1', ['fire']), ('VTR_Gauss', 'vtr_right_arm_forearm_gauss_bh1', ['fire']),
                                          ('VTR_Pulse1', 'vtr_right_torso_laser_eh1', ['fire']), ('VTR_Pulse2', 'vtr_right_torso_laser_eh2', ['fire']),
                                          ('VTR_SRM', 'vtr_left_torso_missile6_mh1', ['fire'] + [f'fire{i}' for i in range(2, 7)])):
        found = [by_name[piece_name].helper(h) for h in helper_names]
        tips[key] = dict(piece=piece_name, helpers=helper_names, mouths=[[round(float(c), 3) for c in o] for o, _ in found])
        if key == 'VTR_SRM':
            tips[key]['position'] = [round(float(c), 3) for c in np.mean([o for o, _ in found], axis=0)]
        else:
            tips[key]['position'] = tips[key]['mouths'][0]
        tips[key]['axes'] = [[round(float(c), 5) for c in ax] for ax in found[0][1]]
    joint('VTR_Eye', 'Cockpit', eye, 'COCKPIT attachment + the MDF view offset (0, -0.08, 0) m')
    joint('VTR_PPC', 'Forearm_L', tips['VTR_PPC']['position'], 'fire helper of vtr_left_arm_forearm_ppc_eh1')
    joint('VTR_Gauss', 'Forearm_R', tips['VTR_Gauss']['position'], 'fire helper of vtr_right_arm_forearm_gauss_bh1')
    joint('VTR_SRM', 'Side_L', tips['VTR_SRM']['position'], 'centroid of the six fire helpers of vtr_left_torso_missile6_mh1')
    joint('VTR_Pulse1', 'Side_R', tips['VTR_Pulse1']['position'], 'fire helper of vtr_right_torso_laser_eh1')
    joint('VTR_Pulse2', 'Side_R', tips['VTR_Pulse2']['position'], 'fire helper of vtr_right_torso_laser_eh2')
    for i, mouth in enumerate(tips['VTR_SRM']['mouths'], 1):
        joint(f'VTR_Tube{i:02d}', 'Side_L', mouth, f'fire{i if i > 1 else ""} helper of vtr_left_torso_missile6_mh1')
    names = list(joints)
    index = {n: i for i, n in enumerate(names)}

    # --- exterior mesh ---
    slots = {}
    doll, report_pieces = [], []
    bounds_all = []
    owner = {}                           # a placed triangle (to 0.1 mm) to the piece that owns it, to prove no piece repeats another
    for piece in pieces:
        lo, hi = np.full(3, np.inf), np.full(3, -np.inf)
        keys = []
        for mesh in piece.meshes:
            pos, _ = piece.placed(mesh)
            rounded = np.rint(pos * 100).astype(np.int64)
            keys += [tuple(sorted(map(tuple, rounded[t]))) for t in mesh['tri']]
        repeats = len(keys) - len(set(keys))
        for k in set(keys):
            assert owner.setdefault(k, piece.name) == piece.name, f'{piece.name} repeats a triangle of {owner[k]}'
        for mesh in piece.meshes:
            pos, nrm = piece.placed(mesh)
            lo, hi = np.minimum(lo, pos.min(0)), np.maximum(hi, pos.max(0))
            add_skin_mesh(slots, piece, mesh, pos, nrm, index[piece.joint])
        all_points = np.concatenate([piece.placed(m)[0] for m in piece.meshes])
        glass = any(s[2] == 3 for m in piece.meshes for s in m['subsets'])
        doll.append(doll_part(piece, all_points, glass))
        bounds_all.append((lo, hi))
        report_pieces.append(dict(name=piece.name, component=piece.component, region=piece.region, native_bone=piece.native_bone,
                                  joint=piece.joint, repeated_triangles=repeats, triangles=int(sum(len(m['tri']) for m in piece.meshes)), vertices=int(sum(len(m['pos']) for m in piece.meshes)),
                                  bounds_cm=[[round(float(c), 2) for c in lo], [round(float(c), 2) for c in hi]]))
    used_slots = write_skin(output, joints, slots, slot_names, doll)
    write_mechlab_skin(output, victor, attachments, pieces, joints, slot_names, doll)

    # --- cockpit interior ---
    cockpit_model = cf.Model(victor.read('objects/mechs/victor/cockpit_standard/victor_a_cockpit_standard.cga'))
    cockpit_mtl = victor.read('objects/mechs/victor/cockpit_standard/victor_a_cockpit_standard.mtl')
    cockpit_slots = sub_material_names(cockpit_mtl)
    assert cockpit_slots == cockpit_model.sub_materials, (cockpit_slots, cockpit_model.sub_materials)
    cg = Glb(GENERATOR)
    buckets = {}
    cockpit_bounds = [np.full(3, np.inf), np.full(3, -np.inf)]
    for mesh in cockpit_model.drawn():
        world = (mesh['pos'] @ mesh['a'] + mesh['t']) @ cockpit_rotation.T + cockpit_origin
        n = (mesh['normal'] @ mesh['a']) @ cockpit_rotation.T
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        pos = to_chassis(world)
        cockpit_bounds = [np.minimum(cockpit_bounds[0], pos.min(0)), np.maximum(cockpit_bounds[1], pos.max(0))]
        flat = mesh['tri'].reshape(-1)
        for first, count, mat in mesh['subsets']:
            tri = flat[first:first + count].reshape(-1, 3)
            used, inv = np.unique(tri, return_inverse=True)
            b = buckets.setdefault(mat, dict(pos=[], nrm=[], uv=[], tri=[], count=0))
            b['pos'].append(pos[used]); b['nrm'].append(direction_to_chassis(n[used])); b['uv'].append(mesh['uv'][used])
            b['tri'].append(inv.reshape(-1, 3) + b['count']); b['count'] += len(used)
    cockpit_prims, cockpit_materials = [], []
    for mat in sorted(buckets):
        b = buckets[mat]
        cockpit_prims.append(cg.primitive(len(cockpit_materials), chassis_to_gltf(np.concatenate(b['pos'])), direction_to_gltf(np.concatenate(b['nrm'])),
                                          np.concatenate(b['uv']), np.concatenate(b['tri'])))
        cockpit_materials.append(dict(name=cockpit_slots[mat], pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1], metallicFactor=.5, roughnessFactor=.5)))
    shell_triangles = sum(len(np.concatenate(b['tri'])) for b in buckets.values())

    # The controls: the cockpit CDF binds each CGF to a pilot.chr bone, and an attachment's position and rotation are that
    # bone's absolute bind pose, in the same pilot-model space the shell is in. They take the mech's COCKPIT attachment too.
    pilot_cdf = xml(victor.read('objects/mechs/victor/cockpit_standard/victor_a_cockpit_standard.cdf'))
    pilot_bones = {b['name']: b for b in cf.bones(objects.read('objects/characters/pilot/pilot.chr'))}
    control_records, control_slots, control_materials = {}, {}, {}
    for att in pilot_cdf.iter('Attachment'):
        if att.get('AName') not in CONTROLS:
            continue
        name = att.get('AName')
        rotation, position = cf.quaternion_matrix(*floats(att.get('Rotation'))), floats(att.get('Position'))
        bone = pilot_bones[att.get('BoneName')]['world']
        assert np.abs(position - bone[:, 3]).max() < 1e-4 and np.abs(rotation - bone[:, :3]).max() < 1e-4, name
        model = cf.Model(objects.read(att.get('Binding')))
        override = att.get('Material').lower().replace('\\', '/') + '.mtl'
        override_mtl = jenner.read(override)
        override_names = sub_material_names(override_mtl)
        lo, hi = np.full(3, np.inf), np.full(3, -np.inf)
        bucket = dict(pos=[], nrm=[], uv=[], tri=[], count=0)
        used_materials = set()
        for mesh in model.drawn():
            local = mesh['pos'] @ mesh['a'] + mesh['t']
            world = (local @ rotation.T + position) @ cockpit_rotation.T + cockpit_origin
            n = ((mesh['normal'] @ mesh['a']) @ rotation.T) @ cockpit_rotation.T
            n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
            pos = to_chassis(world)
            lo, hi = np.minimum(lo, pos.min(0)), np.maximum(hi, pos.max(0))
            flat = mesh['tri'].reshape(-1)
            for first, count, mat in mesh['subsets']:
                assert override_names[mat] == model.sub_materials[mat], (name, mat)
                used_materials.add(mat)
                tri = flat[first:first + count].reshape(-1, 3)
                used, inv = np.unique(tri, return_inverse=True)
                bucket['pos'].append(pos[used]); bucket['nrm'].append(direction_to_chassis(n[used])); bucket['uv'].append(mesh['uv'][used])
                bucket['tri'].append(inv.reshape(-1, 3) + bucket['count']); bucket['count'] += len(used)
        assert len(used_materials) == 1, (name, used_materials)
        (mat,) = used_materials
        cockpit_bounds = [np.minimum(cockpit_bounds[0], lo), np.maximum(cockpit_bounds[1], hi)]
        cockpit_prims.append(cg.primitive(len(cockpit_materials), chassis_to_gltf(np.concatenate(bucket['pos'])), direction_to_gltf(np.concatenate(bucket['nrm'])),
                                          np.concatenate(bucket['uv']), np.concatenate(bucket['tri'])))
        cockpit_materials.append(dict(name=name, pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1], metallicFactor=.5, roughnessFactor=.5)))
        control_slots[name] = dict(client_sub_material=override_names[mat], sub_material_index=mat, override_material=att.get('Material'),
                                   mtl_entry=read_materials(override_mtl)[mat])
        control_records[name] = dict(binding=att.get('Binding'), bone=att.get('BoneName'), position_m=[float(v) for v in position],
                                     rotation_wxyz=[float(v) for v in floats(att.get('Rotation'))], primitive=len(cockpit_prims) - 1,
                                     vertices=int(bucket['count']), triangles=int(len(np.concatenate(bucket['tri']))), material=name,
                                     bounds_cm=[r3(lo, 2), r3(hi, 2)])
    assert set(control_records) == set(CONTROLS)
    cg.save(output / 'SM_DragonSlayerCockpit.glb', [dict(name='SM_DragonSlayerCockpit', mesh=0)], [dict(name='SM_DragonSlayerCockpit', primitives=cockpit_prims)],
            cockpit_materials, [0], None, 'DragonSlayerCockpit')

    # --- materials and textures ---
    hero_mtl = hero.read('objects/mechs/skins/hero_a/victor_hero_a.mtl')
    skins_materials = dict(stock=read_materials(body_mtl), hero_a=read_materials(hero_mtl))
    cockpit_materials_src = read_materials(cockpit_mtl)
    wanted = set()
    for group in list(skins_materials.values()) + [cockpit_materials_src] + [[c['mtl_entry']] for c in control_slots.values()]:
        for m in group:
            wanted.update(m['maps'].values())
    index_tex = TextureIndex([victor, hero, generic, textures_pak])
    files = {} if options.skip_textures else convert_textures(index_tex, wanted, output / 'Textures')
    paint = next(r for r in re.findall(r'<PaintStats [^>]*/>', data.read('Libs/Items/PaintStats.xml').decode('utf-8-sig', 'replace'))
                 if f'MechIDs="{MECH_ID}"' in r and 'PermanentID="5000"' in r)
    paint = dict(re.findall(r'(\w+)="([^"]*)"', paint))
    document = dict(
        about='Keyed by the client material slot names, which are also the GLB material names. Texture files are relative to this '
              'folder; *_alpha files hold a map\'s alpha where it has one (specular alpha is gloss). Normal maps are the client\'s '
              'ATI2 x/y with z rebuilt, y as the client stores it. skin_colors_linear are the mech shader\'s skin colour parameters.',
        skins=dict(stock=dict(mtl='objects/mechs/victor/body/victor_body.mtl', slots={m['name']: material_record(m, files) for m in skins_materials['stock']}),
                   hero_a=dict(mtl=paint['MTL'] + '.mtl', paint_stats=dict(permanent_id=paint['PermanentID'], mech_id=paint['MechIDs'],
                       primary_srgb=srgb(int(paint['p'], 16)), secondary_srgb=srgb(int(paint['s'], 16)), tertiary_srgb=srgb(int(paint['t'], 16))),
                       slots={m['name']: material_record(m, files) for m in skins_materials['hero_a']})),
        cockpit=dict(mtl='objects/mechs/victor/cockpit_standard/victor_a_cockpit_standard.mtl',
                     slots={**{m['name']: material_record(m, files) for m in cockpit_materials_src},
                            **{name: dict(material_record(c['mtl_entry'], files), client_sub_material=c['client_sub_material'], override_material=c['override_material'])
                               for name, c in control_slots.items()}}),
        exterior_slot_order=[slot_names[m] for m in used_slots], cockpit_slot_order=[cockpit_slots[m] for m in sorted(buckets)] + list(CONTROLS))
    (output / 'Materials.json').write_text(json.dumps(document, indent=1))

    # --- metadata ---
    lo = np.min([b[0] for b in bounds_all], axis=0)
    hi = np.max([b[1] for b in bounds_all], axis=0)
    build = (game.parent / 'build_info.xml')
    meta = dict(
        variant='VTR-DS', mech_id=int(MECH_ID), client_build=ET.parse(build).findtext('BuildVersion') if build.exists() else None,
        victor_pak_sha256=hashlib.sha256((game / 'mechs/victor.pak').read_bytes()).hexdigest(),
        frame=dict(units='centimetres', axes='+X forward, +Y right, +Z up', datum='the CDF root: origin between the feet, z = 0 on nominal ground; nothing recentred',
                   from_client='chassis = (y, x, z) * 100 of the client model space (+x right, +y forward, +z up, metres)',
                   glb='glTF Y-up metres: (X, Z, Y) / 100, Switchyard.glb\'s convention; winding and normals unchanged'),
        eye=dict(position_cm=r3(eye), cockpit_bone_cm=r3(to_chassis(cockpit_origin)),
                 view_offset_m=[float(v) for v in view_offset], cockpit_rotation_wxyz=[float(v) for v in floats(cockpit_attachment.get('Rotation'))]),
        stock=[dict(m, tip=next((k for k, v in tips.items() if v['piece'] == m['piece']), None)) for m in mounted],
        removed_blank_pieces=removed, tips=tips,
        joints={n: dict(parent=joints[n][0], position_cm=r3(joints[n][1]), source=joints[n][2]) for n in names},
        bounds_cm=dict(exterior=[[round(float(c), 2) for c in lo], [round(float(c), 2) for c in hi]],
                       cockpit=[[round(float(c), 2) for c in cockpit_bounds[0]], [round(float(c), 2) for c in cockpit_bounds[1]]]),
        regions=REGION, pieces=report_pieces,
        materials=dict(exterior=[slot_names[m] for m in used_slots], cockpit=[cockpit_slots[m] for m in sorted(buckets)] + list(CONTROLS)),
        controls=control_records,
        triangles=dict(exterior=int(sum(len(np.concatenate(slots[m]['tri'])) for m in slots)), cockpit_shell=int(shell_triangles),
                       cockpit_controls=int(sum(c['triangles'] for c in control_records.values())),
                       cockpit=int(shell_triangles + sum(c['triangles'] for c in control_records.values()))))
    (output / 'DragonSlayer.json').write_text(json.dumps(meta, indent=1))
    print(f"Wrote {len(pieces)} pieces, {len(names)} joints, {meta['triangles']['exterior']:,} exterior and {meta['triangles']['cockpit']:,} cockpit triangles to {output}")
    print('exterior bounds cm', meta['bounds_cm']['exterior'])
    print('eye', meta['eye']['position_cm'])
    for k, v in tips.items():
        print(k, v['position'])


if __name__ == '__main__':
    main()
