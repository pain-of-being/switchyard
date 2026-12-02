#!/usr/bin/env python3
"""Bake Canyon roster collision and firing stations (wire CNYGEO01) from the shipping client 1.4.343.0 exports.

    python3 tools/mech-ai/bake_canyon_geometry.py [--out Saved/CanyonAI2017/canyon_geometry.bin] [--game GAME]

One model per exact `Fit.Chassis().Id` of the curated roster. Sources, in the order the game prefers them:
  TimberWolf  Saved/TimberWolf/Latest (Hitboxes.json body+attached collision, TimberWolf.json fitted housings),
              TimberWolfMounts.h (port centroids), ChassisModel.h (eye, torso pivot)
  VTR-DS      Saved/DragonSlayer/Source (Steam 1.4.343.0 victor.pak), VictorStockWeaponSeats.inl, RangeDragonSlayer.h
  LCT-1E      Saved/StockPort-1.4.343.0/Locust
  STK/CN9/CPLT/TBT  re-exported from --game into --donors (default Saved/CanyonAI2017/donors) by --export-legacy
  the rest    Saved/RosterBatch-1.4.343.0/<asset> (asset from RosterFactoryCatalog.inl)
A donor is accepted only when its report says client 1.4.343.0 and its recorded pak SHA-256 equals the pak in --game.
The C++ facts (curated chassis, stock stations, weapon items, Timber Wolf pod ports) come from canyon_geometry_roster.cpp.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))

CLIENT = '1.4.343.0'
MAGIC = b'CNYGEO01'
DEFAULT_GAME = Path(os.environ.get('MWO_GAME', ROOT.parents[1] / 'Downloads/MWO-1.4.343.0-Mech-Reference/Game'))
STEAM_GAME = Path(os.environ.get('ProgramFiles(x86)', '/mnt/c/Program Files (x86)')) / 'Steam/steamapps/common/MechWarrior Online/Game'
LEGACY = {'STK-3F': 'Stalker', 'CN9-A': 'Centurion', 'CPLT-C1': 'Catapult', 'TBT-5N': 'Trebuchet'}
LEFT_REGIONS, TORSO_REGIONS = {2, 6}, {6, 7}
SHOULDER_PORTS = {9, 13, 14, 15}          # TimberWolf::OnShoulder
FIXED_BONES = re.compile(r'^(Root|Pelvis|(Thigh|Shin|Foot|Hock)_[LR])$')
KIND_ITEMS = {'AMS': None, 'LRM': 'LRM20', 'MG': 'MachineGun', 'Gauss': 'GaussRifle', 'UAC10': 'UltraAutoCannon10', 'Laser': None}

_sha_cache = {}


def sha256_file(path):
    path = Path(path)
    if path not in _sha_cache:
        digest = hashlib.sha256()
        with path.open('rb') as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b''):
                digest.update(chunk)
        _sha_cache[path] = digest.hexdigest()
    return _sha_cache[path]


def pose_of(bone):
    return 0 if FIXED_BONES.match(bone) else 1


# ------------------------------------------------------------------------------------------------ model records
class Model:
    def __init__(self, key, pivot, eye, targets, provenance):
        if len(targets) != 8:
            raise ValueError(f'{key}: expected eight region targets')
        self.key, self.pivot, self.eye, self.targets, self.provenance = key, tuple(pivot), tuple(eye), [tuple(t) for t in targets], provenance
        self.pieces, self.stations = [], []

    def piece(self, bone, region, facing, triangles, conditions=(), pose=None):
        if not triangles:
            return
        self.pieces.append(dict(bone=bone, pose=pose_of(bone) if pose is None else pose, region=region,
                                facing=facing, conditions=list(conditions), triangles=triangles))

    def station(self, mount, tip, tubes=(), conditions=(), pose=1):
        self.stations.append(dict(mount=mount, pose=pose, conditions=list(conditions), tip=tuple(tip), tubes=[tuple(t) for t in tubes]))


def triangles_of(vertices, indices):
    return [tuple(c for i in indices[k:k + 3] for c in vertices[i]) for k in range(0, len(indices) - len(indices) % 3, 3)]


def pieces_from_hits(model, hits, conditions_for_bone):
    for item in hits['pieces']:
        bone = item['bone']
        model.piece(bone, int(item['region']), 2 if item.get('rear') else 1, triangles_of(item['vertices'], item['indices']),
                    conditions_for_bone(bone))


# ------------------------------------------------------------------------------------------------ wire format
def write_model(out, model):
    def u8(v): out.write(struct.pack('<B', v))
    def u16(v): out.write(struct.pack('<H', v))
    def u32(v): out.write(struct.pack('<I', v))
    def text(s): data = s.encode('utf-8'); u32(len(data)); out.write(data)
    def vec(v): out.write(struct.pack('<3f', *v))
    def conditions(conds):
        u8(len(conds))
        for op, index, values in conds:
            u8(op); u8(index); u16(len(values)); out.write(struct.pack(f'<{len(values)}i', *values))
    text(model.key); vec(model.pivot); vec(model.eye)
    for t in model.targets: vec(t)
    u32(len(model.pieces))
    for p in model.pieces:
        text(p['bone']); u8(p['pose']); u8(p['region']); u8(p['facing']); conditions(p['conditions'])
        u32(len(p['triangles']))
        for tri in p['triangles']: out.write(struct.pack('<9f', *tri))
    u32(len(model.stations))
    for s in model.stations:
        u16(s['mount']); u8(s['pose']); conditions(s['conditions']); vec(s['tip'])
        u32(len(s['tubes']))
        for t in s['tubes']: vec(t)


# ------------------------------------------------------------------------------------------------ donor validation
class DonorError(Exception):
    pass


class MissingExport(DonorError):
    """A future chassis can still run on generic collision until its donor is available."""


def validate_report(report, pak_root, name):
    if report.get('client_build') != CLIENT:
        raise DonorError(f'{name}: report is client {report.get("client_build")}, not {CLIENT}')
    pak = pak_root / report['pak']
    if not pak.is_file():
        raise DonorError(f'{name}: {pak} is missing')
    if sha256_file(pak) != report['pak_sha256']:
        raise DonorError(f'{name}: {report["pak"]} SHA-256 differs from the export ({report["pak_sha256"][:12]})')


def load_json(path):
    try:
        return json.loads(Path(path).read_text())
    except FileNotFoundError as error:
        raise MissingExport(str(error)) from error
    except (OSError, ValueError) as error:
        raise DonorError(f'{path}: {error}')


# ------------------------------------------------------------------------------------------------ report-directory donors
def stock_gun_values(build, mount):
    for station in build['stations']:
        if station['mount'] == mount:
            return [-1, station['item'], *[b for b in station['beams'] if b]]
    return [-1]


def bake_report_dir(build, directory, game):
    directory = Path(directory)
    report_file = next((p for p in directory.glob('*.json') if p.name not in ('Hits.json', 'Materials.json', 'Slots.json')), None)
    if report_file is None or not (directory / 'Hits.json').is_file():
        raise MissingExport(f'{directory}: no report/Hits.json')
    report, hits = load_json(report_file), load_json(directory / 'Hits.json')
    validate_report(report, game, build['chassis'])
    model = Model(build['chassis'], report['joints']['Torso']['position_cm'], report['eye']['port_eye_cm'], hits['targets'],
                  dict(source=str(report_file), client=CLIENT, pak=report['pak'], pak_sha256=report['pak_sha256']))

    def conditions(bone):
        match = re.fullmatch(r'Port_(\d+)_(Gun|Cover)', bone)
        if not match:
            return []
        mount = int(match.group(1))
        return [(0, mount, stock_gun_values(build, mount) if match.group(2) == 'Gun' else [0])]
    pieces_from_hits(model, hits, conditions)
    for key, port in sorted(report['ports'].items(), key=lambda kv: int(kv[0])):
        model.station(int(key), port['position_cm'], port.get('tubes') or [])
    return model


# ------------------------------------------------------------------------------------------------ Victor Dragon Slayer
def glb_nodes(path):
    data = Path(path).read_bytes()
    (length,) = struct.unpack_from('<I', data, 12)
    return json.loads(data[20:20 + length])['nodes']


def node_world(nodes, parents, index):
    def local(n):
        x, y, z, w = n.get('rotation', [0, 0, 0, 1])
        r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
             [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
             [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        sc, t = n.get('scale', [1, 1, 1]), n.get('translation', [0, 0, 0])
        return [[r[i][j] * sc[j] for j in range(3)] + [t[i]] for i in range(3)] + [[0, 0, 0, 1]]
    def mul(a, b): return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]
    m = local(nodes[index])
    while index in parents:
        index = parents[index]
        m = mul(local(nodes[index]), m)
    return m


def victor_lab_sockets(skin):
    """VTR_Lab<mount>_<kind> and tube joints of the native skin, in chassis cm (glTF Y-up metres -> (x, z, y) * 100)."""
    nodes = glb_nodes(skin)
    parents = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
    out = {}
    for i, n in enumerate(nodes):
        name = n.get('name', '')
        if name.startswith('VTR_Lab') or re.fullmatch(r'VTR_Tube[B]?\d+', name):
            w = node_world(nodes, parents, i)
            out[name] = (w[0][3] * 100., w[2][3] * 100., w[1][3] * 100.)
    return out


def pulse_library():
    """(Timber Wolf housings keyed (port, left), Victor housings keyed mount) from the installed large-pulse Unreal assets."""
    try:
        from canyon_fitted_mesh import pulse_housings
    except ImportError:
        return {}, {}
    return pulse_housings(ROOT)


PULSE_ITEMS = [1010, 1216]


def bake_victor(build, game_victor, facts):
    base = ROOT / 'Saved/DragonSlayer/Source'
    report, hits = load_json(base / 'DragonSlayer.json'), load_json(base / 'Hitboxes.json')
    if report.get('client_build') != CLIENT:
        raise DonorError(f'VTR-DS: report is client {report.get("client_build")}')
    pak = game_victor / 'mechs/victor.pak'
    if not pak.is_file() or sha256_file(pak) != report['victor_pak_sha256']:
        raise DonorError(f'VTR-DS: {pak} does not match the Dragon Slayer export ({report["victor_pak_sha256"][:12]})')
    model = Model('VTR-DS', report['joints']['Torso']['position_cm'], report['eye']['position_cm'], hits['targets'],
                  dict(source=str(base), client=CLIENT, pak='mechs/victor.pak', pak_sha256=report['victor_pak_sha256']))
    pieces_from_hits(model, hits, lambda bone: [])
    # Stations match in file order, first match wins: replacement weapons seated by item come before the positional defaults.
    inl = (ROOT / 'Source/MechPrototype/VictorStockWeaponSeats.inl').read_text()
    for mount, item, _mesh, _bone, x, y, z in re.findall(r'\{(\d+), (\d+), TEXT\("(\w+)"\), TEXT\("(\w+)"\), FVector\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)', inl):
        model.station(int(mount), (float(x), float(y), float(z)), [], [(0, int(mount), [int(item)])])
    header = (ROOT / 'Source/MechPrototype/RangeDragonSlayer.h').read_text()
    block = header.split('AutoCannon5Stations[] = {', 1)[1].split('};', 1)[0]
    for mount, x, y, z in re.findall(r'\{(\d+), (?:true|false), TEXT\("\w+"\), \{([-\d.]+), ([-\d.]+), ([-\d.]+)\}\}', block):
        model.station(int(mount), (float(x), float(y), float(z)), [], [(0, int(mount), [1019])])
    _, victor_pulses = pulse_library()
    for mount, region in ((0, 2), (6, 7), (8, 7)):       # fitted layout: mount 0 left arm, 6 and 8 right torso
        housing = victor_pulses.get(mount)
        if housing:
            conds = [(0, mount, PULSE_ITEMS)]
            model.piece('fit:' + housing['name'], region, 0, [tuple(t) for t in housing['triangles']], conds, pose=1)
            model.stations.insert(0, dict(mount=mount, pose=1, conditions=conds, tip=tuple(housing['tip']), tubes=[]))
    # Fitted parts outside the stock five: the skin's own VTR_Lab<mount>_<kind> joints (RangeDragonSlayer.h FittedMuzzle), chosen by
    # PartKind(): AMS, PPC, Gauss (any other ballistic), SRM (any other missile) and Laser (any other energy weapon).
    weapons = facts['weapons']
    classes = {'AMS': [-1],
               'PPC': [w['item'] for w in weapons if w['ppc']],
               'Gauss': [w['item'] for w in weapons if w['kind'] == 1],
               'SRM': [w['item'] for w in weapons if w['kind'] == 2],
               'Laser': [w['item'] for w in weapons if w['kind'] == 0 and not w['ppc'] and w['item'] not in (1010, 1216)]}
    sockets = victor_lab_sockets(base / 'MechLab/SK_VictorDragonSlayer.glb')
    tube_sets = {'VTR_Lab4_SRM': sorted(k for k in sockets if re.fullmatch(r'VTR_Tube\d+', k)),
                 'VTR_Lab7_SRM': sorted(k for k in sockets if re.fullmatch(r'VTR_TubeB\d+', k))}
    for name, tip in sorted(sockets.items(), key=lambda kv: int(re.findall(r'\d+', kv[0])[0]) if 'Lab' in kv[0] else -1):
        match = re.fullmatch(r'VTR_Lab(\d+)_(\w+)', name)
        if not match or match.group(2) not in classes:
            continue
        mount = int(match.group(1))
        model.station(mount, tip, [sockets[t] for t in tube_sets.get(name, [])], [(0, mount, classes[match.group(2)])])
    muzzle = {0: 'VTR_PPC', 1: 'VTR_Gauss', 4: 'VTR_SRM', 6: 'VTR_Pulse1', 8: 'VTR_Pulse2'}  # RangeDragonSlayer.h Muzzle()
    for mount, tip in muzzle.items():
        data = report['tips'][tip]
        model.station(mount, data['position'], data['mouths'] if len(data['mouths']) > 1 else [])
    return model


# ------------------------------------------------------------------------------------------------ Timber Wolf (Latest)
def parse_header_vec(path, name):
    match = re.search(name + r'\s*=\s*\{\s*([-\d.]+)f?,\s*([-\d.]+)f?,\s*([-\d.]+)f?\s*\}', Path(path).read_text())
    return tuple(float(v) for v in match.groups())


def port_exits():
    text = (ROOT / 'Source/MechPrototype/TimberWolfMounts.h').read_text()
    body = text.split('PortDefinitions = {{', 1)[1].split('}};', 1)[0]
    rows = re.findall(r'\{"[^"]*",\s*\{([^}]*)\},\s*\{([^}]*)\},\s*\d+\}', body)
    out = []
    for left, right in rows:
        def cm(group):
            v = [float(s.strip().rstrip('f')) for s in group.split(',') if s.strip()] or [0., 0., 0.]
            return (100. * v[1], 100. * v[0], 100. * v[2])      # metres (right, forward, up) -> chassis cm (forward, right, up)
        out.append((cm(left), cm(right)))
    return out


def exporter_python():
    if all(importlib.util.find_spec(name) for name in ('numpy', 'PIL')):
        return [sys.executable]
    uv = shutil.which('uv')
    if not uv:
        raise DonorError('the client exporter needs numpy and Pillow in the active Python environment')
    return [uv, 'run', '--python', '3.11', '--with', 'numpy', '--with', 'pillow', 'python']


def verify_timberwolf_collision(game, hits):
    """TimberWolf.json records no pak hash, so the saved collision is re-extracted from the client pak and compared."""
    script = (
        "import hashlib,json,sys;from pathlib import Path\n"
        "import importlib.util\n"
        f"spec=importlib.util.spec_from_file_location('h',{str(ROOT / 'ArtSource/Chassis/TimberWolf/hitboxes.py')!r});h=importlib.util.module_from_spec(spec);spec.loader.exec_module(h)\n"
        f"sys.path.insert(0,{str(ROOT / 'ArtSource/Chassis/TimberWolf')!r})\n"
        "from convert import joint_for\n"
        f"d=h.extract(Path({str(game)!r}),joint_for)\n"
        "print(hashlib.sha256(json.dumps([[p['bone'],p['region'],p['rear'],p['vertices'],p['indices']] for p in d['pieces']]).encode()).hexdigest())\n")
    result = subprocess.run([*exporter_python(), '-c', script],
                            cwd=ROOT, capture_output=True, text=True)
    if result.returncode:
        raise DonorError('TimberWolf: could not re-extract collision from the client pak: ' + result.stderr.strip().splitlines()[-1])
    saved = hashlib.sha256(json.dumps([[p['bone'], p['region'], p['rear'], p['vertices'], p['indices']] for p in hits['pieces']]).encode()).hexdigest()
    if result.stdout.strip() != saved:
        raise DonorError('TimberWolf: saved Hitboxes.json differs from the collision extracted from this client pak')


def bake_timberwolf(build, facts, game):
    from canyon_fitted_mesh import mesh_triangles
    base = ROOT / 'Saved/TimberWolf/Latest/Source'
    report, hits = load_json(base / 'TimberWolf.json'), load_json(base / 'Hitboxes.json')
    if report.get('build') != 'latest':
        raise DonorError(f'TimberWolf: {base} is not the Latest build')
    pak = game / 'mechs/timberwolf.pak'
    if not pak.is_file():
        raise DonorError(f'TimberWolf: {pak} is missing')
    verify_timberwolf_collision(game, hits)
    chassis_h = ROOT / 'Source/MechPrototype/ChassisModel.h'
    model = Model('TimberWolf', parse_header_vec(chassis_h, 'TorsoYawPivot'), parse_header_vec(chassis_h, 'CockpitEye'), hits['targets'],
                  dict(source=str(base), client=CLIENT, pak='mechs/timberwolf.pak', pak_sha256=sha256_file(pak)))
    pods = facts['pods']
    by_mount = {}           # (region, mount) -> {preset: port}
    for entry in pods:
        by_mount.setdefault((entry['region'], entry['mount']), {})[entry['preset']] = entry['port']
    arm_mounts = {side: sorted(m for (r, m) in by_mount if r == region) for side, region in (('L', 2), ('R', 3))}
    shoulder_groups = {}    # side -> {tuple(shoulder mounts): [presets]}
    for side, region in (('L', 6), ('R', 7)):
        groups = {}
        for preset in sorted({p['preset'] for p in pods if p['region'] == region}):
            mounts = tuple(sorted(p['mount'] for p in pods if p['region'] == region and p['preset'] == preset and p['port'] in SHOULDER_PORTS))
            groups.setdefault(mounts, []).append(preset)
        shoulder_groups[side] = (region, groups)

    blanks = {}
    for item in hits['pieces']:
        bone = item['bone']
        tris = triangles_of(item['vertices'], item['indices'])
        facing = 2 if item.get('rear') else 1
        match = re.fullmatch(r'TBR_(Shoulder|Arm)Blank_([LR])', bone)
        if not match:
            model.piece(bone, int(item['region']), facing, tris)
        elif match.group(1) == 'Arm':
            model.piece(bone, int(item['region']), facing, tris, [(0, m, [0]) for m in arm_mounts[match.group(2)]])
        else:
            region, groups = shoulder_groups[match.group(2)]
            for mounts, presets in groups.items():
                model.piece(bone, int(item['region']), facing, tris, [(1, region, presets), *[(0, m, [0]) for m in mounts]])

    items = {w['id']: w['item'] for w in facts['weapons']}
    energy = sorted({w['item'] for w in facts['weapons'] if w['energy']})
    kind_values = {'AMS': [-1], 'Laser': energy, **{k: [items[v]] for k, v in KIND_ITEMS.items() if v}}
    exits = port_exits()
    tbr_pulses, _ = pulse_library()
    for (region, mount), by_preset in sorted(by_mount.items()):
        side, left = ('L' if region in LEFT_REGIONS else 'R'), region in LEFT_REGIONS
        ports = {}
        for preset, port in by_preset.items():
            if port:
                ports.setdefault(port, []).append(preset)
        for port, presets in sorted(ports.items()):
            housing = tbr_pulses.get((port, False if port == 4 else left))
            if housing:
                conds = [(1, region, presets), (0, mount, PULSE_ITEMS)]
                model.piece('fit:' + housing['name'], region, 0, [tuple(t) for t in housing['triangles']], conds, pose=1)
                model.station(mount, housing['tip'], [], conds)
            for kind, values in kind_values.items():
                if housing and kind == 'Laser':
                    values = [v for v in values if v not in PULSE_ITEMS]
                name = f'SM_TBR_{port}_{side}_{kind}'
                weapon = report['weapons'].get(name)
                glb = base / f'{name}.glb'
                if weapon is None or not glb.is_file():
                    continue
                conds = [(1, region, presets), (0, mount, values)]
                origin = tuple(weapon['origin_cm'])
                tris = [tuple(c for v in tri for c in v) for tri in mesh_triangles(glb, origin)]
                model.piece(f'fit:{name}', region, 0, tris, conds, pose=1)
                tubes = [tuple(o + t for o, t in zip(origin, v)) for k, v in sorted(weapon['sockets'].items()) if k.startswith('Tube_')]
                tip = tuple(o + t for o, t in zip(origin, weapon['sockets']['Exit']))
                model.station(mount, tip, tubes, conds)
            model.station(mount, exits[port][0 if left else 1], [], [(1, region, presets)])
    return model


# ------------------------------------------------------------------------------------------------ driver
def read_facts(path):
    if path:
        return load_json(path)
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'roster'
        subprocess.run(['g++', '-std=c++17', '-O0', '-ISource/MechPrototype', 'tools/mech-ai/canyon_geometry_roster.cpp',
                        'Source/MechPrototype/ChassisModel.cpp', '-o', str(exe)], cwd=ROOT, check=True)
        return json.loads(subprocess.run([str(exe)], cwd=ROOT, check=True, capture_output=True, text=True).stdout)


def export_legacy(game, donors):
    for chassis in LEGACY.values():
        target = donors / chassis
        if (target / f'{chassis}.json').is_file():
            continue
        subprocess.run([*exporter_python(), 'ArtSource/Chassis/StockPort/stockport.py', chassis, str(game), '--skip-textures', '--output', str(target)],
                       cwd=ROOT, check=True)


def asset_for(key):
    for line in (ROOT / 'Source/MechPrototype/RosterFactoryCatalog.inl').read_text().splitlines():
        match = re.match(r'ROSTER_FIT\((\w+), "([^"]+)"', line)
        if match and match.group(2).upper() == key.upper():
            return match.group(1)
    return None


def donor_for(build, args, facts):
    chassis = build['chassis']
    if chassis == 'TimberWolf':
        return bake_timberwolf(build, facts, args.game)
    if chassis == 'VTR-DS':
        return bake_victor(build, args.victor_game, facts)
    if chassis == 'LCT-1E':
        return bake_report_dir(build, ROOT / 'Saved/StockPort-1.4.343.0/Locust', args.game)
    if chassis in LEGACY:
        return bake_report_dir(build, args.donors / LEGACY[chassis], args.game)
    asset = asset_for(chassis)
    if not asset:
        raise MissingExport(f'{chassis}: no RosterFactoryCatalog entry')
    return bake_report_dir(build, args.reports / asset, args.game)


def coverage(build, model):
    """Check the station selected by each installed item with this build's actual OmniPods."""
    items, pods = ({int(k): v for k, v in build[field].items()} for field in ('fit', 'presets'))
    stations = {s['mount'] for s in model.stations
                if all((items.get(i, 0) if op == 0 else pods.get(i)) in values for op, i, values in s['conditions'])}
    return [f'mount {mount} has no fitted station' for mount in items if mount not in stations]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--out', type=Path, default=ROOT / 'Saved/CanyonAI2017/canyon_geometry.bin')
    parser.add_argument('--game', type=Path, default=DEFAULT_GAME, help='client 1.4.343.0 Game folder (all donors but Victor)')
    parser.add_argument('--victor-game', type=Path, default=STEAM_GAME, help='Game folder holding the Dragon Slayer victor.pak')
    parser.add_argument('--reports', type=Path, default=ROOT / 'Saved/RosterBatch-1.4.343.0')
    parser.add_argument('--donors', type=Path, default=ROOT / 'Saved/CanyonAI2017/donors', help='cache for the four legacy chassis re-exported from --game')
    parser.add_argument('--export-legacy', action='store_true', help='(re)create missing legacy donors in --donors with stockport.py')
    parser.add_argument('--facts', type=Path, help='canyon_geometry_roster output (default: compile and run it)')
    parser.add_argument('--allow-missing', action='store_true', help='also permit unverified donors to fall back and report missing firing stations')
    parser.add_argument('--no-fitted-library', action='store_true', help='omit the canyon_fitted_mesh FITS chunk')
    args = parser.parse_args()

    if args.export_legacy:
        export_legacy(args.game, args.donors)
    facts = read_facts(args.facts)
    models, failures, notes = {}, {}, {}
    for build in facts['builds']:
        key = build['chassis']
        if key in failures:
            continue
        if key not in models:
            try:
                models[key] = donor_for(build, args, facts)
            except MissingExport as error:
                failures[key] = str(error)
                continue
            except DonorError as error:
                if not args.allow_missing:
                    sys.exit(f'{key}: {error}')
                failures[key] = str(error)
                continue
        problems = coverage(build, models[key])
        if problems:
            notes[build['name']] = problems
    if failures and not args.allow_missing:
        sys.exit(f'missing Canyon chassis donors: {failures}')
    if not models:
        sys.exit('no usable Canyon chassis exports')
    if notes and not args.allow_missing:
        sys.exit(f'missing firing stations on fitted builds: {notes}')

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.out.parent) as staging:
        binary = Path(staging) / 'geometry.bin'
        with binary.open('wb') as tmp:
            tmp.write(MAGIC)
            tmp.write(struct.pack('<I', len(models)))
            for model in models.values():
                write_model(tmp, model)
            if not args.no_fitted_library:
                from canyon_fitted_mesh import write_fitted_library
                write_fitted_library(tmp, ROOT)
        summary = dict(client=CLIENT, output=str(args.out), sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
                       models={k: dict(pieces=len(m.pieces), triangles=sum(len(p['triangles']) for p in m.pieces),
                                       stations=len(m.stations), provenance=m.provenance) for k, m in models.items()},
                       roster_builds=len(facts['builds']), covered_builds=sum(b['chassis'] in models for b in facts['builds']),
                       missing=failures, coverage=notes)
        report = Path(staging) / 'summary.json'
        report.write_text(json.dumps(summary, indent=2, sort_keys=True) + '\n')
        binary.replace(args.out)
        report.replace(args.out.with_suffix('.summary.json'))
    print(f'{args.out}: {len(models)} models, {sum(len(m.pieces) for m in models.values())} pieces, '
          f'{len(failures)} missing, {len(notes)} builds with uncovered fitted mounts')


if __name__ == '__main__':
    main()
