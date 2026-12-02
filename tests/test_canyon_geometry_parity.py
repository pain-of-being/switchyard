"""Check a baked canyon_geometry.bin (CNYGEO01) against the raw donor exports and the native probe.

    python3 tests/test_canyon_geometry_parity.py [--geometry BIN] [--probe EXE] [--facts roster.json]

The oracle reads the DONOR files directly (Hits.json / Hitboxes.json triangles, region and rear labels, donor target
points, report eye and ports) and applies its own pose, blank/cover and fitted-housing rules, so a mislabeled or
omitted triangle in the bake cannot pass on both sides. The baked file is read separately by an independent parser.
Checks, all with the probe when --probe is given:
  * structure of the baked file; baked-reader oracle == raw oracle for every chassis ray
  * six golden Timber Wolf rays measured from the donor proxies, to .001 cm
  * target rays at every region of every chassis, three directions, three torso yaws
  * E (eye), T (region target) and M (station tip / tubes) against the donor numbers
  * check_fitted_proxies (tests/canyon_fitted_probes.py): measured Victor/Hunchback fitted proxies and missile tubes
  * fitted-versus-removed shots: the same ray on a stock gun housing hits it with the weapon fitted and must change
    once the weapon is removed (stock-port chassis, Timber Wolf fitted housings, large pulses)

Probe protocol (every command answers one line; F and H answer "ok"):
  H build | F build mount ITEMID|NONE | R build yaw sx sy sz ex ey ez | E build yaw | T build yaw region | M build yaw mount tube
Oracle conventions: segment s->e, t in [0, 1], nearest wins, equal t keeps the earliest source triangle, no
back-face culling; pose-1 geometry yaws by +yaw degrees (+X toward +Y) about the pivot.
"""
import argparse
import json
import math
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/mech-ai'))

# (y, z, region, front-facing intersection x): measured from the donor's compiled proxies, tests/test_timberwolf_hits.py
GOLDEN = (
    (-5., 1255., 0, 365.9417070755006),
    (18., 1163.2, 1, 457.23113547045034),
    (0., 1190., 1, 443.05975734541227),
    (0., 1100., 0, 451.06786918863594),
    (-212., 633., 4, -179.06283561840587),
    (-250., 20., 4, 190.86),
)
LEGACY = {'STK-3F': 'Stalker', 'CN9-A': 'Centurion', 'CPLT-C1': 'Catapult', 'TBT-5N': 'Trebuchet'}
FIXED = re.compile(r'^(Root|Pelvis|(Thigh|Shin|Foot|Hock)_[LR])$')
SHOULDER_PORTS = {9, 13, 14, 15}
failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
        print('FAIL:', message)


# ------------------------------------------------------------------------------------------------- baked reader
class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def take(self, fmt):
        size = struct.calcsize(fmt)
        if self.at + size > len(self.data):
            raise ValueError('truncated geometry file')
        values = struct.unpack_from(fmt, self.data, self.at)
        self.at += size
        return values

    def text(self):
        (length,) = self.take('<I')
        raw = self.data[self.at:self.at + length]
        if len(raw) != length:
            raise ValueError('truncated string')
        self.at += length
        return raw.decode('utf-8')

    def conditions(self):
        (count,) = self.take('<B')
        out = []
        for _ in range(count):
            op, index, n = self.take('<BBH')
            out.append((op, index, self.take(f'<{n}i') if n else ()))
        return out


def read_baked(path):
    r = Reader(Path(path).read_bytes())
    if r.data[:8] != b'CNYGEO01':
        raise ValueError('bad magic')
    r.at = 8
    (count,) = r.take('<I')
    models = {}
    for _ in range(count):
        key = r.text()
        pivot, eye = r.take('<3f'), r.take('<3f')
        targets = [r.take('<3f') for _ in range(8)]
        pieces, stations = [], []
        for _ in range(r.take('<I')[0]):
            bone = r.text()
            pose, region, facing = r.take('<BBB')
            conds = r.conditions()
            pieces.append(dict(bone=bone, pose=pose, region=region, facing=facing, conditions=conds,
                               triangles=[r.take('<9f') for _ in range(r.take('<I')[0])]))
        for _ in range(r.take('<I')[0]):
            mount, pose = r.take('<HB')
            conds = r.conditions()
            tip = r.take('<3f')
            stations.append(dict(mount=mount, pose=pose, conditions=conds, tip=tip, tubes=[r.take('<3f') for _ in range(r.take('<I')[0])]))
        if key in models:
            raise ValueError(f'duplicate model {key}')
        models[key] = dict(pivot=pivot, eye=eye, targets=targets, pieces=pieces, stations=stations)
    return models


# ------------------------------------------------------------------------------------------------- raw donor reader
def tri_list(vertices, indices):
    return [tuple(c for i in indices[k:k + 3] for c in vertices[i]) for k in range(0, len(indices) - len(indices) % 3, 3)]


def header_vec(path, name):
    match = re.search(name + r'\s*=\s*\{\s*([-\d.]+)f?,\s*([-\d.]+)f?,\s*([-\d.]+)f?\s*\}', Path(path).read_text())
    return tuple(float(v) for v in match.groups())


def report_dir(chassis, donors):
    if chassis == 'LCT-1E':
        return ROOT / 'Saved/StockPort-1.4.343.0/Locust'
    if chassis in LEGACY:
        return donors / LEGACY[chassis]
    for line in (ROOT / 'Source/MechPrototype/RosterFactoryCatalog.inl').read_text().splitlines():
        match = re.match(r'ROSTER_FIT\((\w+), "([^"]+)"', line)
        if match and match.group(2).upper() == chassis.upper():
            return ROOT / 'Saved/RosterBatch-1.4.343.0' / match.group(1)
    raise KeyError(chassis)


def station_items(build, mount):
    for st in build['stations']:
        if st['mount'] == mount:
            return {st['item'], *[b for b in st['beams'] if b]}
    return set()


class Raw:
    """A donor body: pieces carry an `active(items, presets)` predicate written here, not copied from the bake."""

    def __init__(self, build, facts, donors):
        self.build, self.facts = build, facts
        chassis = build['chassis']
        self.pieces, self.stations, self.extra = [], [], []
        if chassis == 'TimberWolf':
            self._timberwolf()
        elif chassis == 'VTR-DS':
            self._victor()
        else:
            self._report(report_dir(chassis, donors))

    def _add(self, bone, region, facing, tris, active, source=''):
        self.pieces.append(dict(pose=0 if FIXED.match(bone) else 1, region=region, facing=facing, triangles=tris, active=active, bone=bone, source=source))

    def _report(self, directory):
        report = json.loads((directory / next(p.name for p in directory.glob('*.json') if p.name not in ('Hits.json', 'Materials.json', 'Slots.json'))).read_text())
        hits = json.loads((directory / 'Hits.json').read_text())
        self.pivot, self.eye, self.targets = report['joints']['Torso']['position_cm'], report['eye']['port_eye_cm'], hits['targets']
        for piece in hits['pieces']:
            bone, rear = piece['bone'], piece.get('rear')
            gun, cover = re.fullmatch(r'Port_(\d+)_Gun', bone), re.fullmatch(r'Port_(\d+)_Cover', bone)
            if gun:
                m = int(gun.group(1))
                allowed = {-1} | station_items(self.build, m)
                active = lambda items, presets, m=m, allowed=allowed: items.get(m, 0) in allowed
            elif cover:
                m = int(cover.group(1))
                active = lambda items, presets, m=m: items.get(m, 0) == 0
            else:
                active = lambda items, presets: True
            self._add(bone, int(piece['region']), 2 if rear else 1, tri_list(piece['vertices'], piece['indices']), active)
        self.stations = [(int(k), tuple(p['position_cm']), [tuple(t) for t in p.get('tubes') or []]) for k, p in report['ports'].items()]

    def _victor(self):
        base = ROOT / 'Saved/DragonSlayer/Source'
        report, hits = json.loads((base / 'DragonSlayer.json').read_text()), json.loads((base / 'Hitboxes.json').read_text())
        self.pivot, self.eye, self.targets = report['joints']['Torso']['position_cm'], report['eye']['position_cm'], hits['targets']
        for piece in hits['pieces']:
            self._add(piece['bone'], int(piece['region']), 2 if piece.get('rear') else 1, tri_list(piece['vertices'], piece['indices']), lambda i, p: True)

    def _timberwolf(self):
        from canyon_fitted_mesh import mesh_triangles
        base = ROOT / 'Saved/TimberWolf/Latest/Source'
        hits = json.loads((base / 'Hitboxes.json').read_text())
        chassis_h = ROOT / 'Source/MechPrototype/ChassisModel.h'
        self.pivot, self.eye, self.targets = header_vec(chassis_h, 'TorsoYawPivot'), header_vec(chassis_h, 'CockpitEye'), hits['targets']
        pods = self.facts['pods']
        mount_port = {(p['region'], p['preset'], p['mount']): p['port'] for p in pods}

        def carrier(side_region):          # a weapon on a shoulder port of this torso hides the shoulder blank
            def active(items, presets):
                preset = presets.get(side_region)
                return not any(items.get(m, 0) for (r, pr, m), port in mount_port.items()
                               if r == side_region and pr == preset and port in SHOULDER_PORTS)
            return active

        def arm_empty(region):
            mounts = {m for (r, _, m) in mount_port if r == region}
            return lambda items, presets: not any(items.get(m, 0) for m in mounts)
        for piece in hits['pieces']:
            bone = piece['bone']
            blank = re.fullmatch(r'TBR_(Shoulder|Arm)Blank_([LR])', bone)
            if not blank:
                active = lambda i, p: True
            elif blank.group(1) == 'Arm':
                active = arm_empty(2 if blank.group(2) == 'L' else 3)
            else:
                active = carrier(6 if blank.group(2) == 'L' else 7)
            self._add(bone, int(piece['region']), 2 if piece.get('rear') else 1, tri_list(piece['vertices'], piece['indices']), active)
        self.tbr_report = json.loads((base / 'TimberWolf.json').read_text())
        self.tbr_base = base
        self.mesh_triangles = mesh_triangles

    def with_fitted(self, name, region, mount, presets_for_region):
        """Timber Wolf fitted housing (a game-seated native collision mesh) active only while `mount` holds its item class."""
        weapon = self.tbr_report['weapons'][name]
        tris = [tuple(c for v in t for c in v) for t in self.mesh_triangles(self.tbr_base / f'{name}.glb', tuple(weapon['origin_cm']))]
        return tris


# ------------------------------------------------------------------------------------------------- oracle
def baked_active(piece, items, presets):
    for op, index, values in piece['conditions']:
        if op == 0 and items.get(index, 0) not in values:
            return False
        if op == 1 and presets.get(index) not in values:
            return False
    return True


def rotate_z(point, pivot, degrees):
    c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
    dx, dy = point[0] - pivot[0], point[1] - pivot[1]
    return (pivot[0] + c * dx - s * dy, pivot[1] + s * dx + c * dy, point[2])


def hit_triangle(s, d, tri):
    ax, ay, az, bx, by, bz, cx, cy, cz = tri
    e1, e2 = (bx - ax, by - ay, bz - az), (cx - ax, cy - ay, cz - az)
    p = (d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0])
    det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2]
    if abs(det) < 1.e-12:
        return None
    inv = 1. / det
    t0 = (s[0] - ax, s[1] - ay, s[2] - az)
    u = (t0[0] * p[0] + t0[1] * p[1] + t0[2] * p[2]) * inv
    if u < 0. or u > 1.:
        return None
    q = (t0[1] * e1[2] - t0[2] * e1[1], t0[2] * e1[0] - t0[0] * e1[2], t0[0] * e1[1] - t0[1] * e1[0])
    v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv
    if v < 0. or u + v > 1.:
        return None
    t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv
    return t if 0. <= t <= 1. else None


def trace(pivot, pieces, is_active, items, presets, yaw, start, end):
    best = None
    d = tuple(e - s for s, e in zip(start, end))
    us, ue = rotate_z(start, pivot, -yaw), rotate_z(end, pivot, -yaw)
    ud = tuple(e - s for s, e in zip(us, ue))
    for piece in pieces:
        if not is_active(piece, items, presets):
            continue
        s, dd = (us, ud) if piece['pose'] else (start, d)
        for tri in piece['triangles']:
            t = hit_triangle(s, dd, tri)
            if t is not None and (best is None or t < best[2]):
                best = (piece['region'], piece['facing'], t)
    return best


def raw_trace(raw, items, presets, yaw, start, end, extra=()):
    return trace(raw.pivot, [*raw.pieces, *extra], lambda p, i, pr: p['active'](i, pr) if 'active' in p else True, items, presets, yaw, start, end)


def trace_near(pivot, pieces, is_active, items, presets, yaw, start, end, eps=2.e-6):
    """(best, labels): the earliest-source nearest hit plus every (region, facing) within eps of it (a coincident seam)."""
    best = trace(pivot, pieces, is_active, items, presets, yaw, start, end)
    if best is None:
        return None, set()
    d = tuple(e - s for s, e in zip(start, end))
    us, ue = rotate_z(start, pivot, -yaw), rotate_z(end, pivot, -yaw)
    ud = tuple(e - s for s, e in zip(us, ue))
    labels = set()
    for piece in pieces:
        if not is_active(piece, items, presets):
            continue
        s, dd = (us, ud) if piece['pose'] else (start, d)
        for tri in piece['triangles']:
            hit = hit_triangle(s, dd, tri)
            if hit is not None and hit - best[2] <= eps:
                labels.add((piece['region'], piece['facing']))
    return best, labels


def f32(values):
    return struct.unpack(f'<{len(values)}f', struct.pack(f'<{len(values)}f', *values))


def baked_trace(model, items, presets, yaw, start, end):
    return trace(model['pivot'], model['pieces'], baked_active, items, presets, yaw, start, end)


# ------------------------------------------------------------------------------------------------- probe
class Probe:
    def __init__(self, exe, geometry):
        self.process = subprocess.Popen([exe, str(geometry)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)

    def ask(self, line):
        self.process.stdin.write(line + '\n')
        self.process.stdin.flush()
        reply = self.process.stdout.readline().strip()
        if not reply:
            raise RuntimeError(f'probe closed after: {line}')
        return reply

    def edit(self, line):
        check(self.ask(line) == 'ok', f'probe rejected {line}')

    def ray(self, build, yaw, start, end):
        words = self.ask('R %d %.9g %s %s' % (build, yaw, ' '.join('%.9g' % v for v in start), ' '.join('%.9g' % v for v in end))).split()
        return (int(words[1]), int(words[2]), float(words[3])) if words[0] == 'hit' else words[0]

    def point(self, line):
        words = self.ask(line).split()
        return tuple(float(w) for w in words) if len(words) == 3 else words[0]

    def close(self):
        self.process.stdin.close()
        self.process.wait(timeout=30)


def agree(expected, got, tol=2.e-4):
    if expected is None:
        return got == 'miss'
    return isinstance(got, tuple) and got[:2] == expected[:2] and abs(got[2] - expected[2]) < tol


def near(a, b, tol=1.e-3):
    return isinstance(b, tuple) and all(abs(x - y) <= tol for x, y in zip(a, b))


# ------------------------------------------------------------------------------------------------- checks
def facts_item_id(facts, item):
    return next(w['id'] for w in facts['weapons'] if w['item'] == item)


def curated_state(build):
    return {}, {int(k): v for k, v in build['presets'].items()}


def unequip(probe, index, build, keep=()):
    probe.edit(f'H {index}')
    for mount in build['fit']:
        if int(mount) not in keep:
            probe.edit(f'F {index} {mount} NONE')


def centroid_shots(tri):
    """Segments through the triangle's centroid: along its normal, then along each axis, so a shot that one neighbour occludes
    can come in from another side. Every segment is 600 cm long and crosses the centroid at t = 0.5."""
    a, b, c = tri[0:3], tri[3:6], tri[6:9]
    cen = tuple((a[k] + b[k] + c[k]) / 3. for k in range(3))
    u, v = tuple(b[k] - a[k] for k in range(3)), tuple(c[k] - a[k] for k in range(3))
    n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
    length = math.sqrt(sum(x * x for x in n)) or 1.
    n = tuple(x / length for x in n)
    for d in (n, tuple(-x for x in n), (1., 0., 0.), (-1., 0., 0.), (0., 1., 0.), (0., -1., 0.), (0., 0., 1.), (0., 0., -1.)):
        yield tuple(c_ + 300. * x for c_, x in zip(cen, d)), tuple(c_ - 300. * x for c_, x in zip(cen, d))


def grazing(trace_with, start, end, expected):
    """True when 0.1 cm sideways shifts of the segment change its first hit: the shot rides an edge and float32 may flip it."""
    d = tuple(e - s for s, e in zip(start, end))
    axis = (0., 0., 1.) if abs(d[2]) < 0.9 * math.sqrt(sum(x * x for x in d)) else (1., 0., 0.)
    p1 = (d[1] * axis[2] - d[2] * axis[1], d[2] * axis[0] - d[0] * axis[2], d[0] * axis[1] - d[1] * axis[0])
    p1 = tuple(x / (math.sqrt(sum(y * y for y in p1)) or 1.) for x in p1)
    p2 = (d[1] * p1[2] - d[2] * p1[1], d[2] * p1[0] - d[0] * p1[2], d[0] * p1[1] - d[1] * p1[0])
    p2 = tuple(x / (math.sqrt(sum(y * y for y in p2)) or 1.) for x in p2)
    for sign, perp in ((1, p1), (-1, p1), (1, p2), (-1, p2)):
        shift = tuple(0.1 * sign * x for x in perp)
        got = trace_with(tuple(a + b for a, b in zip(start, shift)), tuple(a + b for a, b in zip(end, shift)))
        if got is None or got[:2] != expected[:2] or abs(got[2] - expected[2]) > 2.e-3:
            return True
    return False


def discriminating(trace_with, trace_without, tris):
    """First (start, end, fitted, removed) whose fitted result is this housing at t = 0.5 and differs from the removed one."""
    for tri in tris:
        for start, end in centroid_shots(tri):
            fitted = trace_with(start, end)
            if fitted is not None and abs(fitted[2] - 0.5) < 1.e-3 and not grazing(trace_with, start, end, fitted):
                removed = trace_without(start, end)
                if removed != fitted:
                    return start, end, fitted, removed
    return None


def label_summary(pieces, is_active, items, presets):
    """{(pose, region, facing): (triangle count, summed area, summed centroid)} over the pieces active in one state."""
    out = {}
    for piece in pieces:
        if not is_active(piece, items, presets):
            continue
        n, area, cen = out.get((piece['pose'], piece['region'], piece['facing']), (0, 0., (0., 0., 0.)))
        for tri in piece['triangles']:
            u, v = tuple(tri[3 + k] - tri[k] for k in range(3)), tuple(tri[6 + k] - tri[k] for k in range(3))
            cross = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            area += 0.5 * math.sqrt(sum(c * c for c in cross))
            cen = tuple(cen[k] + (tri[k] + tri[3 + k] + tri[6 + k]) / 3. for k in range(3))
            n += 1
        out[(piece['pose'], piece['region'], piece['facing'])] = (n, area, cen)
    return out


def same_summary(a, b):
    if a.keys() != b.keys():
        return False
    return all(a[k][0] == b[k][0] and abs(a[k][1] - b[k][1]) <= 1.e-3 * max(1., a[k][1]) and
               all(abs(x - y) <= 1.e-3 * max(1., abs(x)) + 0.05 for x, y in zip(a[k][2], b[k][2])) for k in a)


COUNTS = {}


def count(name, n=1):
    COUNTS[name] = COUNTS.get(name, 0) + n


def exact_checks(baked, raws, builds, first, probe):
    """Rays through the exact transformed target centre of every region, donor vertices rounded to the game's float32."""
    for key, index in first.items():
        raw, model, build = raws[key], baked[key], builds[index]
        items, presets = curated_state(build)
        pieces = [dict(p, triangles=[f32(t) for t in p['triangles']]) for p in raw.pieces]
        pivot = f32(raw.pivot)
        if probe:
            unequip(probe, index, build)
        for yaw in (0., 35., -50.):
            for region, centre in enumerate(raw.targets):
                target = f32(centre)
                if yaw and region not in (4, 5):          # legs stay with the pelvis; everything else follows the torso twist
                    target = rotate_z(target, pivot, yaw)
                for direction in ((1., 0., 0.), (-1., 0., 0.), (0., -1., 0.)):
                    start = tuple(c + 3000. * d for c, d in zip(target, direction))
                    end = tuple(c - 300. * d for c, d in zip(target, direction))
                    best, labels = trace_near(pivot, pieces, lambda p, i, pr: p['active'](i, pr), items, presets, yaw, start, end)
                    got = baked_trace(model, items, presets, yaw, start, end)
                    same = (best is None and got is None) or (best and got and best[:2] == got[:2] and abs(best[2] - got[2]) < 1.e-6)
                    if not same and best and got and (got[0], got[1]) in labels and abs(best[2] - got[2]) < 2.e-6:
                        same = True                       # baked float32 vs this float32 rounding resolved a coincident seam differently
                        count('exact rays: baked took another co-nearest label')
                    check(same, f'{key} exact yaw {yaw} region {region} {direction}: baked {got} vs donor {best}')
                    count('exact target rays')
                    if len(labels) > 1:
                        count('exact rays on a coincident seam')
                    if probe:
                        reply = probe.ray(index, yaw, start, end)
                        ok = (best is None and reply == 'miss') or (best is not None and isinstance(reply, tuple) and
                              (reply[0], reply[1]) in labels and abs(reply[2] - best[2]) < 2.e-4)
                        check(ok, f'{key} exact yaw {yaw} region {region} {direction}: probe {reply}, donor {best} co-nearest {sorted(labels)}')
                        if ok and best is not None and reply[:2] == best[:2]:
                            count('exact rays: probe took the earliest-source label')


def tbr_station_checks(facts, builds, rawtw, probe):
    """Native M tips and tubes of both curated Timber Wolves against the measured donor helpers."""
    if not probe:
        return
    from canyon_fitted_mesh import pulse_housings
    tbr_pulses, _ = pulse_housings(ROOT)
    pods = {(p['region'], p['preset'], p['mount']): p['port'] for p in facts['pods']}
    regions = {m: r for (r, _, m) in pods}
    ids = {w['id']: w['item'] for w in facts['weapons']}
    energy = {w['item'] for w in facts['weapons'] if w['energy']}
    chassis_h = ROOT / 'Source/MechPrototype/ChassisModel.h'
    pivot = header_vec(chassis_h, 'TorsoYawPivot')
    text = (ROOT / 'Source/MechPrototype/TimberWolfMounts.h').read_text().split('PortDefinitions = {{', 1)[1].split('}};', 1)[0]
    centroids = []
    for left, right in re.findall(r'\{"[^"]*",\s*\{([^}]*)\},\s*\{([^}]*)\},\s*\d+\}', text):
        def cm(group):
            v = [float(s.strip().rstrip('f')) for s in group.split(',') if s.strip()] or [0., 0., 0.]
            return (100. * v[1], 100. * v[0], 100. * v[2])
        centroids.append((cm(left), cm(right)))
    for index, build in enumerate(builds):
        if build['chassis'] != 'TimberWolf':
            continue
        presets = curated_state(build)[1]
        probe.edit(f'H {index}')
        for mount_text, item in sorted(build['fit'].items(), key=lambda kv: int(kv[0])):
            mount, region = int(mount_text), regions[int(mount_text)]
            port, left = pods[(region, presets[region], mount)], region in (2, 6)
            kind = ('AMS' if item == -1 else 'LRM' if item == ids['LRM20'] else 'MG' if item == ids['MachineGun'] else 'Gauss' if item == ids['GaussRifle']
                    else 'UAC10' if item == ids['UltraAutoCannon10'] else 'Laser' if item in energy else None)
            name = f'SM_TBR_{port}_{"L" if left else "R"}_{kind}'
            tubes = []
            if item in (1010, 1216):
                housing = tbr_pulses[(port, False if port == 4 else left)]
                tip = tuple(housing['tip'])
                label = f'pulse {housing["name"]}'
            elif name in rawtw.tbr_report['weapons']:
                weapon = rawtw.tbr_report['weapons'][name]
                tip = tuple(o + e for o, e in zip(weapon['origin_cm'], weapon['sockets']['Exit']))
                tubes = [tuple(o + v for o, v in zip(weapon['origin_cm'], vec)) for k, vec in sorted(weapon['sockets'].items()) if k.startswith('Tube_')]
                label = name
            else:
                tip, label = centroids[port][0 if left else 1], f'port {port} centroid'
            for yaw in (0., 35.):
                spin = (lambda p: rotate_z(p, pivot, yaw)) if yaw else (lambda p: tuple(p))
                check(near(spin(tip), probe.point(f'M {index} {yaw} {mount} -1')), f'TBR build {index} mount {mount} {label}: tip yaw {yaw}')
                count('TBR M tips')
                for k in sorted({0, 1, len(tubes) // 2, len(tubes) - 1}) if tubes else []:
                    check(near(spin(tubes[k]), probe.point(f'M {index} {yaw} {mount} {k}')), f'TBR build {index} mount {mount} {label}: tube {k} yaw {yaw}')
                    count('TBR M rack tubes')
                if item in (1010, 1216):
                    count('TBR M large-pulse tips')


def pulse_checks(facts, builds, raws, first, probe):
    """Fitted-versus-removed shots on every large-pulse housing the curated fits use (and the Victor seats, with the pulse fitted)."""
    from canyon_fitted_mesh import pulse_housings
    tbr_pulses, victor_pulses = pulse_housings(ROOT)
    pods = {(p['region'], p['preset'], p['mount']): p['port'] for p in facts['pods']}
    regions = {m: r for (r, _, m) in pods}
    ids = {w['item']: w['id'] for w in facts['weapons']}
    cases = []
    for index, build in enumerate(builds):
        if build['chassis'] != 'TimberWolf':
            continue
        presets = curated_state(build)[1]
        for mount_text, item in build['fit'].items():
            mount = int(mount_text)
            if item in (1010, 1216):
                region = regions[mount]
                port = pods[(region, presets[region], mount)]
                cases.append((f'TBR build {index} mount {mount}', index, build, 'TimberWolf', mount, item, tbr_pulses[(port, False if port == 4 else region in (2, 6))], region, True))
    victor = first.get('VTR-DS')
    for mount, region in ((0, 2), (6, 7), (8, 7)):
        if victor is not None and mount in victor_pulses:
            cases.append((f'Victor mount {mount}', victor, builds[victor], 'VTR-DS', mount, 1010, victor_pulses[mount], region, False))
    for label, index, build, key, mount, item, housing, region, curated in cases:
        raw = raws[key]
        presets = curated_state(build)[1]
        extra = [dict(pose=1, region=region, facing=0, triangles=[tuple(tri) for tri in housing['triangles']], active=lambda i, p, m=mount: i.get(m, 0) in (1010, 1216), bone='fit')]
        tris = extra[0]['triangles']
        shot = discriminating(lambda s, e: raw_trace(raw, {mount: item}, presets, 0., s, e, extra), lambda s, e: raw_trace(raw, {}, presets, 0., s, e, extra),
                              tris[::max(1, len(tris) // 40)])
        check(shot is not None, f'{label}: no discriminating fitted/removed shot found on the large-pulse housing')
        if not shot:
            continue
        start, end, fitted, removed = shot
        count('large-pulse fitted/removed shot pairs')
        if probe:
            unequip(probe, index, build, keep={mount} if curated else ())
            if not curated:
                probe.edit(f'F {index} {mount} {ids[item]}')
            got_fitted = probe.ray(index, 0., start, end)
            probe.edit(f'F {index} {mount} NONE')
            got_removed = probe.ray(index, 0., start, end)
            check(agree(fitted, got_fitted), f'{label}: fitted pulse probe {got_fitted} donor {fitted}')
            check(agree(removed, got_removed), f'{label}: removed pulse probe {got_removed} donor {removed}')
            check(got_fitted != got_removed, f'{label}: same ray, same result fitted and removed ({got_fitted})')
    if probe and victor is not None:          # the stock Victor gauss tip, from the donor report
        report = json.loads((ROOT / 'Saved/DragonSlayer/Source/DragonSlayer.json').read_text())
        probe.edit(f'H {victor}')
        check(near(report['tips']['VTR_Gauss']['position'], probe.point(f'M {victor} 0 1 -1')), 'Victor mount 1 tip differs from the donor VTR_Gauss')
        count('Victor M tips')


def run(args):
    baked = read_baked(args.geometry)
    facts = json.loads(Path(args.facts).read_text()) if args.facts else __import__('bake_canyon_geometry').read_facts(None)
    builds = facts['builds']
    check(set(baked) == {b['chassis'] for b in builds}, 'one model per curated chassis id')
    for key, m in baked.items():
        check(len(m['targets']) == 8 and all(math.isfinite(v) for t in m['targets'] for v in t), f'{key}: finite targets')
        check(all(0 <= p['region'] <= 7 and p['facing'] in (0, 1, 2) and p['pose'] in (0, 1) for p in m['pieces']), f'{key}: piece fields')
    probe = Probe(args.probe, args.geometry) if args.probe else None
    first = {}
    for i, b in enumerate(builds):
        first.setdefault(b['chassis'], i)
    raws = {key: Raw(builds[i], facts, args.donors) for key, i in first.items()}

    # donor numbers vs baked numbers (eye, pivot, targets)
    for key, raw in raws.items():
        m = baked[key]
        check(near(raw.eye, m['eye'], 1.e-3) and near(raw.pivot, m['pivot'], 1.e-3), f'{key}: baked eye/pivot differ from the donor')
        check(all(near(a, b, 1.e-3) for a, b in zip(raw.targets, m['targets'])), f'{key}: baked targets differ from the donor')

    # triangle sets by label: a dropped, duplicated or mislabeled donor triangle changes a count, area or centroid sum
    for key, index in first.items():
        raw, build = raws[key], builds[index]
        presets = curated_state(build)[1]
        stock = {int(m): next(iter(station_items(build, int(m)) & {item}), 0) for m, item in build['fit'].items()}
        for label, items in (('unequipped', {}), ('stock guns fitted', {m: i for m, i in stock.items() if i}), ('curated fit', {int(m): i for m, i in build['fit'].items()})):
            donor = label_summary(raw.pieces, lambda p, i, pr: p['active'](i, pr), items, presets)
            if key == 'TimberWolf':
                donor = {k: v for k, v in donor.items() if k[2] != 0}      # fitted housings come from GLBs, compared by the shots below
            got = label_summary(baked[key]['pieces'], baked_active, items, presets)
            if key == 'TimberWolf':
                got = {k: v for k, v in got.items() if k[2] != 0}
            check(same_summary(donor, got), f'{key} ({label}): baked triangle sets by pose/region/facing differ from the donor')

    # six goldens on a Timber Wolf with no guns: raw oracle, baked reader and probe, to .001 cm
    tw, rawtw = first['TimberWolf'], raws['TimberWolf']
    items, presets = curated_state(builds[tw])
    if probe:
        unequip(probe, tw, builds[tw])
    for y, z, region, x in GOLDEN:
        start, end = (3000., y, z), (-3000., y, z)
        hit = raw_trace(rawtw, items, presets, 0., start, end)
        check(hit and hit[0] == region and hit[1] == 1 and abs(3000. - hit[2] * 6000. - x) < 1.e-3, f'golden y={y} z={z}: raw oracle {hit}, expected region {region} x {x}')
        b = baked_trace(baked['TimberWolf'], items, presets, 0., start, end)
        check(b is not None and hit is not None and b[:2] == hit[:2] and abs(b[2] - hit[2]) < 1.e-7, f'golden y={y} z={z}: baked {b} vs raw {hit}')
        if probe:
            reply = probe.ray(tw, 0., start, end)
            ok = isinstance(reply, tuple) and reply[0] == region and reply[1] == 1 and abs(3000. - reply[2] * 6000. - x) < 1.e-3
            check(ok, f'golden y={y} z={z}: probe {reply}, expected region {region} x {x} within .001 cm')

    # every chassis, unequipped: target rays, raw oracle == baked reader == probe; E and T against donor numbers
    rays = 0
    for key, index in first.items():
        raw, model, build = raws[key], baked[key], builds[index]
        items, presets = curated_state(build)
        if probe:
            unequip(probe, index, build)
        frontal = 0
        for yaw in (0., 35., -50.):
            for r, centre in enumerate(raw.targets):
                # A fixed sub-centimetre offset keeps rays off the exact seams and edges that donor meshes share at their targets.
                target = tuple(c + o for c, o in zip(centre, (0.173, 0.291, 0.137)))
                for direction in ((1., 0., 0.), (-1., 0., 0.), (0., -1., 0.)):
                    start = tuple(c + 3000. * d for c, d in zip(target, direction))
                    end = tuple(c - 300. * d for c, d in zip(target, direction))
                    expected = raw_trace(raw, items, presets, yaw, start, end)
                    got = baked_trace(model, items, presets, yaw, start, end)
                    check((expected is None and got is None) or (expected and got and expected[:2] == got[:2] and abs(expected[2] - got[2]) < 2.e-4),
                          f'{key} yaw {yaw} target {r} {direction}: baked {got} vs donor {expected}')
                    frontal += expected is not None and direction == (1., 0., 0.) and yaw == 0.
                    rays += 1
                    if probe:
                        reply = probe.ray(index, yaw, start, end)
                        check(agree(expected, reply), f'{key} yaw {yaw} target {r} {direction}: probe {reply} donor {expected}')
        check(frontal >= 5, f'{key}: {frontal}/8 frontal target rays hit donor collision')
        if probe:
            for yaw in (0., 35.):
                eye = rotate_z(raw.eye, raw.pivot, yaw) if yaw else tuple(raw.eye)
                check(near(eye, probe.point(f'E {index} {yaw}')), f'{key}: E yaw {yaw} {probe.point(f"E {index} {yaw}")} vs donor eye {eye}')
                for r, target in enumerate(raw.targets):
                    want = tuple(target) if r in (4, 5) or not yaw else rotate_z(target, raw.pivot, yaw)
                    check(near(want, probe.point(f'T {index} {yaw} {r}')), f'{key}: T yaw {yaw} region {r} {probe.point(f"T {index} {yaw} {r}")} vs donor {want}')
            # stations: donor tip, then each donor tube (tube index wraps; without tubes the tip is returned)
            for mount, tip, tubes in getattr(raw, 'stations', []):
                for yaw in (0., 35.):
                    spin = (lambda p: rotate_z(p, raw.pivot, yaw)) if yaw else (lambda p: tuple(p))
                    check(near(spin(tip), probe.point(f'M {index} {yaw} {mount} -1')), f'{key}: M mount {mount} tip yaw {yaw}')
                    for k in sorted({0, len(tubes) // 2, len(tubes) - 1}) if tubes else []:
                        check(near(spin(tubes[k]), probe.point(f'M {index} {yaw} {mount} {k}')), f'{key}: M mount {mount} tube {k} yaw {yaw}')
    print(f'{len(baked)} chassis, {rays} donor rays compared with the baked reader' + (' and the probe' if probe else ''))

    # fitted-versus-removed shots on stock gun housings: one ray, weapon on vs off
    stock_samples = 0
    for key, index in first.items():
        raw, build = raws[key], builds[index]
        if key in ('TimberWolf', 'VTR-DS'):
            continue
        presets = curated_state(build)[1]
        for mount_text, item in build['fit'].items():
            mount = int(mount_text)
            if item not in station_items(build, mount) or stock_samples >= 40:
                continue
            gun = next((p for p in raw.pieces if p['bone'] == f'Port_{mount}_Gun' and p['triangles']), None)
            if gun is None:
                continue
            shot = discriminating(lambda s, e: raw_trace(raw, {mount: item}, presets, 0., s, e), lambda s, e: raw_trace(raw, {}, presets, 0., s, e),
                                  gun['triangles'][::max(1, len(gun['triangles']) // 12)])
            if shot:
                start, end, fitted, removed = shot
                stock_samples += 1
                if probe:
                    unequip(probe, index, build, keep={mount})
                    got_fitted = probe.ray(index, 0., start, end)
                    probe.edit(f'F {index} {mount} NONE')
                    got_removed = probe.ray(index, 0., start, end)
                    check(agree(fitted, got_fitted), f'{key} mount {mount} fitted shot: probe {got_fitted} donor {fitted}')
                    check(agree(removed, got_removed), f'{key} mount {mount} removed shot: probe {got_removed} donor {removed}')
                    check(got_fitted != got_removed, f'{key} mount {mount}: same ray gave the same result fitted and removed ({got_fitted})')
    check(stock_samples >= 8, f'only {stock_samples} discriminating stock-gun shots found')

    # Timber Wolf fitted housings from the donor GLBs, at their curated mounts
    fitted_samples = 0
    pods = {(p['region'], p['preset'], p['mount']): p['port'] for p in facts['pods']}
    regions = {}
    for (region, _, mount) in pods:
        regions[mount] = region
    energy = {w['item'] for w in facts['weapons'] if w['energy']}
    ids = {w['id']: w['item'] for w in facts['weapons']}
    for index, build in enumerate(builds):
        if build['chassis'] != 'TimberWolf':
            continue
        presets = curated_state(build)[1]
        for mount_text, item in build['fit'].items():
            mount = int(mount_text)
            region = regions.get(mount)
            kind = ('AMS' if item == -1 else 'LRM' if item == ids['LRM20'] else 'MG' if item == ids['MachineGun'] else 'Gauss' if item == ids['GaussRifle']
                    else 'UAC10' if item == ids['UltraAutoCannon10'] else 'Laser' if item in energy and item not in (1010, 1216) else None)
            port = pods.get((region, presets.get(region), mount))
            name = f'SM_TBR_{port}_{"L" if region in (2, 6) else "R"}_{kind}'
            if kind is None or not port or name not in rawtw.tbr_report['weapons']:
                continue
            fitted_tris = rawtw.with_fitted(name, region, mount, presets)
            extra = [dict(pose=1, region=region, facing=0, triangles=fitted_tris, active=lambda i, p, m=mount, it=item: i.get(m, 0) == it, bone='fit:' + name)]
            shot = discriminating(lambda s, e: raw_trace(rawtw, {mount: item}, presets, 0., s, e, extra), lambda s, e: raw_trace(rawtw, {}, presets, 0., s, e, extra),
                                  fitted_tris[::max(1, len(fitted_tris) // 40)])
            if shot:
                start, end, fitted, removed = shot
                fitted_samples += 1
                if probe:
                    unequip(probe, index, build, keep={mount})
                    got_fitted = probe.ray(index, 0., start, end)
                    probe.edit(f'F {index} {mount} NONE')
                    got_removed = probe.ray(index, 0., start, end)
                    check(agree(fitted, got_fitted), f'TBR build {index} mount {mount} {name} fitted: probe {got_fitted} donor {fitted}')
                    check(agree(removed, got_removed), f'TBR build {index} mount {mount} {name} removed: probe {got_removed} donor {removed}')
                    check(got_fitted != got_removed, f'TBR build {index} mount {mount} {name}: fitted == removed')
    check(fitted_samples >= 4, f'only {fitted_samples} discriminating Timber Wolf fitted-housing shots')
    print(f'{stock_samples} stock-gun and {fitted_samples} Timber Wolf fitted-housing shots' + (' compared with the probe' if probe else ''))
    exact_checks(baked, raws, builds, first, probe)
    tbr_station_checks(facts, builds, rawtw, probe)
    pulse_checks(facts, builds, raws, first, probe)
    if probe:
        # Measured fitted-then-empty proxies (Victor AC/10 and LRM15 stations, missile tubes, an AC/10 on a Hunchback port).
        sys.path.insert(0, str(ROOT / 'tests'))
        from canyon_fitted_probes import check_fitted_proxies
        try:
            check_fitted_proxies(ROOT, builds, probe)
            print('fitted-proxy probes passed')
        except Exception as error:        # an AssertionError, or a missing report, is one failure of the one command
            check(False, f'check_fitted_proxies: {type(error).__name__}: {error}')
        probe.close()
    for name in sorted(COUNTS):
        print(f'{COUNTS[name]:6d}  {name}')
    return not failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--geometry', type=Path, default=ROOT / 'Saved/CanyonAI2017/canyon_geometry.bin')
    parser.add_argument('--probe', help='native parity probe executable')
    parser.add_argument('--facts', type=Path, help='canyon_geometry_roster JSON (default: compile and run it)')
    parser.add_argument('--donors', type=Path, default=ROOT / 'Saved/CanyonAI2017/donors')
    args = parser.parse_args()
    ok = run(args)
    print('canyon geometry parity ' + ('PASSED' if ok else f'FAILED ({len(failures)} failures)'))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
