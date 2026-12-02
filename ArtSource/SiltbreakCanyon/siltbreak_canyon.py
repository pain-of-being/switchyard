"""Redwater Canyon. Generate an original 8v8 arena, export it and audit the saved terrain.
Python 3.10+ with numpy, pillow and matplotlib. Run python redwater_canyon.py --out build
Includes two all-pairs optical surveys on a 50 m grid, physical traversal checks and export verification.
"""

import argparse
import hashlib
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image

HALF = 1008
SEED = 90351
SPAWN = (204, 820)
X_GRID = np.arange(-HALF, HALF + 1, dtype=np.float32)[None, :]
Y_GRID = -X_GRID.T


def xy(v):
    return np.round(np.asarray(v, dtype=float), 3).tolist()


def curve(points, radius=36):
    """Tangent circular fillets, sampled at <=4 m on each bend."""
    p = np.asarray(points, dtype=float)
    out = [p[0]]
    for a, b, c in zip(p, p[1:], p[2:]):
        before, after = b - a, c - b
        la, lb = np.linalg.norm(before), np.linalg.norm(after)
        u, v = before / la, after / lb
        angle = math.acos(np.clip(u @ v, -1, 1))
        if angle < 0.001:
            continue
        trim = min(radius * math.tan(angle / 2), la * 0.48, lb * 0.48)
        r = trim / math.tan(angle / 2)
        side = np.sign(u[0] * v[1] - u[1] * v[0])
        start = b - trim * u
        center = start + side * r * np.array([-u[1], u[0]])
        phi = math.atan2(*(start - center)[::-1])
        tt = phi + side * np.linspace(0, angle, max(3, math.ceil(angle * r / 4) + 1))
        out.extend(center + r * np.column_stack([np.cos(tt), np.sin(tt)]))
    return np.asarray([*out, p[-1]])


def at_station(points, s):
    p = np.asarray(points)
    v = np.diff(p, axis=0)
    lens = np.linalg.norm(v, axis=1)
    arc = np.r_[0, np.cumsum(lens)]
    idx = np.clip(np.searchsorted(arc, s, side="right") - 1, 0, len(v) - 1)
    tangent = v[idx] / lens[idx]
    return p[idx] + (s - arc[idx]) * tangent, tangent


def length(p):
    return float(np.linalg.norm(np.diff(p, axis=0), axis=1).sum())


def new_layout():
    return dict(
        name="Redwater Canyon",
        mode="8v8 team deathmatch",
        seed=SEED,
        coordinates="Metres, (0,0) center; +X east, +Y north. Row 0 north. Heights above arena datum unless marked rise.",
        footprint_m=[2016, 2016],
        grid_spacing_m=1,
        mech=dict(
            hull_height_m=14.38,
            width_m=11.85,
            eye_m=12.29,
            lower_muzzle_m=8.196,
            upper_muzzle_m=8.85,
            arm_offset_m=4.95,
            physical_capsule_radius_m=2.5,
            speed_m_s=22.5,
            reverse_m_s=15,
            practical_jet_m=25,
        ),
        **{
            k: []
            for k in [
                "spawns",
                "lanes",
                "connectors",
                "landmarks",
                "hull_down_ridges",
                "full_cover_walls",
                "jet_only_shelves",
                "bridges_overhangs",
                "chokepoints",
                "ramps",
                "duels",
            ]
        },
    )


def waypoint(layout, key, tag, name, point, purpose, **kw):
    item = dict(id=tag, name=name, xy=xy(point), height_m=0, purpose=purpose, **kw)
    layout[key].append(item)
    return item


def district_window(x0, y0, x1, y1):
    c0 = max(0, int(np.floor(x0)) + HALF)
    c1 = min(2017, int(np.ceil(x1)) + HALF + 1)
    r0 = max(0, HALF - int(np.ceil(y1)))
    r1 = min(2017, HALF - int(np.floor(y0)) + 1)
    reg = np.s_[r0:r1, c0:c1]
    return reg, X_GRID[:, c0:c1], Y_GRID[r0:r1, :]


def carve_segment(void, a, b, r):
    a, b = np.asarray(a), np.asarray(b)
    pad = r + 22
    sl, x, y = district_window(*(np.minimum(a, b) - pad), *(np.maximum(a, b) + pad))
    v = b - a
    t = np.clip(((x - a[0]) * v[0] + (y - a[1]) * v[1]) / max(float(v @ v), 0.001), 0, 1)
    dist = np.hypot(x - a[0] - t * v[0], y - a[1] - t * v[1]) - r
    np.minimum(void[sl], dist, out=void[sl])


def mirror_feature(f, tag, route_id):
    g = {**f, "id": tag, "route_id": route_id, "name": f["name"] + " / opposite"}
    for k in ("xy", "crest_xy", "stand_xy", "peek_toward", "polyline", "turnout_xy"):
        if k in g:
            g[k] = xy(-np.asarray(g[k]))
    return g


def erosion(z):
    """One conservative thermal settling sweep on steep talus faces."""
    delta = np.zeros_like(z)
    for axis in (0, 1):
        a = (slice(None, -1), slice(None)) if axis == 0 else (slice(None), slice(None, -1))
        b = (slice(1, None), slice(None)) if axis == 0 else (slice(None), slice(1, None))
        diff = z[a] - z[b]
        flow = 0.055 * np.sign(diff) * np.maximum(0, np.abs(diff) - 0.84)
        delta[a] -= flow
        delta[b] += flow
    return z + delta


def sample_z(z, p):
    ix, iy = np.rint(p).astype(int)
    return float(z[HALF - iy, HALF + ix])


def local_height(z, p):
    """Height at a fractional XY on the exported NW-SE triangulation."""
    c, r = HALF + p[0], HALF - p[1]
    i, j = math.floor(r), math.floor(c)
    u, v = c - j, r - i
    return float(
        z[i, j] * (1 - max(u, v))
        + z[i + 1, j] * max(0, v - u)
        + z[i, j + 1] * max(0, u - v)
        + z[i + 1, j + 1] * min(u, v)
    )


# Coordinates below are original survey control points, spaced along the thalweg.
# Both teams see the same bank morphology under a half turn.
def strath_step(v):
    u = np.clip(v, 0.0, 1.0)
    return u * u * (3.0 - 2.0 * u)


def strath_spline(points, spacing=9):
    """Centripetal-ish cubic Hermite survey line with tangent distances in metres."""
    pts = np.asarray(points, float)
    ds = np.linalg.norm(np.diff(pts, axis=0), axis=1)
    s = np.r_[0.0, np.cumsum(ds)]
    v = np.gradient(pts, s, axis=0)
    out = []
    for k, gap in enumerate(ds):
        t = np.arange(max(1, int(np.ceil(gap / spacing)))) / max(1, int(np.ceil(gap / spacing)))
        t = t[:, None]
        t2 = t * t
        t3 = t2 * t
        out.extend(
            (2 * t3 - 3 * t2 + 1) * pts[k]
            + (t3 - 2 * t2 + t) * gap * v[k]
            + (-2 * t3 + 3 * t2) * pts[k + 1]
            + (t3 - t2) * gap * v[k + 1]
        )
    return np.r_[out, [pts[-1]]]


def red_crown(x, y):
    """Upland opposite the confluence. Tune centroid, strike, radii and relief here."""
    return folded_headland(x, y, -346, 266, 32, 295, 138, 22.0, 0.3)


def ocher_head(x, y):
    """Raised, walkable headland on the outside bank."""
    return folded_headland(x, y, 500, 537, 71, 228, 130, 32.0, 1.8)


def copper_elbow():
    """Main bed control points around the outer cutbank, ordered downstream."""
    return [(311, 346), (318, 423), (266, 501)]


def shale_stair():
    """Tributary descending between benches from the northwest divide."""
    return [(-1028, 824), (-899, 838), (-778, 790), (-690, 680), (-608, 612), (-535, 589)]


def willow_confluence():
    """Lower tributary sweep and its attachment to the seasonal main river."""
    return [(-456, 553), (-351, 547), (-273, 577), (-164, 616), (-79, 624), (8, 615), (92, 598), (169, 583)]


def redbank_grade():
    """Surveyed steel alignment on the abandoned upper grade, in metres."""
    return [[-529, 417], [-452, 368], [-402, 303]]


def strath_thalweg():
    trunk = [
        (0, 0),
        (40, 110),
        (193, 224),
        *copper_elbow(),
        (190, 564),
        (130, 630),
        (104, 706),
        (112, 760),
        (164, 836),
        (240, 916),
        (299, 1035),
    ]
    p = strath_spline([(-x, -y) for x, y in trunk[:0:-1]] + trunk, 8)
    normal = np.stack((-np.gradient(p[:, 1]), np.gradient(p[:, 0])), axis=1)
    normal /= np.linalg.norm(normal, axis=1)[:, None]
    # A bedrock remnant splits the channel briefly at its broad middle reach.
    braid = 268 * np.maximum(0, 1 - (p[:, 1] / 397) ** 2) ** 1.75
    # Every reach continues around the island and connects to the opposite trunk.
    keep = p[:, 1] >= -405
    north = (p[keep] - normal[keep] * braid[keep, None])[::-1]
    return north, -north


def strath_sidewater():
    return strath_spline(shale_stair() + willow_confluence(), 9)


def strath_distance(points, reach):
    # Four fields record the channel chainage, signed side, curvature, and nearest
    # distance. Only cells within the valley's finite influence visit each segment.
    shape = (2 * HALF + 1, 2 * HALF + 1)
    dist2 = np.full(shape, reach * reach, np.float32)
    side = np.zeros(shape, "f4")
    station = np.zeros(shape, "f4")
    curv = np.zeros(shape, "f4")
    pts = points[::2]
    if not np.array_equal(pts[-1], points[-1]):
        pts = np.r_[pts, [points[-1]]]
    dirs = np.diff(pts, axis=0)
    lengths = np.linalg.norm(dirs, axis=1)
    s = np.r_[0.0, np.cumsum(lengths)]
    angle = np.unwrap(np.arctan2(np.gradient(pts[:, 1]), np.gradient(pts[:, 0])))
    curvature = np.gradient(angle, s)
    for i, (a, b, v, span) in enumerate(zip(pts, pts[1:], dirs, lengths)):
        sl, x, y = district_window(*(np.minimum(a, b) - reach), *(np.maximum(a, b) + reach))
        ux = x - a[0]
        uy = y - a[1]
        t = np.clip((ux * v[0] + uy * v[1]) / (span * span), 0, 1)
        dx = ux - t * v[0]
        dy = uy - t * v[1]
        r2 = dx * dx + dy * dy
        better = r2 < dist2[sl]
        np.copyto(dist2[sl], r2, where=better)
        np.copyto(side[sl], np.sign(v[0] * uy - v[1] * ux), where=better)
        np.copyto(station[sl], s[i] + span * t, where=better)
        np.copyto(curv[sl], curvature[i] * (1 - t) + curvature[i + 1] * t, where=better)
    return np.sqrt(dist2), side, station, curv


def strath_noise(seed, n):
    rng = np.random.default_rng(seed)
    im = Image.fromarray(rng.normal(0, 1, (n, n)).astype("f4")).resize((2017, 2017), Image.Resampling.BICUBIC)
    q = np.asarray(im)
    return (q + q[::-1, ::-1]) * 0.707107


def folded_headland(x, y, cx, cy, angle, a, b, relief, phase):
    """A bank-attached sandstone mass with stair-stepped, scalloped escarpments."""
    ang = np.deg2rad(angle)
    u = (x - cx) * np.cos(ang) + (y - cy) * np.sin(ang)
    v = -(x - cx) * np.sin(ang) + (y - cy) * np.cos(ang)
    # The edge includes embayments wide enough to drive through, with one end
    # gradually buried in its host table. The strike dips along the broad back.
    u1 = u + 17 * np.sin(v / 71 + phase) + 7 * np.sin(v / 28)
    v1 = v + 24 * np.sin(u / 112 + phase) + 13 * np.sin(u / 44 + phase) + 5 * np.sin(u / 18)
    q = (abs(u1 / a) ** 3.15 + abs(v1 / b) ** 3.15) ** (1 / 3.15)
    edge = (1 - q) * min(a, b)
    back = strath_step((v / b + 0.45) / 1.2)
    fm = 0.55 * (1 - back)
    toe = strath_step((edge + 91) / 104)
    lower = strath_step((edge + 11) / (7 + 54 * back))
    upper = strath_step((edge - 17) / (7 + 43 * back))
    return relief * (0.24 * toe + 0.39 * lower + 0.37 * upper) * (1 - 0.17 * back)


def north_tablelands(x, y, grain):
    # A very gentle continuous divide screens distant ridgelines while preserving
    # open ground on top. The folds sit below and between the later canyon cuts.
    z = 118.0 - 0.000065 * (x * x + y * y)
    z += 2.1 * np.cos((0.92 * x + 0.38 * y) / 183) + 1.45 * np.cos((0.80 * y - 0.20 * x) / 83)
    z += 0.65 * grain
    for sign in (1, -1):
        z += red_crown(sign * x, sign * y)
        z += ocher_head(sign * x, sign * y)
    # An older, wider river occupied three straths on softer shale. Their broad
    # playable tops carry troops between the modern bed and the regional table.
    for sign in (1, -1):
        u, v = sign * x, sign * y
        a = (u + 34 + 0.24 * (v - 600)) / 258
        b = (v - 601 + 17 * np.sin((u + 35) / 83)) / 160
        w = strath_step((1 - np.sqrt(a * a + b * b)) / 0.48)
        lower = 58.5 + 0.019 * u + 0.021 * (v - 600) + 2.4 * np.cos((u + 0.25 * v) / 76)
        z -= w * np.maximum(0, z - lower)
        a = (u - 54 - 0.46 * (v - 241)) / 151
        b = (v - 237) / 134
        w = strath_step((1 - np.sqrt(a * a + b * b)) / 0.58)
        z -= w * np.maximum(0, z - (67.5 + 0.02 * (v - 240) + 0.018 * u))
    w = strath_step((1 - np.sqrt((x / 256) ** 2 + (y / 241) ** 2)) / 0.48)
    z -= w * np.maximum(0, z - (75 + 3 * np.cos((x + 0.2 * y) / 83)))
    return np.maximum(2.5, z)


def river_incision(top, points, noise, tributary=False):
    # Outside bends expose ledges in cross-bedded sandstone. On the inside of
    # the same turn a wider, largely foot-passable gravel ramp replaces the scarp.
    reach = 285 if not tributary else 209
    d, side, s, k = strath_distance(points, reach)
    outer = np.tanh(-side * k * (194 if not tributary else 151))
    face = np.clip(0.49 + 0.49 * outer + 0.17 * side * np.sin(s / 127), 0.03, 1.0)
    if tributary:
        bed = 20.6 + 26 * (1 - strath_step(s / (length(points) + 1))) + 0.6 * np.sin(s / 74)
        floorw = (27 + 5 * np.cos(s / 66)) * (1 - 0.25 * outer)
        height_span = (128 + 11 * np.sin(s / 119)) * (1 - 0.32 * outer)
    else:
        # Opposing outlets drain away from the central island. Heights vary by
        # less than four percent along the wet thalweg.
        y = Y_GRID
        bed = (
            24.5
            - 16.0 * (np.minimum(abs(y), 1030) / 1030) ** 1.28
            + 0.42 * np.cos(s / 109)
            - 12 * strath_step((abs(y) - 838) / 137)
        )
        floorw = (36 + 5 * np.cos(s / 86) + 4 * np.sin(s / 53)) * (1 - 0.30 * outer)
        height_span = (155 + 14 * np.cos(s / 120)) * (1 - 0.32 * outer)
    # Correlated scallops in each successive bed make linked shelves, not nested
    # smooth contour lines. Unconsolidated strips give each bank multiple ramps.
    r = d - floorw
    swales = (np.maximum(0, np.cos(s / 75 + side * 1.6)) ** 7) * (np.maximum(0, 0.65 + 0.35 * np.cos(s / 151)))
    face *= 1 - 0.96 * swales
    width = height_span * (1 + 0.22 * swales)
    # A cut bank has re-entrants and solid spurs on several length scales. These
    # die into the point-bar toe so the meandering riverbed stays continuous.
    folded = (
        13 * np.sin(s / 51 + 2 * side) + 10 * np.sin(s / 24 + side * 1.4) + 3.4 * np.sin(s / 8.8 + 1.7 * side)
    )
    r += folded * face * strath_step((d - floorw + 10) / 48)
    normal = r / width
    smooth = strath_step(normal)
    steps = np.zeros_like(top)
    steps += 0.20 * strath_step((r + 4) / (width * 0.48))
    for i, (loc, fraction) in enumerate(((0.21, 0.19), (0.45, 0.235), (0.69, 0.205), (0.88, 0.17))):
        scallop = (
            6.5 * np.sin(s / (36.0 + i * 6) + i + side)
            + 3.9 * np.sin(s / (13.2 + 2 * i) + side * 1.8)
            + noise * (4.1 + i * 0.7)
        )
        foot = loc * width + scallop
        thick = (4.0 + i * 0.8) + (1 - face) * 12
        steps += fraction * strath_step((r - foot) / thick)
    bank = (1 - face) * smooth + face * steps
    # The stream bed falls toward the thalweg. Gravel bars and crossfall do not
    # intrude into the horizontal bedding on the bluff above them.
    gravel = (0.028 * np.minimum(d, floorw) + 0.009 * np.maximum(0, d - floorw)) * np.exp(-((d / 95) ** 2))
    fall = (
        np.maximum(0, np.sin(s / 43 + side * 0.8) + 0.53 * np.cos(s / 24 - side) + 0.26 * np.sin(s / 12)) * 0.54
    )
    gravel += (
        (2 + 6 * face) * fall * strath_step((d - floorw + 13) / 28) * np.exp(-(((d - floorw - 22) / 31) ** 2))
    )
    relief = np.maximum(0, top - bed)
    return np.minimum(top, bed + gravel + relief * bank)


def strath_rim_foot(x, y):
    """Radius of the continuous local escarpment foot for this world direction."""
    along = np.where(abs(y) > abs(x), np.sign(y) * x, np.sign(x) * y)
    shoulder = 10 * np.sin(along / 103) + 5.5 * np.sin(along / 52 + 0.7) + 2.2 * np.sin(along / 18)
    return 951.0 + shoulder


def strath_rim(z, x, y, grain):
    r = np.maximum(abs(x), abs(y))
    along = np.where(abs(y) > abs(x), np.sign(y) * x, np.sign(x) * y)
    first = strath_rim_foot(x, y)
    wall = 124.0 + 9 * np.sin(along / 118) + 6 * np.cos(along / 51) + 4 * np.sin(along / 24) + 2 * grain
    main_mouth = np.where(abs(y) > abs(x), np.exp(-(((along - 264) / 147.0) ** 2)), 0)
    wall -= 10 * main_mouth
    if_north = np.where(abs(y) >= abs(x), 1.0, 0.0)
    wall += if_north * (
        13.0 * np.exp(-(((along + 185) / 99.0) ** 4)) + 18 * np.exp(-(((along - 508) / 132.0) ** 4))
    )
    wall += (1 - if_north) * 22.0 * np.exp(-(((along + 167) / 94.0) ** 4))
    wall += (1 - if_north) * 8.0 * np.exp(-(((along - 536) / 108.0) ** 4))
    wall = np.clip(np.maximum(wall, z + 48), 101, 150)
    # The lip is an irregular rimrock rather than a straight retaining wall.
    # Its lower scree apron, outboard cliff and capping beds have different strikes.
    outer = strath_step((r - first) / 14)
    apron = strath_step((r - first + 45 + 8 * np.cos(along / 70)) / 47)
    second = strath_step((r - first - 21 - 6 * np.sin(along / 46)) / 10)
    shoulder_height = 6.0 + 8 * (0.5 + 0.5 * np.sin(along / 82))
    crown = np.minimum(150, wall + 6 + 4 * np.sin(along / 69) + 2 * np.cos(along / 24))
    inside = z + shoulder_height * apron
    return inside * (1 - outer) + (wall * (1 - second) + crown * second) * outer


def strath_blur(z, r):
    out = z
    for axis in (0, 1):
        pads = [(0, 0), (0, 0)]
        pads[axis] = (r + 1, r)
        s = np.cumsum(np.pad(out, pads, mode="edge"), axis=axis, dtype=np.float64)
        k = 2 * r + 1
        out = ((s[k:] - s[:-k]) / k if axis == 0 else (s[:, k:] - s[:, :-k]) / k).astype("f4")
    return out


def strath_settle_junctions(z):
    # Where the nearest straight survey segments meet at an acute fork, bank
    # orientation becomes ambiguous. Weather those edges into continuous talus.
    gy, gx = np.gradient(z)
    glitches = ((gx * gx + gy * gy) > 57).astype("f4")
    if not np.any(glitches):
        return z
    influence = strath_step(np.minimum(1, strath_blur(glitches, 14) * 125))
    smooth = strath_blur(strath_blur(z, 9), 6)
    return z + influence * (smooth - z)


def fan_aprons(z, L):
    """Old tributary mouths and large colluvial fans bury selected scarp steps."""
    fans = [
        (54, 809, 5, 154, 93),
        (263, 797, -28, 128, 88),
        (-510, 496, 53, 125, 82),
        (93, 268, -47, 176, 102),
        (-401, 170, -42, 130, 92),
    ]
    wet = np.full(z.shape, 140, "f4")
    for f in L["channels"] + L["tributaries"]:
        for a, b in zip(f["polyline"], f["polyline"][1:]):
            carve_segment(wet, a, b, 19)
    smooth = strath_blur(strath_blur(strath_blur(z, 42), 37), 31)
    weight = np.zeros_like(z)
    for sx, sy, angle, r1, r2 in fans:
        a = np.deg2rad(angle)
        for sign in (1, -1):
            x0, y0 = sign * sx, sign * sy
            sl, x, y = district_window(x0 - r1 - r2, y0 - r1 - r2, x0 + r1 + r2, y0 + r1 + r2)
            u = (x - x0) * np.cos(a) + (y - y0) * np.sin(a)
            v = -(x - x0) * np.sin(a) + (y - y0) * np.cos(a)
            t = np.sqrt((u / r1) ** 2 + (v / r2) ** 2)
            np.maximum(weight[sl], strath_step((1.14 - t) / 0.46), out=weight[sl])
    z += weight * strath_step(wet / 39) * (smooth - z)


def mesa_smooth(t):
    return strath_step(t)


def strath_routes():
    # These are example drives through naturally open terrain. They follow the
    # measured 40 m walking strips and the actual lower portals of both crossings.
    west = curve(
        [
            (204, 820),
            (88, 752),
            (96, 630),
            (73, 616),
            (25, 619),
            (-48, 624),
            (-138, 610),
            (-271, 556),
            (-345, 545),
            (-387, 545),
            (-439, 545),
            (-511, 559),
            (-531, 535),
            (-527, 515),
            (-504, 502),
            (-558, 448),
            (-635, 299),
            (-694, 156),
            (-704, -507),
            (-683, -673),
            (-664, -744),
            (-619, -769),
            (-448, -768),
            (-300, -792),
            (-204, -820),
        ],
        48,
    )
    lower = curve(
        [
            (204, 820),
            (140, 700),
            (136, 672),
            (268, 488),
            (320, 444),
            (320, 396),
            (320, 352),
            (202, 311),
            (136, 324),
            (69, 320),
            (24, 261),
            (16, 140),
            (0, 0),
        ],
        43,
    )
    return west, lower


def tilted_rail_bench():
    return [[-569, 478], [-450, 382], [-407, 268], [-382, 128], [-357, 20], [-381, -105]]


def draw_routes(L):
    west, low = strath_routes()

    def add(g, id, mate, name, p, why):
        L[g].append(dict(id=id, mirror_id=mate, name=name, polyline=xy(p), width_m=52, height_m=0, purpose=why))

    add(
        "lanes",
        "west",
        "east",
        "West bench",
        west,
        "Reach the high shoulder or descend a tributary into the main canyon.",
    )
    add(
        "lanes",
        "east",
        "west",
        "East bench",
        -west[::-1],
        "Trade across the big bend from the rim; the gravel ramps give several routes back down.",
    )
    main = np.r_[low, -low[-2::-1]]
    add(
        "lanes",
        "middle",
        "middle",
        "Copperwash",
        main,
        "Follow the wet floor, rotate under the old crossing or use the inside gravel bank.",
    )
    for key, title, p in [
        (
            "cattle",
            "Willow confluence",
            [(-475, 552), (-356, 537), (-244, 569), (-191, 596), (-52, 616), (91, 600), (152, 584)],
        ),
        (
            "pilgrim",
            "Bedding shoulder",
            [(96, 324), (12, 312), (-80, 264), (-168, 204), (-240, 176), (-255, 150), (-234, 122), (-158, 75)],
        ),
    ]:
        for s, tag, mate in [(1, "W", "E"), (-1, "E", "W")]:
            add(
                "connectors",
                key + tag,
                key + mate,
                title,
                curve(s * np.asarray(p), 48),
                "Cross between the canyon bed, its lower shelf and the upper country.",
            )
    for sign, tag in [(1, "A"), (-1, "B")]:
        center = sign * np.array(SPAWN)
        slots = [
            xy(center + sign * np.array([i * 17 - 25.5 + (4 if j else 0), j * 17 - 8.5]))
            for j in range(2)
            for i in range(4)
        ]
        waypoint(
            L,
            "spawns",
            tag,
            "North aprons" if sign > 0 else "South aprons",
            center,
            "Deploy on a broad fan above the upper reach.",
            slots_xy=slots,
            radius_m=45,
        )
    for id, name, p, why in [
        (
            "tooth",
            "Copper Elbow",
            (277, 446),
            "Close the range around the bluff at the outer bend. The cut bank screens fire from upstream.",
        ),
        (
            "grade",
            "Redbank Grade",
            redbank_grade()[1],
            "A remnant of the ore route lies across a broad upper landing.",
        ),
        (
            "ford",
            "Willow Confluence",
            (159, 589),
            "The main wash meets a sandy tributary and a walkable inside point bar.",
        ),
        (
            "kestrel",
            "Red Crown",
            (-346, 266),
            "The long bedding plane overlooks the tributary and the central island.",
        ),
        ("fan", "Ocher Head", (501, 526), "A linked sandstone headland overlooks two turns of the river."),
        (
            "shelf",
            "Shale Stair",
            (-597, 717),
            "Lead the off-angle push across alternating shale slopes and sandstone steps.",
        ),
    ]:
        for s, tag in [(1, "I"), (-1, "II")]:
            waypoint(L, "landmarks", id + tag, name + " " + tag, s * np.array(p), why)
    p0, p1 = strath_thalweg()
    side = strath_sidewater()
    L["channels"] = [
        dict(
            id="strath_" + q,
            name="Copperwash",
            polyline=xy(p),
            width_m=24,
            height_m=0,
            purpose="Main seasonal thalweg through the open bed and around its bedrock island.",
        )
        for q, p in [("north", p0), ("south", p1)]
    ]
    L["tributaries"] = [
        dict(
            id="side_" + str(s),
            name="Willow Draw",
            polyline=xy(s * side),
            width_m=18,
            height_m=0,
            purpose="A subsidiary dry canyon joins the main channel at Willow Confluence.",
        )
        for s in (1, -1)
    ]


def mesa_route_distance(L):
    road = np.full((2017, 2017), 500, np.float32)
    for f in L["lanes"] + L["connectors"]:
        for a, b in zip(f["polyline"], f["polyline"][1:]):
            carve_segment(road, a, b, 85)
    return road + 85


def sill_trestle():
    """Ore trestle span, soffit and deck landings across the main river."""
    return dict(
        id="sill",
        name="Sill Trestle",
        xy=[320, 397],
        axis=0,
        begin=211,
        end=383,
        deck=49.0,
        bottom=44.0,
        width=33.0,
        route="middle",
    )


def blind_arch():
    """Natural rock bridge crossing the subsidiary wash."""
    return dict(
        id="arch",
        name="Blind Arch",
        xy=[-387, 545],
        axis=1,
        begin=484,
        end=616,
        deck=55.0,
        bottom=50.5,
        width=36.0,
        route="west",
    )


def rail_crossings():
    return [sill_trestle(), blind_arch()]


def bedding_abutments(z):
    for f in rail_crossings():
        for side in (1, -1):
            axes = np.eye(2)
            along = axes[f["axis"]]
            across = axes[1 - f["axis"]]
            origin = side * np.asarray(f["xy"])
            for e, outer in ((f["begin"], -1), (f["end"], 1)):
                tip = origin * across + side * e * along
                sl, x, y = district_window(*(tip - 104), *(tip + 104))
                u = ((x - tip[0]) * along[0] + (y - tip[1]) * along[1]) * side * outer
                v = (x - tip[0]) * across[0] + (y - tip[1]) * across[1]
                # Leave the center of the stream intact. Farther out, the landing
                # returns gradually to the tilted stone shelf along both shoulders.
                w = strath_step((u + 28) / 20) * strath_step((83 - u) / 53) * strath_step((63 - abs(v)) / 36)
                target = f["deck"] + 0.18 + 0.075 * np.maximum(0, u - 24)
                z[sl] += w * (target - z[sl])


def build_canyons(L):
    x, y = X_GRID, Y_GRID
    grain = strath_noise(SEED + 29, 87)
    top = north_tablelands(x, y, grain)
    master = np.asarray(L["channels"][0]["polyline"])
    side = np.asarray(L["tributaries"][0]["polyline"])
    main_cut = river_incision(top, master, grain)
    side_cut = river_incision(top, side, grain, True)
    z = np.minimum.reduce([top, main_cut, main_cut[::-1, ::-1], side_cut, side_cut[::-1, ::-1]])
    z = strath_settle_junctions(z)
    # Differential weathering adds metre-scale slough on the scree, keeping the
    # wetted bottom and bank-top formations intact.
    z += 0.21 * strath_noise(SEED + 36, 179)
    fan_aprons(z, L)
    bedding_abutments(z)
    z = strath_rim(z, x, y, grain)
    # Paired scour holes mark the local height datum at the mouth of the wash.
    for sign in (1, -1):
        z -= 4.8 * np.exp(-(((x - sign * 239) / 20.0) ** 2 + ((y - sign * 922) / 22.0) ** 2))
    z = erosion(z)
    z = (z + z[::-1, ::-1]) * 0.5
    return np.clip(z, 0, 150).astype("f4")


def finish_canyon_landmarks(L, z):
    for r in L["channels"] + L["tributaries"]:
        r["height_m"] = round(sample_z(z, r["polyline"][len(r["polyline"]) // 2]), 3)
    for f in rail_crossings():
        along = np.eye(2)[f["axis"]]
        across = np.eye(2)[1 - f["axis"]]
        for sign, suf in ((1, "N"), (-1, "S")):
            c = sign * np.array(f["xy"])
            a = sign * f["begin"] * along + c * across
            b = sign * f["end"] * along + c * across
            bounds = np.r_[
                np.minimum(a, b) - across * f["width"] * 0.5, np.maximum(a, b) + across * f["width"] * 0.5
            ]
            upper = xy(
                [a - 17 * along * sign, a + 3 * along * sign, c, b - 3 * along * sign, b + 17 * along * sign]
            )
            lower = xy([c - 53 * across, c, c + 53 * across])
            rid = f["route"] if sign == 1 or f["route"] == "middle" else "east"
            item = waypoint(
                L,
                "bridges_overhangs",
                f["id"] + suf,
                f["name"],
                c,
                "Move across the cap or follow the lower river beneath it.",
                route_id=rid,
                geometry="solid_rock_or_trestle_box",
                bounds_xy=xy(bounds),
                top_m=f["deck"],
                bottom_m=f["bottom"],
                upper_path=upper,
                lower_path=lower,
                upper_path_xy=upper,
                lower_path_xy=lower,
                walkable_deck=True,
            )
            item["height_m"] = f["deck"]
            waypoint(
                L,
                "chokepoints",
                f["id"] + "_portal" + suf,
                f["name"] + " portal",
                c,
                "The river passes between two exposed sandstone abutments under the higher crossing.",
            )
    L["rail_traces"] = []
    for name, pts in [("grade", redbank_grade()), ("sill", [[375, 396], [420, 393], [483, 373]])]:
        for s in (1, -1):
            p = np.array(pts) * s
            L["rail_traces"].append(
                dict(
                    id=name + str(s),
                    name="Abandoned ore grade",
                    polyline=xy(p),
                    height_m=round(sample_z(z, p[0]), 3),
                    cosmetic_only=True,
                    purpose="Broken rails extend into a cut in the upper bench.",
                )
            )
    return L


import numpy as np


def _sight_height(z, r, c):
    """Terrain triangulated along each heightmap cell's NW-SE diagonal."""
    ri = np.clip(np.floor(r).astype(np.int32), 0, z.shape[0] - 2)
    ci = np.clip(np.floor(c).astype(np.int32), 0, z.shape[1] - 2)
    v = r - ri
    u = c - ci
    return (
        z[ri, ci] * (1 - np.maximum(u, v))
        + z[ri + 1, ci] * np.maximum(0, v - u)
        + z[ri, ci + 1] * np.maximum(0, u - v)
        + z[ri + 1, ci + 1] * np.minimum(u, v)
    )


def _sight_box_hit(starts, deltas, lower, upper):
    """Exact 3D segment/closed-box slab test, including parallel rays."""
    entry = np.zeros(starts.shape[1])
    leave = np.ones_like(entry)
    valid = np.ones(len(entry), dtype=bool)
    for origin, delta, low, high in zip(starts, deltas, lower, upper):
        parallel = delta == 0
        valid &= ~parallel | ((low <= origin) & (origin <= high))
        denom = np.where(parallel, 1, delta)
        a = (low - origin) / denom
        b = (high - origin) / denom
        entry = np.maximum(entry, np.where(parallel, -np.inf, np.minimum(a, b)))
        leave = np.minimum(leave, np.where(parallel, np.inf, np.maximum(a, b)))
    return valid & (entry <= leave)


def sight_pair_visible(z, a_xy, b_xy, roofs=(), eye_m=12.29):
    """Exact eye-level sight for an arbitrary pair, including fractional XY."""
    half = (len(z) - 1) / 2
    ax, ay = map(float, a_xy)
    bx, by = map(float, b_xy)
    r0, c0, dr, dc = half - ay, half + ax, ay - by, bx - ax
    h0 = float(_sight_height(z, r0, c0)) + eye_m
    h1 = float(_sight_height(z, r0 + dr, c0 + dc)) + eye_m
    splits = []
    for start, delta in ((r0, dr), (c0, dc), (r0 - c0, dr - dc)):
        if delta:
            lo, hi = sorted((start, start + delta))
            edges = np.arange(np.floor(lo) + 1, np.ceil(hi), dtype=float)
            splits.append((edges - start) / delta)
    if splits:
        t = np.unique(np.concatenate(splits))
        surface = _sight_height(z, r0 + dr * t, c0 + dc * t)
        if np.any(surface >= h0 + (h1 - h0) * t - 1e-8):
            return False
    for roof in roofs:
        xmin, ymin, xmax, ymax = roof["bounds_xy"]
        if _sight_box_hit(
            np.array([[ax], [ay], [h0]]),
            np.array([[bx - ax], [by - ay], [h1 - h0]]),
            (xmin, ymin, roof["bottom_m"]),
            (xmax, ymax, roof["top_m"]),
        )[0]:
            return False
    return True


def sight_audit(z, occupiable, roofs, deck_levels=None, eye_m=12.29):
    """Exhaustive unordered pairs of occupied 50 m grid positions at the requested eye height."""
    half = (len(z) - 1) // 2
    axis = np.arange(-half // 50 * 50, half + 1, 50)
    axis = axis[np.abs(axis) <= half]
    yy, xx = np.meshgrid(axis[::-1], axis, indexing="ij")
    allowed = occupiable[half - yy, half + xx]
    x, y = xx[allowed].astype(np.int32), yy[allowed].astype(np.int32)
    r, c = half - y, half + x
    base_observers = len(x)
    eye = z[r, c].astype(float) + eye_m
    if deck_levels is not None:
        allowed = np.isfinite(deck_levels[half - yy, half + xx])
        extra_x, extra_y = xx[allowed].astype(np.int32), yy[allowed].astype(np.int32)
        rr, cc = half - extra_y, half + extra_x
        take = deck_levels[rr, cc] > z[rr, cc] + 0.02
        x = np.r_[x, extra_x[take]]
        y = np.r_[y, extra_y[take]]
        eye = np.r_[eye, deck_levels[rr[take], cc[take]].astype(float) + eye_m]
        r, c = half - y, half + x
    i, j = np.triu_indices(len(eye), 1)
    dx, dy = x[j] - x[i], y[j] - y[i]
    dd = np.hypot(dx.astype(float), dy)
    dr, dc = -dy, dx
    dz = eye[j] - eye[i]
    live = np.flatnonzero(dd > 0).astype(np.int32)

    # Any positive intersection suffices to reject a ray. Widely spaced
    # early tests save work without discarding unsampled clear sightlines.
    for denom in (2, 4, 8, 16):
        for numerator in range(1, denom, 2):
            t = numerator / denom
            origin = i[live]
            ground = _sight_height(z, r[origin] + dr[live] * t, c[origin] + dc[live] * t)
            live = live[ground < eye[origin] + dz[live] * t - 1e-8]

    for roof in roofs:
        xmin, ymin, xmax, ymax = roof["bounds_xy"]
        origin = i[live]
        starts = np.stack((x[origin], y[origin], eye[origin]))
        deltas = np.stack((dx[live], dy[live], dz[live]))
        hit = _sight_box_hit(starts, deltas, (xmin, ymin, roof["bottom_m"]), (xmax, ymax, roof["top_m"]))
        live = live[~hit]

    # The difference between the sight ray and triangulated ground is affine
    # within a triangle. Checking every crossed grid edge and diagonal is
    # exact for this surface. Rays with the same offset share edge fractions.
    visible = np.zeros(len(i), dtype=bool)
    keys = dr[live] * (4 * half + 1) + dc[live]
    order = np.argsort(keys, kind="stable")
    for group in np.split(live[order], np.flatnonzero(np.diff(keys[order])) + 1):
        if not len(group):
            continue
        rr, cc = int(dr[group[0]]), int(dc[group[0]])
        lengths = {abs(rr), abs(cc), abs(rr - cc)} - {0}
        t = np.unique(np.concatenate([np.arange(1, n, dtype=float) / n for n in lengths]))
        for start in range(0, len(group), 40):
            ids = group[start : start + 40]
            origin = i[ids]
            ground = _sight_height(z, r[origin, None] + rr * t, c[origin, None] + cc * t)
            ray = eye[origin, None] + dz[ids, None] * t
            visible[ids] = ~np.any(ground >= ray - 1e-8, axis=1)

    vis = np.flatnonzero(visible)
    peak = np.zeros(len(x))
    np.maximum.at(peak, i[vis], dd[vis])
    np.maximum.at(peak, j[vis], dd[vis])

    # Terrain and a traverse on top of a bridge can share an XY sample. Name
    # each pose explicitly so the over-limit list and screenshots can reproduce it.
    layers = ["terrain"] * base_observers
    for q in range(base_observers, len(x)):
        matching = [
            roof
            for roof in roofs
            if roof["bounds_xy"][0] <= x[q] <= roof["bounds_xy"][2]
            and roof["bounds_xy"][1] <= y[q] <= roof["bounds_xy"][3]
            and abs(roof["top_m"] + eye_m - eye[q]) < 0.025
        ]
        layers.append("deck/" + matching[0]["id"] if matching else "upper deck")

    def endpoints(k):
        a, b = i[k], j[k]
        return {
            "a_xy": [int(x[a]), int(y[a])],
            "b_xy": [int(x[b]), int(y[b])],
            "a_layer": layers[a],
            "b_layer": layers[b],
            "a_eye_z_m": round(float(eye[a]), 3),
            "b_eye_z_m": round(float(eye[b]), 3),
            "distance_m": round(float(dd[k]), 3),
            "eye_to_eye_distance_m": round(float(np.hypot(dd[k], dz[k])), 3),
        }

    examples = {}
    for label, lo, hi in (
        ("brawl", 0, 199.999),
        ("trade", 300, 500),
        ("long", 600, 900),
    ):
        candidates = vis[(lo <= dd[vis]) & (dd[vis] <= hi)]
        if len(candidates):
            examples[label] = endpoints(candidates[np.argmax(dd[candidates])])

    bins = [0, 200, 300, 500, 600, np.nextafter(900.0, np.inf), np.inf]
    return {
        "eye_height_m": float(eye_m),
        "method": f"Every unordered pair of occupiable 50 m grid nodes. Horizontal distance. Eyes stand {eye_m:g} m above final terrain or an upper crossing surface. Deck and bed poses are independently sampled. Exact intersections with all crossed NW-SE terrain triangles and solid roof boxes. No distance cutoff.",
        "terrain_observers": base_observers,
        "elevated_deck_observers": int(len(x) - base_observers),
        "observer_count": len(x),
        "pair_count": len(i),
        "visible_pair_count": len(vis),
        "max_m": round(float(peak.max(initial=0)), 3),
        "visible_pairs_over_600_count": int(np.count_nonzero(dd[vis] > 600)),
        "histogram": {
            "labels": ["0–<200", "200–<300", "300–<500", "500–<600", "600–900", ">900"],
            "counts": np.histogram(peak, bins=bins)[0].tolist(),
        },
        "visible_pair_histogram": {
            "labels": ["0–<200", "200–<300", "300–<500", "500–<600", "600–900", ">900"],
            "counts": np.histogram(dd[vis], bins=bins)[0].tolist(),
        },
        "percentiles_m": (
            {str(q): round(float(np.percentile(peak, q)), 3) for q in (50, 75, 90, 95, 100)}
            if len(peak)
            else {}
        ),
        "over_900": [endpoints(k) for k in vis[dd[vis] > 900]],
        "examples": examples,
        "observer_layers": layers,
        "longest_pair": endpoints(vis[int(np.argmax(dd[vis]))]) if len(vis) else None,
        "pairs_over_900_by_surface": {
            kind: int(np.count_nonzero((dd[vis] > 900) & selector))
            for kind, selector in (
                (
                    "terrain_to_terrain",
                    (i[vis] < base_observers) & (j[vis] < base_observers),
                ),
                (
                    "terrain_to_deck",
                    (i[vis] < base_observers) & (j[vis] >= base_observers),
                ),
                (
                    "deck_to_deck",
                    (i[vis] >= base_observers) & (j[vis] >= base_observers),
                ),
            )
        },
        "max_by_observer": [[int(a), int(b), round(float(h), 3)] for a, b, h in zip(x, y, peak)],
    }


"""Navigation and footprint checks. All row indices increase southwards."""
from functools import lru_cache
from heapq import heappop, heappush
from math import ceil, floor, hypot, sqrt

import numpy as np


def nav_slope(z):
    """Slope angle in degrees from 1 m finite differences on the delivered raster."""
    dy, dx = np.gradient(z)
    return np.rad2deg(np.arctan(np.hypot(dx, dy))).astype(np.float32)


def nav_clear(slope, radius=2.5):
    """Accept a cell only if the mech's circular base clears every blocked pixel."""
    good = slope <= 47.9
    h, w = good.shape
    pad = ceil(radius + 0.5)
    padded = np.pad(good, pad, constant_values=False)
    clear = good.copy()
    for dy in range(-pad, pad + 1):
        for dx in range(-pad, pad + 1):
            # Treat blocked cells as closed 1 m squares, including their corners.
            if hypot(max(abs(dy) - 0.5, 0), max(abs(dx) - 0.5, 0)) <= radius:
                clear &= padded[pad + dy : pad + dy + h, pad + dx : pad + dx + w]
    return clear


def nav_rc(shape, xy):
    return round((shape[0] - 1) / 2 - xy[1]), round((shape[1] - 1) / 2 + xy[0])


def nav_xy(shape, rc):
    return [int(rc[1] - (shape[1] - 1) // 2), int((shape[0] - 1) // 2 - rc[0])]


def nav_regions(clear, seed_groups):
    """Label four-connected horizontal runs without a Python loop over every pixel."""
    h, w = clear.shape
    padded = np.pad(clear, ((0, 0), (1, 1)))
    rows, starts = np.where(padded[:, 1:] & ~padded[:, :-1])
    _, stops = np.where(padded[:, :-1] & ~padded[:, 1:])  # exclusive
    offsets = np.r_[0, np.cumsum(np.bincount(rows, minlength=h))]
    parent = list(range(len(rows)))

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    for r in range(1, h):
        a, b = int(offsets[r - 1]), int(offsets[r])
        end_a, end_b = b, int(offsets[r + 1])
        while a < end_a and b < end_b:
            if starts[a] < stops[b] and starts[b] < stops[a]:
                parent[root(b)] = root(a)
            if stops[a] < stops[b]:
                a += 1
            else:
                b += 1
    roots = np.fromiter((root(i) for i in range(len(rows))), np.int32, count=len(rows))
    masks = []
    for seeds in seed_groups:
        ids = set()
        for r, c in seeds:
            if 0 <= r < h and 0 <= c < w and clear[r, c]:
                lo, hi = offsets[r : r + 2]
                j = lo + np.searchsorted(stops[lo:hi], c, side="right")
                ids.add(roots[j])
        selected = np.flatnonzero(np.isin(roots, list(ids)))
        diff = np.zeros((h, w + 1), dtype=np.int8)
        diff[rows[selected], starts[selected]] = 1
        diff[rows[selected], stops[selected]] = -1
        masks.append(np.cumsum(diff[:, :-1], axis=1, dtype=np.int8) != 0)
    return masks


@lru_cache(maxsize=256)
def nav_supercover(dr, dc):
    """All closed raster cells intersected by a chord, including exact corner ties."""
    events = {0.0, 1.0}
    for delta in [abs(dr), abs(dc)]:
        events.update((a + 0.5) / delta for a in range(delta))
    times = sorted(events)
    samples = times + [(a + b) / 2 for a, b in zip(times, times[1:])]
    touched = set()
    for t in samples:
        ry, cx = 0.5 + t * dr, 0.5 + t * dc
        for r in {floor(ry - 1e-10), floor(ry + 1e-10)}:
            for c in {floor(cx - 1e-10), floor(cx + 1e-10)}:
                touched.add((r, c))
    return sorted(touched)


@lru_cache(maxsize=256)
def nav_profile(dr, dc):
    """Exact breakpoints across the NW-SE triangles used by the sightline solver."""
    length = hypot(dr, dc)
    # Within each triangle, surface height is affine along the line. Adding
    # the <=1 m uniform stations also makes the sampling specification explicit.
    axes = {abs(dr), abs(dc), abs(dr - dc), max(1, ceil(length))} - {0}
    times = sorted({a / n for n in axes for a in range(1, n + 1)})
    prev, samples = 0.0, []
    for t in times:
        y, x = dr * t, dc * t
        iy, ix = floor(y), floor(x)
        fy, fx = y - iy, x - ix
        terms = [
            (iy, ix, 1 - max(fy, fx)),
            (iy + 1, ix, max(0, fy - fx)),
            (iy, ix + 1, max(0, fx - fy)),
            (iy + 1, ix + 1, min(fy, fx)),
        ]
        samples.append(((t - prev) * length, [(r, c, w) for r, c, w in terms if w > 0]))
        prev = t
    return samples


def nav_chord_cost(z, clear, start_rc, end_rc):
    """Continuous 3D path cost with an explicit footprint check on all touched cells."""
    r, c = start_rc
    dr, dc = end_rc[0] - r, end_rc[1] - c
    if not all(clear[r + y, c + x] for y, x in nav_supercover(dr, dc)):
        return float("inf")
    profiles = nav_profile(dr, dc)
    prev = float(z[r, c])
    total = 0.0
    for step_m, terms in profiles:
        here = sum(float(z[r + y, c + x]) * w for y, x, w in terms)
        total += hypot(step_m, here - prev)
        prev = here
    return total


def nav_build_graph(z, clear, stride=4):
    """16 directions on a 4 m decision lattice, clearance verified on the full 1 m grid."""
    h, w = z.shape
    nh, nw = (h - 1) // stride + 1, (w - 1) // stride + 1
    edges = []
    for dy, dx in [(0, 1), (1, 0), (1, 1), (1, -1), (2, 1), (2, -1), (1, 2), (1, -2)]:
        dr, dc = dy * stride, dx * stride
        y0, y1 = max(0, -dy), min(nh, nh - dy)
        x0, x1 = max(0, -dx), min(nw, nw - dx)

        def shifted(array, ry, cx):
            return array[
                y0 * stride + ry : y1 * stride + ry : stride, x0 * stride + cx : x1 * stride + cx : stride
            ]

        ok = np.ones((y1 - y0, x1 - x0), dtype=bool)
        for ry, cx in nav_supercover(dr, dc):
            ok &= shifted(clear, ry, cx)
        profiles = nav_profile(dr, dc)
        length = np.zeros(ok.shape, dtype=np.float32)
        prev = shifted(z, 0, 0)
        for step_m, terms in profiles:
            here = sum(shifted(z, ry, cx) * np.float32(wgt) for ry, cx, wgt in terms)
            length += np.hypot(step_m, here - prev)
            prev = here
        length[~ok] = np.inf
        arr = np.full((nh, nw), np.inf, dtype=np.float32)
        arr[y0:y1, x0:x1] = length
        rev = np.full((nh, nw), np.inf, dtype=np.float32)
        rev[y0 + dy : y1 + dy, x0 + dx : x1 + dx] = length
        edges.extend([(dy * nw + dx, arr.ravel()), (-dy * nw - dx, rev.ravel())])
    return stride, nh, nw, edges


def nav_end_links(z, clear, rc, graph):
    stride, nh, nw, _ = graph
    r, c = rc
    if not clear[r, c]:
        return {}
    if r % stride == 0 and c % stride == 0:
        return {(r // stride) * nw + c // stride: 0.0}
    links = {}
    for reach in [1, 2, 3]:
        for a in range(max(0, r // stride - reach + 1), min(nh, r // stride + reach + 1)):
            for b in range(max(0, c // stride - reach + 1), min(nw, c // stride + reach + 1)):
                d = nav_chord_cost(z, clear, rc, (a * stride, b * stride))
                if np.isfinite(d):
                    links[a * nw + b] = d
        if links:
            break
    return links


def nav_deck_links(z, foot, graph, roofs):
    """Add a separate navigation lattice over each solid deck and join it to both banks."""
    stride, nh, nw, _ = graph
    extra = {}
    poses = {}
    for roof in roofs:
        x0, y0, x1, y1 = roof["bounds_xy"]
        r0, c0 = nav_rc(z.shape, (x0 - 16, y1 + 16))
        r1, c1 = nav_rc(z.shape, (x1 + 16, y0 - 16))
        r0 = (r0 // stride) * stride
        c0 = (c0 // stride) * stride
        sl = np.s_[r0 : r1 + 1, c0 : c1 + 1]
        p = z[sl].copy()
        yy = (z.shape[0] - 1) // 2 - np.arange(r0, r1 + 1)[:, None]
        xx = np.arange(c0, c1 + 1)[None, :] - (z.shape[1] - 1) // 2
        deck = (xx >= x0) & (xx <= x1) & (yy >= y0) & (yy <= y1)
        p[deck] = np.maximum(p[deck], roof["top_m"])
        passable = nav_clear(nav_slope(p))
        _, h, w, edges = nav_build_graph(p, passable, stride)
        offset = nh * nw + len(poses)
        local_ids = {}
        for u, v in np.argwhere(passable[::stride, ::stride]):
            k = int(u) * w + int(v)
            node = offset + len(local_ids)
            local_ids[k] = node
            rr, cc = int(u) * stride, int(v) * stride
            r, c = r0 + rr, c0 + cc
            poses[node] = (r, c, float(p[rr, cc]))
            extra[node] = []
            if foot[r, c] and abs(float(z[r, c] - p[rr, cc])) < 0.03:
                ground = (r // stride) * nw + c // stride
                extra[node].append((ground, 0.0))
                extra.setdefault(ground, []).append((node, 0.0))
        for k, node in local_ids.items():
            for delta, values in edges:
                if np.isfinite(values[k]) and k + delta in local_ids:
                    extra[node].append((local_ids[k + delta], float(values[k])))
    return extra, poses


def nav_path(z, clear, start_xy, end_xy, graph=None, layers=None):
    """A* minimizes sampled terrain-surface distance, including exact endpoint connectors."""
    if graph is None:
        graph = nav_build_graph(z, clear)
    stride, nh, nw, edges = graph
    source, target = nav_rc(z.shape, start_xy), nav_rc(z.shape, end_xy)
    starts = nav_end_links(z, clear, source, graph)
    goals = nav_end_links(z, clear, target, graph)
    score = dict(starts)
    parents = {}
    queue = []

    extra, poses = layers or ({}, {})

    def position(idx):
        if idx in poses:
            return poses[idx]
        iy, ix = divmod(idx, nw)
        r, c = iy * stride, ix * stride
        return r, c, float(z[r, c])

    def lower_bound(idx):
        r, c, elevation = position(idx)
        return sqrt((r - target[0]) ** 2 + (c - target[1]) ** 2 + (elevation - float(z[target])) ** 2)

    for idx, cost in starts.items():
        heappush(queue, (cost + lower_bound(idx), cost, idx))
    best = float("inf")
    final = None
    while queue and goals:
        bound, g, idx = heappop(queue)
        if bound >= best:
            break
        if g > score[idx]:
            continue
        if idx in goals and g + goals[idx] < best:
            final, best = idx, g + goals[idx]
        neighbors = list(extra.get(idx, ()))
        if idx < nh * nw:
            neighbors.extend(
                (idx + offset, weights[idx]) for offset, weights in edges if np.isfinite(weights[idx])
            )
        for j, cost in neighbors:
            candidate = g + float(cost)
            if candidate < score.get(j, float("inf")):
                score[j] = candidate
                parents[j] = idx
                heappush(queue, (candidate + lower_bound(j), candidate, j))
    if final is None:
        return {"reachable": False, "points_xy": []}
    indices = [final]
    while indices[-1] in parents:
        indices.append(parents[indices[-1]])
    grid_nodes = [position(i)[:2] for i in reversed(indices)]
    nodes = [source, *grid_nodes, target]
    planar = 0.0
    compact = [nodes[0]]
    last_direction = None
    for a, b in zip(nodes, nodes[1:]):
        dr, dc = b[0] - a[0], b[1] - a[1]
        if dr or dc:
            planar += hypot(dr, dc)
            unit = int(np.gcd(abs(dr), abs(dc)))
            direction = (dr // unit, dc // unit)
            if direction == last_direction:
                compact[-1] = b
            else:
                compact.append(b)
            last_direction = direction
    return {
        "reachable": True,
        "length_planar_m": round(planar, 3),
        "length_3d_m": round(best, 3),
        "time_s": round(best / 22.5, 3),
        "points_xy": [nav_xy(z.shape, rc) for rc in compact],
    }


def nav_overheads(z, clear, roofs, radius=2.5, body_height=14.38):
    """Remove cells whose swept hull intersects the solid underside of a roof."""
    for roof in roofs:
        x0, y0, x1, y1 = roof["bounds_xy"]
        r0, c0 = nav_rc(z.shape, (floor(x0 - radius), ceil(y1 + radius)))
        r1, c1 = nav_rc(z.shape, (ceil(x1 + radius), floor(y0 - radius)))
        sl = np.s_[max(0, r0) : r1 + 1, max(0, c0) : c1 + 1]
        clear[sl] &= (z[sl] + body_height < roof["bottom_m"]) | (z[sl] >= roof["top_m"])
    return clear


def navigation_audit(z, spawn_xy, shelf_xy=(), extra_jet_xy=(), roofs=()):
    slope = nav_slope(z)
    clear = nav_overheads(z, nav_clear(slope), roofs)
    spawns = [nav_rc(z.shape, xy) for xy in spawn_xy]
    shelves = [nav_rc(z.shape, xy) for xy in shelf_xy]
    extras = [nav_rc(z.shape, xy) for xy in extra_jet_xy]
    foot, occupiable = nav_regions(clear, [[spawns[0]], [spawns[0], *shelves, *extras]])
    graph = nav_build_graph(z, foot)
    layers = nav_deck_links(z, foot, graph, roofs)
    endpoints = [
        ("A_to_center", spawn_xy[0], (0, 0), 35, 50),
        ("B_to_center", spawn_xy[1], (0, 0), 35, 50),
        ("A_to_B", spawn_xy[0], spawn_xy[1], 70, 100),
    ]
    routes = {}
    for label, start, end, lo, hi in endpoints:
        route = nav_path(z, foot, start, end, graph, layers)
        route["passes_time"] = route["reachable"] and lo <= route["time_s"] <= hi
        route["target_seconds"] = [lo, hi]
        routes[label] = route
    shelf_check = [
        {
            "xy": nav_xy(z.shape, rc),
            "standable": bool(clear[rc]),
            "foot_reachable": bool(foot[rc]),
            "slope_deg": round(float(slope[rc]), 2),
        }
        for rc in shelves
    ]
    report = {
        "walkable_pct": round(float(100 * np.mean(slope <= 47.9)), 3),
        "comfortable_pct": round(float(100 * np.mean(slope <= 35)), 3),
        "capsule_clear_pct": round(float(100 * np.mean(clear)), 3),
        "foot_connected_pct": round(float(100 * np.mean(foot)), 3),
        "foot_or_jet_pct": round(float(100 * np.mean(occupiable)), 3),
        "spawn_slopes_deg": [round(float(slope[rc]), 2) for rc in spawns],
        "center_slope_deg": round(float(slope[nav_rc(z.shape, (0, 0))]), 2),
        "shelf_connectivity": shelf_check,
        "routes": routes,
        "method": "16-heading A* on a 4 m lattice with independent over-deck paths joined to their banks. Every chord checks every intersected 1 m footprint cell; closed blocked cells are dilated 2.5 m. Travel time uses terrain-surface length across every intersected NW-SE triangle at <=1 m / 22.5 m/s, from rest acceleration excluded. Overhead boxes require 14.38 m of hull clearance. Area percentages use all 2017 x 2017 vertices. Foot connectivity uses four-neighbor propagation.",
    }
    report["passes"] = bool(
        all(r["passes_time"] for r in routes.values())
        and all(r["standable"] and not r["foot_reachable"] for r in shelf_check)
    )
    return slope, clear, foot, occupiable, report


def nav_corridor(z, slope, points_xy, radius_m=20):
    """Minimum continuous distance from the lane to closed, blocked 1 m cells.

    A blocked square and a segment attain their minimum distance at a segment
    endpoint or square corner, or touch. Check all three, including exact ties.
    Report the two-sided width certified around the author's line, capped at target.
    """
    blocked = slope > 47.9
    h, w = z.shape
    pts = np.asarray(points_xy, dtype=float)
    path = pts * [1.0, -1.0] + [(w - 1) / 2, (h - 1) / 2]  # column, row
    best = float(radius_m)
    pin = None
    for a, b in zip(path, path[1:]):
        delta = b - a
        length2 = float(delta @ delta)
        if length2 == 0:
            continue
        for p in (a, b):
            edge = min(p[0], w - 1 - p[0], p[1], h - 1 - p[1])
            if edge < best:
                best, pin = max(0.0, edge), p
        lo = np.maximum(0, np.floor(np.minimum(a, b) - best - 0.5).astype(int))
        hi = np.minimum([w, h], np.ceil(np.maximum(a, b) + best + 0.5).astype(int) + 1)
        rr, cc = np.where(blocked[lo[1] : hi[1], lo[0] : hi[0]])
        if not len(rr):
            continue
        centers = np.stack([cc + lo[0], rr + lo[1]], axis=1)
        lower, upper = centers - 0.5, centers + 0.5
        enter = np.zeros(len(rr))
        leave = np.ones(len(rr))
        for q in (0, 1):
            if delta[q]:
                t0, t1 = (lower[:, q] - a[q]) / delta[q], (upper[:, q] - a[q]) / delta[q]
                enter, leave = np.maximum(enter, np.minimum(t0, t1)), np.minimum(leave, np.maximum(t0, t1))
            else:
                enter[(a[q] < lower[:, q]) | (a[q] > upper[:, q])] = np.inf
        cuts = np.flatnonzero(enter <= leave)
        if len(cuts):
            best, pin = 0.0, a + enter[cuts[0]] * delta
            break
        for p in (a, b):
            dd = np.maximum(np.abs(centers - p) - 0.5, 0)
            d = sqrt(float(np.min(dd[:, 0] ** 2 + dd[:, 1] ** 2)))
            if d < best:
                best, pin = d, p
        for ox, oy in ((-0.5, -0.5), (-0.5, 0.5), (0.5, -0.5), (0.5, 0.5)):
            vertex = centers + [ox, oy] - a
            t = np.clip((vertex[:, 0] * delta[0] + vertex[:, 1] * delta[1]) / length2, 0, 1)
            dd = vertex - t[:, None] * delta
            dst2 = dd[:, 0] ** 2 + dd[:, 1] ** 2
            k = int(np.argmin(dst2))
            d = sqrt(float(dst2[k]))
            if d < best:
                best, pin = d, a + t[k] * delta
    at = None if pin is None else np.round((pin - [(w - 1) / 2, (h - 1) / 2]) * [1.0, -1.0], 2).tolist()
    return {
        "width_target_m": 2 * radius_m,
        "clear_width_capped_m": round(2 * best, 3),
        "passes": bool(best >= radius_m - 1e-8),
        "tightest_xy": at,
    }


import numpy as np


def _feature_profile(z, a, b):
    """Sample endpoints and each crossed grid/diagonal edge of the triangle mesh."""
    a, b = np.asarray(a, dtype=float), np.asarray(b, dtype=float)
    d = b - a
    times = [np.array([0.0, 1.0])]
    # r-c = -x-y when the map origin is centered.
    for start, delta in ((a[0], d[0]), (a[1], d[1]), (a.sum(), d.sum())):
        if abs(delta) > 1e-10:
            lo, hi = sorted((start, start + delta))
            times.append((np.arange(np.floor(lo) + 1, np.ceil(hi)) - start) / delta)
    t = np.unique(np.concatenate(times))
    xy = a + t[:, None] * d
    half = (len(z) - 1) / 2
    return _sight_height(z, half - xy[:, 1], half + xy[:, 0])


def _feature_project(p, line):
    a = np.asarray(line, dtype=float)
    d = np.diff(a, axis=0)
    lengths = np.linalg.norm(d, axis=1)
    ss = np.r_[0.0, lengths.cumsum()]
    u = np.clip(np.sum((p - a[:-1]) * d, axis=1) / np.maximum(lengths**2, 1e-16), 0.0, 1.0)
    q = a[:-1] + d * u[:, None]
    delta = np.linalg.norm(q - p, axis=1)
    k = int(np.argmin(delta))
    return float(ss[k] + u[k] * lengths[k]), float(delta[k]), q[k]


def feature_audit(z, layout, foot, occupiable, slope):
    """Measure authored shelter, usable weapon ports, route coverage and jet steps."""
    half = (len(z) - 1) // 2

    def at(grid, p):
        return grid[int(round(half - p[1])), int(round(half + p[0]))]

    def elev(p):
        return float(_sight_height(z, half - p[1], half + p[0]))

    def segment_foot(a, b):
        samples = np.linspace(a, b, max(2, int(np.ceil(np.linalg.norm(np.subtract(b, a)) * 2)) + 1))
        return bool(
            foot[np.rint(half - samples[:, 1]).astype(int), np.rint(half + samples[:, 0]).astype(int)].all()
        )

    routes = {r["id"]: r for key in ("lanes", "connectors", "ramps") for r in layout.get(key, [])}
    stations = {k: [] for k in routes}
    covers = []
    for collection, is_lip in (("hull_down_ridges", True), ("full_cover_walls", False)):
        for f in layout.get(collection, []):
            crest = np.array(f.get("crest_xy", f["xy"]), dtype=float)
            stand = np.array(f["stand_xy"], dtype=float)
            aim = np.array(f.get("peek_toward", crest - stand), dtype=float)
            aim /= np.linalg.norm(aim)
            side = np.array([-aim[1], aim[0]])
            ground = elev(stand)
            width = 11.85
            across = _feature_profile(z, crest - width / 2 * side, crest + width / 2 * side) - ground
            height = elev(crest) - ground
            frontage = float(across.min()), float(across.max())
            exposure_ok = frontage[0] >= 7.5 and frontage[1] <= 7.9 if is_lip else frontage[0] >= 16.0
            stand_on_foot = bool(at(foot, stand))
            row = {
                "id": f["id"],
                "kind": "hull-down" if is_lip else "full",
                "height_m": round(height, 4),
                "frontage_width_m": width,
                "frontage_height_range_m": [round(a, 4) for a in frontage],
                "stand_xy": stand.tolist(),
                "crest_xy": crest.tolist(),
                "stand_on_foot": stand_on_foot,
            }
            muzzle_ok = True
            if is_lip:
                clearance = []
                for hand in (-1, 1):
                    muzzle = stand + 2.81 * aim + hand * 4.95 * side
                    end = crest + (f.get("width_m", 8) / 2 + 4) * aim + hand * 4.95 * side
                    terrain = _feature_profile(z, muzzle, end)
                    clearance.append(float(ground + layout["mech"]["lower_muzzle_m"] - terrain.max()))
                muzzle_ok = min(clearance) > 0
                row["lower_muzzle_clearance_m"] = [round(v, 4) for v in clearance]
            feature_ok = bool(exposure_ok and muzzle_ok and stand_on_foot)
            row["passed"] = feature_ok
            covers.append(row)
            route_ids = list(dict.fromkeys([f["route_id"], *f.get("route_ids", [])]))
            for rid in route_ids:
                ss, offset, nearest = _feature_project(stand, routes[rid]["polyline"])
                projected = ss
                direct = segment_foot(stand, nearest)
                reachable = direct
                if not direct and "turnout_xy" in f:
                    turn = np.array(f["turnout_xy"])
                    ts, td, tp = _feature_project(turn, routes[rid]["polyline"])
                    walking_offset = float(np.linalg.norm(stand - turn)) + td
                    if walking_offset <= 55 and segment_foot(stand, turn) and segment_foot(turn, tp):
                        ss, offset, reachable = ts, walking_offset, True
                stations[rid].append(
                    {
                        "id": f["id"],
                        "station_m": round(ss, 4),
                        "stand_projection_m": round(projected, 4),
                        "offset_m": round(offset, 3),
                        "direct_foot_access": direct,
                        "verified_foot_access": reachable,
                        "usable": bool(feature_ok and reachable and offset <= 55.0),
                    }
                )

    spacing = {}
    for rid, r in routes.items():
        line = np.asarray(r["polyline"], dtype=float)
        length = float(np.sum(np.linalg.norm(np.diff(line, axis=0), axis=1)))
        points = sorted(stations[rid], key=lambda e: e["station_m"])
        marks = [(0.0, "route start")] + [(e["station_m"], e["id"]) for e in points if e["usable"]]
        marks.append((length, "route end"))
        gap, a, b = max((v[0] - u[0], u[1], v[1]) for u, v in zip(marks, marks[1:]))
        spacing[rid] = {
            "passed": gap <= 120.0,
            "length_m": round(length, 3),
            "max_gap_m": round(gap, 3),
            "worst_gap_between": [a, b],
            "projected_stations": points,
        }

    shelves = []
    for f in layout.get("jet_only_shelves", []):
        pad = f["xy"]
        approach, summit = f["approach_xy"], f["summit_xy"]
        landing = f.get("landing_xy", pad)
        takeoff = f.get("summit_takeoff_xy", pad)
        rise1 = elev(landing) - elev(approach)
        rise2 = elev(summit) - elev(takeoff)
        rise_center = elev(pad) - elev(approach)
        jet_only = all(at(occupiable, p) and not at(foot, p) for p in (pad, landing, takeoff))
        firm_ends = bool(at(foot, approach) and at(foot, summit))
        slopes = [float(at(slope, p)) for p in (approach, landing, pad, takeoff, summit)]
        ok = (
            jet_only
            and firm_ends
            and all(10 <= v <= 25 for v in (rise_center, rise1, rise2))
            and max(slopes) <= 35
        )
        shelves.append(
            {
                "id": f["id"],
                "passed": bool(ok),
                "pad_above_approach_m": round(rise_center, 4),
                "approach_to_landing_m": round(rise1, 4),
                "shelf_to_summit_m": round(rise2, 4),
                "jet_only_pad": bool(jet_only),
                "approach_and_summit_on_foot": firm_ends,
                "max_stance_slope_deg": round(max(slopes), 3),
            }
        )
    passed = all(v["passed"] for v in [*covers, *spacing.values(), *shelves])
    return {
        "passed": passed,
        "passes": passed,
        "cover_features": covers,
        "cover_spacing": spacing,
        "jet_shelves": shelves,
        "limits": {
            "ridge_m": [7.5, 7.9],
            "full_cover_min_m": 16.0,
            "max_station_gap_m": 120.0,
            "max_turnout_offset_m": 55.0,
            "chassis_frontage_m": 11.85,
            "muzzle_m": layout["mech"]["lower_muzzle_m"],
            "muzzle_lateral_m": 4.95,
            "muzzle_forward_m": 2.81,
        },
    }


def strath_possible_quads(z, slopes, radius=2.5):
    """Superset of every continuous 2.5 m stance under the raster's closed blocked-square collision model."""
    D = len(z) - 1
    safe = np.pad(slopes <= 47.9, 4, constant_values=False)
    possible = np.zeros((D, D), bool)
    max_eye = np.full((D, D), -np.inf, np.float32)
    z00, z01, z10, z11 = z[:-1, :-1], z[:-1, 1:], z[1:, :-1], z[1:, 1:]

    def terrain(u, v):
        return z00 * (1 - max(u, v)) + z10 * max(0, v - u) + z01 * max(0, u - v) + z11 * min(u, v)

    splits = 4
    # Any point in a subquad is within its circumradius of the centre.  If the
    # shrunken test disk already touches a blocked square the whole subquad fails.
    inner = radius - np.sqrt(0.5) / splits
    for u in (np.arange(splits) + 0.5) / splits:
        for v in (np.arange(splits) + 0.5) / splits:
            valid = np.ones_like(possible)
            for j in range(-3, 5):
                for i in range(-3, 5):
                    if np.hypot(max(0, abs(j - v) - 0.5), max(0, abs(i - u) - 0.5)) <= inner:
                        valid &= safe[4 + j : 4 + j + D, 4 + i : 4 + i + D]
            possible |= valid
            up = 0.5 / splits
            # A lattice-aligned subquad has no triangulation vertices beyond
            # its four corners, including where the NW-SE diagonal crosses it.
            ceiling = np.maximum.reduce([terrain(i, j) for i in (u - up, u + up) for j in (v - up, v + up)])
            np.maximum(max_eye, ceiling + 0.0001, out=max_eye, where=valid)
    return possible, max_eye


"""Sight and physical perimeter checks for the traversable sandstone table."""


def strath_deck_observers(z, layout):
    """Allow both terrain and solid upper-deck poses at a crossing."""
    upper = np.full(z.shape, -np.inf, dtype=np.float32)
    for roof in layout.get("bridges_overhangs", []):
        x0, y0, x1, y1 = roof["bounds_xy"]
        sl, x, y = district_window(x0, y0, x1, y1)
        on_deck = (x >= x0) & (x <= x1) & (y >= y0) & (y <= y1) & (z[sl] <= roof["top_m"] + 0.05)
        np.maximum(upper[sl], roof["top_m"], out=upper[sl], where=on_deck)
    return upper


def strath_perimeter_exclusion(possible, lower, upper, foot_candidates, deck_upper):
    """Prove an actual local foot/jump break between the exterior plateau and all interior stances."""
    # Annotate the geometric exterior, then prove every actual approach to it
    # is blocked horizontally and vertically. A second outside ledge can be
    # disconnected from the outer cap but belongs to the same cliff exterior.
    height, width = possible.shape
    row, col = np.ogrid[:height, :width]
    center_offset = 0.5 if height % 2 == 0 else 0.0
    x = col - 1008 + center_offset
    y = 1008 - row - center_offset
    first = strath_rim_foot(x, y)
    rim = possible & (np.maximum(abs(x), abs(y)) >= first + 7.0)
    no_exclusion = np.zeros(possible.shape, bool)
    height, width = possible.shape
    # The wall is authored within this outer band. Never classify a disconnected interior
    # table, terrace, ledge or hard-cover crown as scenery on its elevation alone.
    rr, cc = np.where(rim)
    inward = np.minimum.reduce((rr, cc, height - 1 - rr, width - 1 - cc))
    padded = np.pad(rim, 1)
    touching = np.logical_or.reduce([padded[i : i + height, j : j + width] for i in range(3) for j in range(3)])
    walk_crossings = int(np.sum(touching & possible & ~rim))
    basic = bool(len(rr) and not (rim & foot_candidates).any() and walk_crossings == 0)
    report = {
        "scope": "Exterior side of the authored peripheral bluff, with every possible cross-bluff jump and foot connection checked. Every interior stance and supported deck is considered, including disconnected mesa tops.",
        "rim_component_cells": int(rim.sum()),
        "rim_max_inward_m": int(inward.max()) if len(inward) else None,
        "walk_separation_proved": basic,
        "touching_internal_stance_quads": walk_crossings,
        "jump_separation_proved": False,
        "excluded_cells": 0,
    }
    if not basic:
        return no_exclusion, report
    # Tile rectangles deliberately overestimate launch height and underestimate clearance.
    # Check a superset of every possible single jump from the entire non-rim domain.
    launch = np.maximum(np.where(possible & ~rim, upper, -np.inf), deck_upper)
    arrival = np.where(rim, lower, np.inf)
    min_margin = np.inf
    closest = None
    marked = None
    refinement = {}
    for size in (16, 8, 4, 2):
        rows, cols = int(np.ceil(height / size)), int(np.ceil(width / size))
        extra = ((0, rows * size - height), (0, cols * size - width))
        starts = np.max(
            np.pad(launch, extra, constant_values=-np.inf).reshape(rows, size, cols, size),
            axis=(1, 3),
        )
        ends = np.min(
            np.pad(arrival, extra, constant_values=np.inf).reshape(rows, size, cols, size),
            axis=(1, 3),
        )
        pending = np.isfinite(ends)
        if marked is not None:
            pending &= np.repeat(np.repeat(marked, 2, axis=0), 2, axis=1)[:rows, :cols]
        er, ec = np.where(pending)
        marked = np.zeros((rows, cols), bool)
        refinement[str(size)] = len(er)
        for r, c in zip(er, ec):
            # Distances outside this window cannot be flown even by a fall across
            # the entire 150 m height range. Include an extra two tiles of slack.
            reach = int(np.ceil(430 / size)) + 2
            ya, yb = max(0, r - reach), min(rows, r + reach + 1)
            xa, xb = max(0, c - reach), min(cols, c + reach + 1)
            source = starts[ya:yb, xa:xb]
            if not np.isfinite(source).any():
                continue
            ix = np.arange(xa, xb)[None, :]
            iy = np.arange(ya, yb)[:, None]
            dx = np.maximum(0.0, (abs(ix - c) - 1) * size)
            dy = np.maximum(0.0, (abs(iy - r) - 1) * size)
            flight_time = np.hypot(dx, dy) / 31.5
            # Maximum 31.5 m/s includes 1.4× MASC. A full tank supplies at
            # most (13.5+9.8)*2.942 = 68.55 m/s impulse above ballistic gravity.
            # For a destination d metres above launch, the explicit 29 m rise
            # cap limits descending speed to sqrt(2*g*(29-d)). Integrating the
            # velocity change bounds airtime even when the jets are pulsed.
            rise = 29.1 - 4.9 * np.maximum(flight_time - 7.05, 0.0) ** 2
            margins = ends[r, c] - source - rise
            local = float(np.min(margins))
            if local <= 0 and size > 2:
                marked[r, c] = True
            elif local < min_margin:
                di, dj = np.unravel_index(np.argmin(margins), margins.shape)
                min_margin = local
                closest = [int(di + ya), int(dj + xa), int(r), int(c), size]
        if not marked.any():
            break
    good = bool(min_margin > 0)
    report.update(
        jump_separation_proved=good,
        minimum_jump_clearance_margin_m=round(min_margin, 3),
        limiting_launch_and_rim_tiles_rc_and_side=closest,
        tested_rim_tiles_by_size=refinement,
        permitted_full_burn_rise_m=29.0,
        horizontal_speed_bound_m_s=31.5,
        excluded_cells=int(rim.sum()) if good else 0,
    )
    return (rim if good else no_exclusion), report


def strath_observer_domain(z, clear, foot, L):
    decks = strath_deck_observers(z, L)
    excluded, report = strath_perimeter_exclusion(clear, z, z, foot, decks)
    considered = clear & ~excluded
    report.update(
        foot_cells_included=bool(np.all(considered[foot])),
        tested_terrain_cells=int(considered.sum()),
        deck_top_candidate_vertices=int(np.isfinite(decks).sum()),
    )
    return considered, report


def strath_sight_breaks(z, L):
    """The regional sandstone dome and its drainage banks set the baseline visibility."""
    return z


def strath_continuous_rim(z, foot, L):
    """Test a superset of every continuous horizontal capsule position, including ledges."""
    possible, ceilings = strath_possible_quads(z, nav_slope(z))
    corners = (z[:-1, :-1], z[1:, :-1], z[:-1, 1:], z[1:, 1:])
    lower = np.minimum.reduce(corners)
    deck = strath_deck_observers(z, L)
    roof = np.maximum.reduce((deck[:-1, :-1], deck[1:, :-1], deck[:-1, 1:], deck[1:, 1:]))
    inner = foot[:-1, :-1] | foot[1:, :-1] | foot[:-1, 1:] | foot[1:, 1:]
    _, report = strath_perimeter_exclusion(possible, lower, ceilings, inner, roof)
    report["subquad_side_m"] = 0.25
    report["potential_1m_stance_quads"] = int(possible.sum())
    report["passed"] = report["walk_separation_proved"] and report["jump_separation_proved"]
    return report


def strath_visibility(z, mask, L):
    upper = strath_deck_observers(z, L)
    grid = sight_audit(z, mask, L.get("bridges_overhangs", []), upper)
    over = len(grid["over_900"])
    result = {
        "passed": False if over else None,
        "reported": True,
        "cap_m": 900.0,
        "over_900_count": over,
        "longest_observed_m": grid["max_m"],
        "longest_pair": grid.get("longest_pair"),
        "unresolved_tile_pairs": 0,
        "continuous_upper_bound_proved": False,
        "method": "Every listed line is an exact unobstructed segment between two sampled standing eyes. A single such line above 900 m disproves a uniform 900 m cap. The largest sampled distance is a lower bound on the continuous map maximum. Long views are retained as requested.",
    }
    return grid, result


def deck_passage(z, bounds, route):
    """Terrain vertices supporting the 40 m running strip beneath a roof."""
    xmin, ymin, xmax, ymax = map(int, bounds)
    sub = z[HALF - ymax : HALF - ymin + 1, HALF + xmin : HALF + xmax + 1]
    y, x = np.ogrid[ymax : ymin - 1 : -1, xmin : xmax + 1]
    ds = np.full(sub.shape, np.inf)
    for a, b in zip(route, route[1:]):
        nx, ny = b[0] - a[0], b[1] - a[1]
        if not (nx or ny):
            continue
        t = np.clip(((x - a[0]) * nx + (y - a[1]) * ny) / (nx * nx + ny * ny), 0.0, 1.0)
        ds = np.minimum(ds, (x - a[0] - t * nx) ** 2 + (y - a[1] - t * ny) ** 2)
    # Every vertex of a terrain triangle that intersects the strip lies within
    # one cell diagonal of it. Deck edges here coincide with raster grid lines.
    return sub, ds <= (20.0 + np.sqrt(2.0)) ** 2


def env_disk_height(z, p, radius):
    """Conservative maximum of every terrain triangle intersecting this disk."""
    x, y = p
    c, r = (z.shape[1] - 1) / 2 + x, (z.shape[0] - 1) / 2 - y
    reach = radius + np.sqrt(2.0)  # also include vertices supporting intersecting triangles
    r0, r1 = max(0, int(np.floor(r - reach))), min(z.shape[0], int(np.ceil(r + reach)) + 1)
    c0, c1 = max(0, int(np.floor(c - reach))), min(z.shape[1], int(np.ceil(c + reach)) + 1)
    oy, ox = np.ogrid[r0:r1, c0:c1]
    return float(np.max(z[r0:r1, c0:c1][(oy - r) ** 2 + (ox - c) ** 2 <= reach**2]))


def env_jump(z, broad, start, finish):
    """One collision-clear geometric candidate with 25 m peak rise at most."""
    a, b = np.asarray(start, dtype=float), np.asarray(finish, dtype=float)
    length = float(np.linalg.norm(b - a))
    zs = [env_disk_height(z, p, 6.2) for p in (a, b)]
    gain = zs[1] - zs[0]
    result = {
        "from_xy": a.tolist(),
        "to_xy": b.tolist(),
        "horizontal_m": round(length, 3),
        "rise_m": round(sample_z(z, b) - sample_z(z, a), 3),
        "endpoints_fit_6p2m_radius": all(bool(broad[nav_rc(z.shape, p)]) for p in (a, b)),
    }
    if gain > 25 or gain <= 0:
        return dict(result, passed=False)
    # Concave parabola joining floor supports at each end, with a 25 m apex.
    # Check the entire swept cylinder, bounding each interval at its midpoint
    # with the maximum possible horizontal excursion and its minimum altitude.
    t = np.linspace(0, 1, int(np.ceil(length * 5)) + 1)
    rate = np.sqrt(25.0) + np.sqrt(25.0 - gain)
    arc = zs[0] + 2 * np.sqrt(25.0) * rate * t - (rate * t) ** 2
    mid = (t[1:] + t[:-1]) / 2
    swept_radius = 6.2 + length / (2 * (len(t) - 1))
    ceiling = [env_disk_height(z, a + v * (b - a), swept_radius) for v in mid]
    margin = float(np.min(np.minimum(arc[:-1], arc[1:]) - ceiling))
    result.update(
        {
            "candidate_apex_above_takeoff_m": 25.0,
            "min_terrain_clearance_m": round(margin, 3),
            "passed": bool(
                result["endpoints_fit_6p2m_radius"] and margin >= -0.025 and 10 <= result["rise_m"] <= 25
            ),
        }
    )
    return result


def env_cover_tops(z, clear, L):
    """Collect every standable raster center on each authored lip/fin crest."""
    results = []
    for f in L["hull_down_ridges"] + L["full_cover_walls"]:
        crest = np.asarray(f["xy"])
        t = np.asarray(f["peek_toward"])
        n = [-t[1], t[0]]
        ry, cx = nav_rc(z.shape, crest)
        rs, cs = slice(ry - 16, ry + 17), slice(cx - 16, cx + 17)
        rr, cc = np.ogrid[rs, cs]
        dx, dy = cc - (z.shape[1] - 1) / 2 - crest[0], (z.shape[0] - 1) / 2 - rr - crest[1]
        near = (np.abs(dx * t[0] + dy * t[1]) <= f["width_m"] / 2 + 1) & (np.abs(dx * n[0] + dy * n[1]) <= 12.0)
        roof = sample_z(z, f["xy"])
        ok = near & clear[rs, cs] & (np.abs(z[rs, cs] - roof) <= 0.75)
        rr, cc = np.where(ok)
        points = [nav_xy(z.shape, (int(r) + rs.start, int(c) + cs.start)) for r, c in zip(rr, cc)]
        results.append((f["id"], points))
    return results


def env_rim(z, foot):
    # A projecting sandstone spur can already be high at the nominal rim station.
    # Follow every perimeter radial to its outermost spawn-connected foothold,
    # then inspect the physical cliffs between that approach and the outer lip.
    direction = np.linspace(-1.0, 1.0, len(z))[:, None]
    radii = np.arange(680.0, 1005.0, 1.0)[None, :]
    positions = np.arange(radii.size)[None, :]
    sides = {}
    for key, de, dn in [
        ("east", 1.0, direction),
        ("west", -1.0, direction),
        ("north", direction, 1.0),
        ("south", direction, -1.0),
    ]:
        e, n = de * radii, dn * radii
        rr, cc = np.broadcast_arrays(1008 - n, 1008 + e)
        traversable = foot[np.rint(rr).astype(int), np.rint(cc).astype(int)]
        # Rays starting behind a large crag can use the nearest known walkable
        # approach farther inward. Record any actual missing approach explicitly.
        near = np.max(np.where(traversable, positions, -1), axis=1)
        ground = _sight_height(z, rr, cc)
        rim = np.max(np.where(positions >= near[:, None], ground, -np.inf), axis=1)
        floor = ground[np.arange(len(near)), np.maximum(0, near)]
        rise = rim - floor
        grad = np.diff(ground, axis=1) / np.hypot(1.0, direction)
        pitch = np.degrees(
            np.arctan(np.max(np.where(positions[:, :-1] >= near[:, None], grad, -np.inf), axis=1))
        )
        sides[key] = {
            "min_rise_m": round(float(rise.min()), 3),
            "min_peak_slope_deg": round(float(pitch.min()), 3),
            "rays_without_foot_approach": int((near < 0).sum()),
        }
    edge = np.any(foot[:12, :]) or np.any(foot[-12:, :]) or np.any(foot[:, :12]) or np.any(foot[:, -12:])
    return {
        "cross_sections_per_side": len(direction),
        "sides": sides,
        "spawn_connected_to_outer_cap": bool(edge),
        "passed": bool(
            not edge
            and all(
                q["min_rise_m"] >= 30 and q["min_peak_slope_deg"] >= 55 and not q["rays_without_foot_approach"]
                for q in sides.values()
            )
        ),
    }


def env_roof(z, L, roof, low, route):
    """Verify separate, head-clear surfaces at a crossing on the finished terrain."""
    sub, under = deck_passage(z, roof["bounds_xy"], route)
    clearance = float(roof["bottom_m"] - sub[under].max()) if under.any() else -1.0
    x0, y0, x1, y1 = map(int, roof["bounds_xy"])
    ix = (x0 + x1) // 2
    iy = (y0 + y1) // 2
    # Across the long axis of the deck, prove a continuous swept walking strip from
    # the terrain on one bank onto the solid top and down to the opposite bank.
    run = roof.get(
        "upper_path_xy",
        [[x0 - 16, iy], [x1 + 16, iy]] if x1 - x0 >= y1 - y0 else [[ix, y0 - 16], [ix, y1 + 16]],
    )
    platform = z.copy()
    sl, xx, yy = district_window(x0, y0, x1, y1)
    shelf = (xx >= x0) & (xx <= x1) & (yy >= y0) & (yy <= y1)
    np.maximum(platform[sl], roof["top_m"], out=platform[sl], where=shelf)
    upper = nav_corridor(platform, nav_slope(platform), run, radius_m=6.2)
    return {
        "id": roof["id"],
        "route_id": roof["route_id"],
        "tested_underpass_width_m": 40,
        "min_headroom_m": round(clearance, 3),
        "upper_route_xy": run,
        "upper_route_clear_width_m": upper["clear_width_capped_m"],
        "passed": bool(clearance >= L["mech"]["hull_height_m"] + 1 and upper["passes"]),
    }


def environment_audit(z, slope, foot, L):
    clear = nav_overheads(z, nav_clear(slope), L["bridges_overhangs"])
    broad = nav_overheads(z, nav_clear(slope, 6.2), L["bridges_overhangs"], radius=6.2)
    low, domain = strath_observer_domain(z, clear, foot, L)
    routes = L["lanes"] + L["connectors"]
    widths = {r["id"]: nav_corridor(z, slope, r["polyline"]) for r in routes}
    ramps = {}
    for ramp in L["ramps"]:
        # The requested conservative envelope is checked through the entire
        # 40 m running strip, whose slope is separately limited to comfortable.
        p = ramp["polyline"]
        strip = nav_corridor(z, slope, p)
        line = np.asarray(p)
        lo, hi = np.floor(line.min(axis=0) - 22), np.ceil(line.max(axis=0) + 22)
        # Use a distance-to-polyline mask with conservative supporting-vertex
        # padding, as a rectangular bounding box overcounts rotated ramp flanks.
        slope_patch, area = deck_passage(slope, [*lo, *hi], p)
        peak = float(slope_patch[area].max())
        strip.update(
            {
                "max_deg_across_40m_strip": round(peak, 3),
                "whole_route_connected": all(bool(foot[nav_rc(z.shape, pos)]) for pos in p),
                "fits_6p2m_swept_radius": strip["clear_width_capped_m"] >= 12.4,
            }
        )
        strip["passed"] = bool(strip["passes"] and peak <= 35 and strip["whole_route_connected"])
        ramps[ramp["id"]] = strip
    shelves = []
    for f in L["jet_only_shelves"]:
        a = env_jump(z, broad, f["approach_xy"], f["landing_xy"])
        b = env_jump(z, broad, f["summit_takeoff_xy"], f["summit_xy"])
        xy = nav_rc(z.shape, f["xy"])
        positions = [f["landing_xy"], f["xy"], f["summit_takeoff_xy"]]
        moving = nav_corridor(z, slope, positions, radius_m=6.2)
        connected = [bool(foot[nav_rc(z.shape, f[k])]) for k in ("approach_xy", "xy", "summit_xy")]
        shelves.append(
            {
                "id": f["id"],
                "foot_access_approach_ledge_summit": connected,
                "shelf_height_m": round(float(z[xy] - sample_z(z, f["approach_xy"])), 3),
                "lower_jump": a,
                "upper_jump": b,
                "shelf_traverse_6p2m": moving["passes"],
                "passed": bool(
                    connected == [True, False, True] and a["passed"] and b["passed"] and moving["passes"]
                ),
            }
        )
    slots = []
    for sp in L["spawns"]:
        pts = np.asarray(sp["slots_xy"])
        d = np.linalg.norm(pts[None] - pts[:, None], axis=2)
        np.fill_diagonal(d, np.inf)
        ok = [bool(foot[nav_rc(z.shape, p)] and broad[nav_rc(z.shape, p)]) for p in pts]
        slots.append(
            {
                "id": sp["id"],
                "positions_checked": len(ok),
                "fit_6p2m_radius_and_connected": sum(ok),
                "nearest_slot_pair_m": round(float(d.min()), 3),
                "passed": bool(len(ok) == 8 and all(ok) and d.min() >= 12.4),
            }
        )
    by_id = {r["id"]: r["polyline"] for r in routes}
    roofs = [env_roof(z, L, r, low, by_id[r["route_id"]]) for r in L["bridges_overhangs"]]
    tops = env_cover_tops(z, clear, L)
    caps = dict(
        domain,
        authored_cover_features=len(tops),
        supported_cover_top_cells_checked=sum(len(points) for _, points in tops),
        passed=domain["foot_cells_included"]
        and domain["walk_separation_proved"]
        and domain["jump_separation_proved"],
    )
    rim = env_rim(z, foot)
    rim["continuous_capsule_escape_check"] = strath_continuous_rim(z, foot, L)
    rim["passed"] = rim["passed"] and rim["continuous_capsule_escape_check"]["passed"]
    passed = all(row["passes"] for row in widths.values()) and all(r["passed"] for r in ramps.values())
    passed = passed and all(r["passed"] for r in shelves + slots + roofs) and caps["passed"] and rim["passed"]
    return {
        "passed": bool(passed),
        "route_widths": widths,
        "ramps": ramps,
        "shelves": shelves,
        "spawn_slots": slots,
        "underpasses": roofs,
        "perimeter": rim,
        "upper_cap_and_cover": caps,
        "assumptions": "Foot capsule radius 2.5 m. Spawn slots, ramp centerlines and central jump contacts also checked at 6.20 m swept radius. Jump clearance uses a 25 m parabolic foot path with adjustable horizontal speed, evaluated against conservative terrain triangle envelopes; burn timing and acceleration are game-dependent. Every interior terrain or deck stance is included. Only physically separated exterior rim surfaces may be excluded.",
    }


def strath_riverbed(z, layout):
    """Seat a shallow, continuous seasonal river in the interior of each main meander."""
    north = next(f for f in layout["channels"] if f["id"] == "strath_north")
    channel = np.asarray(north["polyline"], dtype=float)
    arclength = length(channel)
    stations = np.arange(0.0, arclength, 3.0)
    samples = np.array([at_station(channel, s)[0] for s in stations])
    eligible = (samples[:, 1] >= 322) & (samples[:, 1] <= 815)
    groups = np.split(np.flatnonzero(eligible), np.where(np.diff(np.flatnonzero(eligible)) > 1)[0] + 1)
    indices = max(groups, key=len)
    sampled = samples[indices]
    tangents = np.gradient(sampled, axis=0)
    tangents /= np.linalg.norm(tangents, axis=1)[:, None]
    bank = np.c_[-tangents[:, 1], tangents[:, 0]]
    s = stations[indices] - stations[indices[0]]
    centers = sampled + bank * (2.2 * np.sin(s / 52.0) + 0.9 * np.sin(s / 17.0))[:, None]
    tangents = np.gradient(centers, axis=0)
    tangents /= np.linalg.norm(tangents, axis=1)[:, None]
    banks = np.c_[-tangents[:, 1], tangents[:, 0]]
    bed = np.array([min(local_height(z, p + v * d) for d in (-3.0, 0.0, 3.0)) for p, v in zip(centers, banks)])
    taps = np.hanning(15)
    taps /= taps.sum()
    level = np.convolve(np.pad(bed, (7, 7), mode="edge"), taps, mode="valid") + 0.16
    widths = (12.4 + 3.4 * np.cos(s / 76.0) + 2.1 * np.sin(s / 37.0)) * (
        0.37 + 0.63 * mesa_smooth(np.minimum(s, s[-1] - s) / 39.0)
    )
    left_w = widths * (1 + 0.12 * np.sin(s / 53.0))
    right_w = widths * (1 - 0.21 * np.cos(s / 67.0))
    layout["river_reaches"] = []
    layout["water_pools"] = []
    for sign, name in ((1, "North"), (-1, "South")):
        chain = sign * centers
        section = []
        for i, (p, v) in enumerate(zip(chain, sign * banks)):
            section.append(
                dict(
                    xy=xy(p),
                    left_xy=xy(p + v * left_w[i] * 1.035),
                    right_xy=xy(p - v * right_w[i] * 1.035),
                    water_level_m=round(float(level[i]), 4),
                )
            )
        idx = len(section) // 2
        layout["river_reaches"].append(
            dict(
                id="river_" + name.lower(),
                name=name + " brownwater bend",
                xy=xy(chain[idx]),
                height_m=round(float(level[idx]), 3),
                sections=section,
                polyline=xy(chain),
                purpose="An unbroken watercourse follows the low bank; gravel bars and shallow margins carry the mech.",
            )
        )
        layout["water_pools"].append(
            dict(
                id="ford_" + name.lower(),
                name=name + " ford survey pin",
                xy=xy(chain[idx]),
                water_level_m=round(float(level[idx]), 3),
                height_m=round(float(level[idx]), 3),
                tangent_xy=xy(sign * tangents[idx]),
                polygon=xy(
                    [
                        section[i][k]
                        for i, k in (
                            (idx - 4, "left_xy"),
                            (idx + 4, "left_xy"),
                            (idx + 4, "right_xy"),
                            (idx - 4, "right_xy"),
                        )
                    ]
                ),
                purpose="A reference elevation and bank direction near the middle of the flowing reach.",
            )
        )
        margin = 41.0
        xmin, ymin = chain.min(axis=0) - margin
        xmax, ymax = chain.max(axis=0) + margin
        sl, x, y = district_window(xmin, ymin, xmax, ymax)
        best = np.full(z[sl].shape, np.inf, dtype=np.float32)
        dist = np.zeros_like(best)
        chainage = np.zeros_like(best)
        width = np.zeros_like(best)
        water = np.zeros_like(best)
        for i, (p, q) in enumerate(zip(chain, chain[1:])):
            v = q - p
            box = (
                (x >= min(p[0], q[0]) - margin)
                & (x <= max(p[0], q[0]) + margin)
                & (y >= min(p[1], q[1]) - margin)
                & (y <= max(p[1], q[1]) + margin)
            )
            rr, cc = np.where(box)
            dx = x[0, cc] - p[0]
            dy = y[rr, 0] - p[1]
            u = np.clip((dx * v[0] + dy * v[1]) / max(v @ v, 1e-6), 0, 1)
            side = np.sign(v[0] * dy - v[1] * dx)
            dd = np.hypot(dx - u * v[0], dy - u * v[1])
            closer = dd < best[rr, cc]
            rr = rr[closer]
            cc = cc[closer]
            u = u[closer]
            dd = dd[closer]
            side = side[closer]
            best[rr, cc] = dd
            dist[rr, cc] = dd * side
            chainage[rr, cc] = s[i] + u * (s[i + 1] - s[i])
            width[rr, cc] = np.where(
                side >= 0,
                left_w[i] + u * (left_w[i + 1] - left_w[i]),
                right_w[i] + u * (right_w[i + 1] - right_w[i]),
            )
            water[rr, cc] = level[i] + u * (level[i + 1] - level[i])
        wet = np.where(np.isfinite(best), best - width, margin)
        shore = 1 - mesa_smooth((wet + 1) / 13.0)
        ends = mesa_smooth(np.minimum(chainage, s[-1] - chainage) / 10.0)
        # Sloping outer banks bury the water-mesh edge. A wandering central thread
        # and a gently raised inside bar give the two shores different profiles.
        ratio = np.clip(best / np.maximum(width, 0.1), 0, 1)
        invert = water - (1.02 + 0.34 * np.cos(chainage / 21.0)) * (1 - ratio**1.8)
        invert += np.maximum(wet, 0) * 0.17
        bedrelief = (
            0.13 * np.sin(dist / 2.7 + chainage / 8.5) * np.cos(chainage / 4.3) * np.minimum(1, abs(wet) / 4.0)
        )
        target = np.maximum(0.0, invert + bedrelief)
        w = shore * ends * np.isfinite(best)
        z[sl] = z[sl] * (1 - w) + target * w
    z[:] = (z + z[::-1, ::-1]) * 0.5


def ecosystem(z, L):
    """Bake wash sediment, dry grass and riparian dampness in metre-scale world space."""
    wet = np.full(z.shape, 140, np.float32)
    for f in L["river_reaches"]:
        line = f["sections"]
        for a, b in zip(line, line[1:]):
            r = (math.dist(a["left_xy"], a["right_xy"]) + math.dist(b["left_xy"], b["right_xy"])) * 0.25
            carve_segment(wet, a["xy"], b["xy"], r)
    # The alluvial banks extend well outside the open water.
    basin = np.full(z.shape, 150, np.float32)
    for f in L["channels"] + L.get("tributaries", []):
        for a, b in zip(f["polyline"], f["polyline"][1:]):
            carve_segment(basin, a, b, 34)
    slope = nav_slope(z)
    rng = np.random.default_rng(SEED + 47)
    tex = np.asarray(
        Image.fromarray(rng.random((119, 119), dtype=np.float32)).resize(
            z.shape[::-1], Image.Resampling.BICUBIC
        )
    )
    tex = np.clip(tex, 0, 1)
    ripple = 0.35 + 0.65 * tex
    bank = np.clip((37 - wet) / 48, 0, 1)
    silt = np.clip((51 - basin) / 80, 0, 1)
    spray = np.clip((20 - wet) / 22, 0, 1)
    grass = np.clip(1 - abs(wet - 19) / 40, 0, 1) * np.clip((35 - slope) / 20, 0, 1) * ripple
    dry = 0.43 * mesa_smooth((27 - slope) / 18) * np.clip((tex - 0.23) * 1.6, 0, 1)
    return (255 * np.dstack([silt, np.maximum(grass, dry), np.maximum(0.18 * bank, spray)]).clip(0, 1)).astype(
        "u1"
    ), wet


def strath_water_surface(z, L):
    water = np.full(z.shape, -1000, dtype="f4")
    for reach in L.get("river_reaches", []):
        for a, b in zip(reach["sections"], reach["sections"][1:]):
            pts = np.array([a["left_xy"], a["right_xy"], b["right_xy"], b["left_xy"]])
            if np.max(abs(pts)) > 1004:
                continue
            half = (len(z) - 1) / 2
            pix = np.c_[half + pts[:, 0], half - pts[:, 1]]
            lo = np.floor(pix.min(axis=0)).astype(int)
            hi = np.ceil(pix.max(axis=0)).astype(int) + 1
            mask = Image.new("L", tuple(hi - lo))
            ImageDraw.Draw(mask).polygon([tuple(q) for q in pix - lo], fill=1)
            rr, cc = np.mgrid[lo[1] : hi[1], lo[0] : hi[0]]
            p = np.array(a["xy"])
            v = np.array(b["xy"]) - p
            u = np.clip(((cc - half - p[0]) * v[0] + (half - rr - p[1]) * v[1]) / (v @ v), 0, 1)
            h = a["water_level_m"] + u * (b["water_level_m"] - a["water_level_m"])
            sl = np.s_[lo[1] : hi[1], lo[0] : hi[0]]
            np.maximum(water[sl], h, out=water[sl], where=(np.array(mask) > 0) & (z[sl] < h))
    return water


import struct


class TerrainProps:
    """Solid-colour low-poly field geometry. Positions are authored east, north, up."""

    def __init__(self):
        self.rows = {}

    def triangles(self, material, p, faces, colors):
        p = np.asarray(p, float)
        faces = np.asarray(faces, np.int32)
        v, i, co = self.rows.setdefault(material, ([], [], []))
        start = len(v)
        v.extend(p)
        i.extend(faces + start)
        colors = np.broadcast_to(colors, (len(p), 3))
        co.extend(colors)

    def write(self, dest):
        chunks = bytearray()
        doc = {
            "asset": {"version": "2.0", "generator": "Siltbreak field geometry"},
            "scene": 0,
            "scenes": [{"nodes": []}],
            "nodes": [],
            "meshes": [],
            "materials": [],
            "bufferViews": [],
            "accessors": [],
        }

        def acc(arr, typ, ctype, target, bounds=False):
            chunks.extend(bytes(-len(chunks) % 4))
            off = len(chunks)
            chunks.extend(arr.tobytes())
            view = len(doc["bufferViews"])
            doc["bufferViews"].append(dict(buffer=0, byteOffset=off, byteLength=arr.nbytes, target=target))
            a = dict(bufferView=view, componentType=ctype, count=len(arr), type=typ)
            if bounds:
                a.update(min=arr.min(axis=0).tolist(), max=arr.max(axis=0).tolist())
            doc["accessors"].append(a)
            return len(doc["accessors"]) - 1

        for material, (v, i, co) in self.rows.items():
            if not i:
                continue
            # UE's glTF importer maps (X,Y,Z) to UE (X,Z,Y). Desired UE (north,east,up).
            pts = np.asarray(v, "<f4")[:, [1, 2, 0]].copy()
            faces = np.asarray(i, "<u4")
            raw = np.asarray(v, "<f4")
            n = np.zeros_like(raw)
            cross = np.cross(raw[faces[:, 1]] - raw[faces[:, 0]], raw[faces[:, 2]] - raw[faces[:, 0]])
            for ii in range(3):
                np.add.at(n, faces[:, ii], cross)
            n /= np.maximum(np.linalg.norm(n, axis=1)[:, None], 1e-8)
            norm = n[:, [1, 2, 0]].astype("<f4")
            at = dict(
                POSITION=acc(pts, "VEC3", 5126, 34962, True),
                NORMAL=acc(norm, "VEC3", 5126, 34962),
                COLOR_0=acc(np.clip(co, 0, 1).astype("<f4"), "VEC3", 5126, 34962),
            )
            k = len(doc["meshes"])
            name = "SM_Silt" + material
            doc["materials"].append({"name": material, "doubleSided": True})
            doc["meshes"].append(
                {
                    "name": name,
                    "primitives": [
                        dict(attributes=at, indices=acc(faces.flatten(), "SCALAR", 5125, 34963), material=k)
                    ],
                }
            )
            doc["nodes"].append(dict(name=name, mesh=k))
            doc["scenes"][0]["nodes"].append(k)
        doc["buffers"] = [dict(byteLength=len(chunks))]
        js = json.dumps(doc, separators=(",", ":")).encode()
        js += b" " * (-len(js) % 4)
        chunks.extend(bytes(-len(chunks) % 4))
        with dest.open("wb") as stream:
            stream.write(struct.pack("<4sIII4s", b"glTF", 2, 28 + len(js) + len(chunks), len(js), b"JSON"))
            stream.write(js)
            stream.write(struct.pack("<I4s", len(chunks), b"BIN\0"))
            stream.write(chunks)


def ford_screwpalms(props, z, L, wet, slopes):
    """Sparse paired stands of leaning, forked succulents on the higher oxbow banks."""
    rng = np.random.default_rng(SEED + 681)
    for pool in L["water_pools"][:1]:
        origin = np.asarray(pool["xy"], dtype=float)
        # A few mature stems grow on the gravel hump above the mirrored fords.
        heading = np.asarray(pool["tangent_xy"])
        across = np.array([-heading[1], heading[0]])
        old_stand = [
            origin + heading * a + across * b for a, b in ((12, 20), (33, 19), (-7, -22), (-23, -23), (55, 21))
        ]
        for index in range(205 + len(old_stand)):
            mature = index < len(old_stand)
            point = (
                np.rint(old_stand[index]).astype(int)
                if mature
                else np.rint(origin + rng.uniform([-115, -176], [115, 176])).astype(int)
            )
            r, c = nav_rc(z.shape, point)
            if not ((mature or 7 < wet[r, c] < 68) and slopes[r, c] < 30 and 0.8 < z[r, c] < 108):
                continue
            # A tree remains outside the driving strip. Its open spines reach about half an eye height.
            if (
                min(_feature_project(point, f["polyline"])[1] for f in L["lanes"] + L["connectors"]) < 12.5
                or wet[r, c] < 4.5
                or not planting_site_clear(point, L)
            ):
                continue
            h = rng.uniform(7.2, 10.4) if mature else rng.uniform(2.7, 6.6)
            az = rng.uniform(-np.pi, np.pi)
            u = np.array([math.cos(az), math.sin(az), 0])
            v = np.array([-u[1], u[0], 0])
            verts = []
            faces = []
            colors = []
            for shoot, spread, scale in [(0, 1.0, 1.0), (1, -0.72, 0.71)]:
                nring = 16 if not shoot else 10
                previous_ring = None

                def stem(t):
                    return (
                        u * (spread * h * (0.05 * t + 0.30 * t * t))
                        + v * 0.07 * h * math.sin(t * 2.1 + shoot) * t
                        + np.array([0, 0, h * (scale * t + (0.22 if shoot else 0))])
                    )

                for k in range(nring):
                    t = k / (nring - 1)
                    rad = h * (0.048 + 0.032 * (1 - t)) * (0.69 if shoot else 1)
                    for lip in (0, 1):
                        ring = len(verts)
                        for j in range(7):
                            angle = j * np.pi * 2 / 7 + 0.3 * shoot + 0.13 * t
                            n = np.array([math.cos(angle), math.sin(angle), 0.0])
                            i = len(verts)
                            verts.append(stem(t) + rad * (1 + 0.30 * lip) * n + [0, 0, lip * 0.09])
                            colors.append(
                                np.array([0.255, 0.188, 0.115])
                                * (0.74 + 0.38 * lip + 0.12 * math.sin(angle + az))
                            )
                            if previous_ring is not None:
                                nxt = (j + 1) % 7
                                faces.extend(
                                    [
                                        [previous_ring + j, previous_ring + nxt, i],
                                        [previous_ring + nxt, ring + nxt, i],
                                    ]
                                )
                        previous_ring = ring
                    if k > 2:
                        # Recurved lance leaves grow alternately from the ring scars.
                        for j in range(3):
                            angle = k * 2.39996 + j * 2.0944 + az
                            d = np.array([math.cos(angle), math.sin(angle), 0.0])
                            across = np.array([-d[1], d[0], 0.0])
                            long = h * (0.12 + 0.09 * t) * rng.uniform(0.7, 1.15)
                            root = stem(t) + rad * d
                            mid = root + d * long * 0.62 + [0, 0, long * (0.12 + 0.12 * t)]
                            tip = root + d * long + [0, 0, long * (0.42 + 0.38 * t)]
                            w = long * 0.108
                            i = len(verts)
                            verts.extend(
                                [root, mid - w * across, mid + [0, 0, w * 0.75], mid + w * across, tip]
                            )
                            faces.extend(
                                [
                                    [i, i + 1, i + 2],
                                    [i, i + 2, i + 3],
                                    [i + 1, i + 4, i + 2],
                                    [i + 2, i + 4, i + 3],
                                ]
                            )
                            colors.extend(
                                [
                                    [0.080, 0.105, 0.079],
                                    [0.10, 0.16, 0.13],
                                    [0.19, 0.25, 0.18],
                                    [0.11, 0.16, 0.118],
                                    [0.32, 0.305, 0.179],
                                ]
                            )
            model = np.asarray(verts)
            for sign in (1, -1):
                pos = model.copy()
                pos[:, :2] = sign * (pos[:, :2] + point)
                pos[:, 2] += sample_z(z, sign * point) - 0.14
                props.triangles("Spearleaf", pos, faces, colors)


def ground_dressing(out, z, L):
    """Bake the same silt, agaves, rushes and shallow-water geometry used by the game."""
    weights, wet = ecosystem(z, L)
    Image.fromarray(weights).resize((1024, 1024), Image.Resampling.BOX).save(out / "T_SiltGround.png")
    rng = np.random.default_rng(SEED + 3048)
    props = TerrainProps()
    for reach in L["river_reaches"]:
        vertices = []
        triangles = []
        for k, section in enumerate(reach["sections"]):
            left, right = section["left_xy"], section["right_xy"]
            h = section["water_level_m"]
            vertices.extend([[*left, h], [*right, h]])
            if k:
                i = 2 * k
                triangles.extend([[i - 2, i - 1, i], [i - 1, i + 1, i]])
        props.triangles("Water", vertices, triangles, [0.030, 0.047, 0.042])
    slopes = nav_slope(z)
    ford_screwpalms(props, z, L, wet, slopes)
    saltbush_stands(props, z, wet, slopes, L)

    def sample_sites(n, prob):
        prob = prob * (np.maximum(abs(X_GRID), abs(Y_GRID)) < 954)
        ids = rng.choice(prob.size, n, replace=True, p=prob.ravel().astype(float) / prob.sum(dtype=float))
        row, col = np.unravel_index(ids, z.shape)
        return zip(col - 1008, 1008 - row)

    plants = (weights[:, :, 1].astype(float) / 255) ** 1.4 + 0.015 * ((z > 5) & (z < 136))
    plants *= slopes < 29
    for cx, cy in sample_sites(8000, plants):
        zz = local_height(z, [cx, cy]) - 0.035
        if wet[1008 - cy, 1008 + cx] < -0.8:
            continue
        s = rng.uniform(0.42, 1.3)
        angle = rng.uniform(0, 6.283)
        dry = rng.uniform(0.6, 1.3)
        pigment = np.array([0.23, 0.195, 0.082]) * dry
        verts = []
        faces = []
        cols = []
        for j in range(7):
            th = angle + j * 2.39996
            dx, dy = math.cos(th), math.sin(th)
            w = rng.uniform(0.045, 0.095) * s
            hh = s * rng.uniform(0.5, 1.45)
            lean = rng.uniform(0.26, 0.73) * s
            root = np.array([cx + dx * s * 0.12, cy + dy * s * 0.12, zz])
            side = np.array([-dy * w, dx * w, 0])
            rib = root + np.array([dx * lean * 0.30, dy * lean * 0.30, hh * 0.65])
            tip = root + np.array([dx * lean, dy * lean, hh])
            i = len(verts)
            verts.extend([root - side, root + side, rib - side * 0.52, rib + side * 0.52, tip])
            faces.extend([[i, i + 1, i + 2], [i + 1, i + 3, i + 2], [i + 2, i + 3, i + 4]])
            cols.extend([pigment * 0.45, pigment * 0.53, pigment, pigment, pigment * 1.43])
        props.triangles("Rushes", verts, faces, cols)
    flora = ((z < 137) & (slopes < 28) & (wet > 4.5)) * (0.13 + (weights[:, :, 1] / 255) ** 1.3)
    for cx, cy in sample_sites(780, flora):
        if not planting_site_clear([cx, cy], L):
            continue
        zz = sample_z(z, [cx, cy]) - 0.07
        spin = rng.random() * 6.283
        s = rng.uniform(0.64, 1.85)
        verts = []
        faces = []
        cols = []
        for j in range(13):
            t = j * 2.39996 + spin
            v = np.array([np.cos(t), np.sin(t), 0])
            w = np.array([-v[1], v[0], 0])
            h = s * (0.75 + 1.0 * j / 13)
            l = s * (1.50 - 0.85 * j / 13)
            width = 0.15 * s
            root = np.array([cx, cy, zz]) + v * 0.12
            mid = root + v * l * 0.6 + [0, 0, h * 0.40]
            i = len(verts)
            verts.extend(
                [
                    root,
                    mid - width * w,
                    mid + np.array([0, 0, 0.12 * s]),
                    mid + width * w,
                    root + v * l + [0, 0, h],
                ]
            )
            faces.extend([[i, i + 1, i + 2], [i, i + 2, i + 3], [i + 1, i + 4, i + 2], [i + 2, i + 4, i + 3]])
            cols.extend(
                [
                    [0.12, 0.13, 0.068],
                    [0.115, 0.17, 0.126],
                    [0.24, 0.34, 0.24],
                    [0.13, 0.18, 0.13],
                    [0.32, 0.34, 0.19],
                ]
            )
        props.triangles("Spearleaf", verts, faces, cols)
    rockprob = ((z < 139) & (slopes < 30)) * ((0.07 + (slopes / 40).clip(0, 1)) * (0.35 + 0.65 * (wet < 45)))
    for cx, cy in sample_sites(2700, rockprob):
        s = rng.uniform(0.27, 1.4)
        theta = rng.uniform(0, 6.28)
        base = sample_z(z, [cx, cy]) - 0.18 * s
        beds = [
            local_height(z, [cx + dx * s, cy + dy * s])
            for dx, dy in ((1.55, 0), (-1.55, 0), (0, 1.1), (0, -1.1))
        ]
        if max(beds) - min(beds) > 0.83:
            continue
        base = min(beds) - 0.12 * s
        verts = []
        faces = []
        cols = []
        for ring, (r, h) in enumerate([(1, 0), (0.85, 0.48), (0.60, 0.68)]):
            for j in range(6):
                a = theta + j * 2 * np.pi / 6
                rr = r * (1 + 0.14 * math.sin(j * 31 + cx))
                verts.append(
                    [
                        cx + 1.65 * s * rr * np.cos(a),
                        cy + 1.08 * s * rr * np.sin(a),
                        base + s * (h + 0.10 * np.sin(j * 7)),
                    ]
                )
                cols.append(np.array([0.29, 0.225, 0.157]) * (0.64 + 0.25 * ring + rng.uniform(-0.06, 0.06)))
                if ring:
                    q = 6 * ring + j
                    o = 6 * ring + (j + 1) % 6
                    faces.extend([[q - 6, o - 6, q], [o - 6, o, q]])
        faces.extend([[12, 12 + j, 13 + j] for j in range(1, 5)])
        props.triangles("Shale", verts, faces, cols)
    # The ore line's sleepers settle into the bench. Two interrupted lengths of rusty
    # rail remain on each fragment, with one end displaced by the old washout.
    for rail in L.get("rail_traces", []):
        line = np.asarray(rail["polyline"])
        for station in np.arange(2, length(line) - 1, 4.3):
            center, vec = at_station(line, station)
            perp = np.array([-vec[1], vec[0]])
            row = []
            for dx, dy in ((-0.23, -2.3), (0.23, -2.3), (0.23, 2.3), (-0.23, 2.3)):
                v = center + vec * dx + perp * dy
                row.append([*v, local_height(z, v) + 0.16])
            props.triangles("Shale", row, [[0, 1, 2], [0, 2, 3]], [0.12, 0.084, 0.046])
        extent = length(line)
        for hand in (-1, 1):
            for first, last, bent in [(1.0, 0.36 * extent, False), (0.47 * extent, 0.93 * extent, True)]:
                verts = []
                faces = []
                stations = np.linspace(first, last, 2 + int((last - first) / 3))
                for i, station in enumerate(stations):
                    center, vec = at_station(line, station)
                    across = np.array([-vec[1], vec[0]])
                    displacement = 0.64 * ((station - first) / (last - first)) ** 8 if bent else 0
                    c = center + across * hand * (1.37 + displacement)
                    bed = local_height(z, c)
                    for lateral, height in [(-0.09, 0.13), (-0.09, 0.33), (0.09, 0.33), (0.09, 0.13)]:
                        verts.append([*(c + across * lateral), bed + height])
                    if i:
                        for j in range(3):
                            k = i * 4 + j
                            faces.extend([[k - 4, k, k - 3], [k - 3, k, k + 1]])
                props.triangles("Shale", verts, faces, [0.135, 0.077, 0.042])
    props.write(out / "SiltbreakDressing.glb")


def saltbush_stands(props, z, wet, slopes, L):
    """Raised alluvial margins carry small groups of woody, silver-leaved desert shrubs."""
    rng = np.random.default_rng(SEED + 134)
    weights = (
        (0.045 + 1.65 * np.exp(-(((wet - 18) / 28) ** 2))) * (slopes < 27) * (z > 4) * (z < 139) * (Y_GRID > 0)
    )
    weights *= np.clip((958 - np.maximum(abs(X_GRID), abs(Y_GRID))) / 40, 0, 1)
    sites = rng.choice(z.size, 145, replace=False, p=weights.ravel().astype(float) / weights.sum(dtype=float))
    for site in sites:
        row, col = np.unravel_index(site, z.shape)
        for _ in range(rng.integers(1, 5)):
            point = np.array([col - HALF, HALF - row]) + rng.normal(0, 7.5, 2)
            r, c = nav_rc(z.shape, point)
            if not (
                0 < r < 2016
                and 0 < c < 2016
                and slopes[r, c] < 29
                and z[r, c] > 2
                and wet[r, c] > 4.5
                and planting_site_clear(point, L)
            ):
                continue
            tall = rng.uniform(1.25, 3.45)
            twist = rng.uniform(0, 2 * math.pi)
            verts = []
            faces = []
            colors = []
            for branch in range(int(rng.integers(4, 8))):
                a = twist + branch * 2.39996 + rng.uniform(-0.35, 0.35)
                v = np.array([math.cos(a), math.sin(a), 0.0])
                across = np.array([-v[1], v[0], 0.0])
                high = tall * rng.uniform(0.55, 1.15)
                span = tall * rng.uniform(0.27, 0.77)
                root = v * 0.06
                fork = v * span * 0.34 + [0, 0, 0.46 * high]
                crown = v * span + [0, 0, 0.79 * high]
                last = None
                for center, radius in [(root, 0.053 * tall), (fork, 0.043 * tall), (crown, 0.017 * tall)]:
                    start = len(verts)
                    for i in range(5):
                        phi = i * 2 * math.pi / 5
                        verts.append(center + radius * (v * math.cos(phi) + across * math.sin(phi)))
                        colors.append([0.185, 0.132, 0.085])
                        if last is not None:
                            faces.extend(
                                [
                                    [last + i, last + (i + 1) % 5, start + i],
                                    [start + i, last + (i + 1) % 5, start + (i + 1) % 5],
                                ]
                            )
                    last = start
                for leaf in range(27):
                    a2 = twist + leaf * 2.39996 + rng.uniform(-0.22, 0.22)
                    v2 = np.array([math.cos(a2), math.sin(a2), 0])
                    side = np.array([-v2[1], v2[0], 0])
                    spread = high * rng.uniform(0.10, 0.28)
                    base = crown + 0.62 * spread * v2 + [0, 0, rng.uniform(-0.10, 0.14) * high]
                    mid = base + v2 * 0.58 * spread + [0, 0, spread * 0.34]
                    end = base + v2 * spread + [0, 0, spread * rng.uniform(0.24, 0.88)]
                    j = len(verts)
                    w = spread * rng.uniform(0.07, 0.123)
                    verts.extend([base, mid + w * side, mid + [0, 0, 0.32 * w], mid - w * side, end])
                    faces.extend(
                        [[j, j + 1, j + 2], [j, j + 2, j + 3], [j + 1, j + 4, j + 2], [j + 2, j + 4, j + 3]]
                    )
                    tone = rng.uniform(0.71, 1.25) * np.array([0.225, 0.249, 0.165])
                    colors.extend([tone * 0.74, tone * 0.89, tone * 1.09, tone * 0.95, tone * 1.16])
            model = np.asarray(verts)
            for sign in (1, -1):
                pos = model.copy()
                pos[:, :2] = sign * (pos[:, :2] + point)
                pos[:, 2] += local_height(z, sign * point) - 0.11
                props.triangles("Spearleaf", pos, faces, colors)


def planting_site_clear(point, L):
    """Keep the gravel lookout and lower approach to the ore trestle free of tall stems."""
    bridge = next(f for f in L["bridges_overhangs"] if f["id"] == "sillN")
    x, y = bridge["xy"]
    return all(np.linalg.norm(np.asarray(point) - p) > 7.2 for p in ((136, 753), (x - 36.0, y + 172.0)))


"""Oxbow Island, its jet landings, and geological cover along the canyon."""


def mesa_frame(a, b):
    # An oblique bench with wider shoulders to ENE and WSW.
    return np.array([1.08 * a + 0.15 * b, -0.445 * a + 0.953 * b])


def mesa_local(x, y):
    det = 1.08 * 0.953 + 0.445 * 0.15
    return (0.953 * x - 0.15 * y) / det, (0.445 * x + 1.08 * y) / det


def peak_under(z, pts):
    pp = np.rint(pts).astype(int)
    return z[1008 - pp[..., 1], 1008 + pp[..., 0]]


def refuge_stamps(z, L):
    """Pick existing cliff shoulders first. Preserve every main route's turning strip."""
    roads = {r["id"]: r for r in L["lanes"] + L["connectors"] + L["ramps"]}

    def samples(r, step):
        p = np.array(r["polyline"])
        s = np.arange(0, length(p) + 0.01, step)
        return np.array([at_station(p, v)[0] for v in s])

    network = np.concatenate([samples(r, 5) for r in roads.values()])
    available = nav_overheads(z, nav_clear(nav_slope(z)), L["bridges_overhangs"])
    channel_samples = (
        np.concatenate([np.asarray(f["polyline"])[::8] for f in L.get("river_reaches", [])])
        if L.get("river_reaches")
        else []
    )
    safe_sites = []
    for roof in L["bridges_overhangs"]:
        for key in ("upper_path", "lower_path"):
            path = roof.get(key, [])
            if len(path) > 1:
                safe_sites.extend(samples({"polyline": path}, 4))
    if safe_sites:
        network = np.concatenate([network, np.asarray(safe_sites)])
    done = set()
    placed = []
    selected = []
    for rid, route in roads.items():
        if rid in done:
            continue
        ramp = rid.startswith("ramp_")
        if ramp:
            pair = "ramp_" + {"north": "south", "south": "north", "west": "east", "east": "west"}[rid[5:]]
        else:
            pair = route.get("mirror_id", rid)
        done.update([rid, pair])
        p = np.array(route["polyline"])
        D = length(p)
        count = max(1, int(np.ceil(D / 91)))
        if pair == rid and count % 2:
            count += 1
        marks = (np.arange(count) + 0.5) * (D / count)
        if pair == rid:
            marks = marks[marks < D / 2]
        if ramp:
            marks = np.array([D / 2])
        # The wash entrance shares the spawn fan. A second turnout gives a choice
        # of sheltered banks before the first long leg downstream.
        if rid == "west":
            marks = np.r_[marks, 165.0, 312.0, 365.0]
        if rid == "cattleW":
            marks = np.r_[marks, 470.0, 545.0]
        if rid == "pilgrimW":
            marks = np.r_[marks, 62.0]
        for i, station in enumerate(marks):
            # Shared coverage at ramps and link junctions.
            previous = None
            for f in selected:
                if "stand_xy" not in f:
                    continue
                ss, off, closest = _feature_project(np.array(f["stand_xy"]), p)
                if (
                    abs(ss - station) < 28
                    and off < 53
                    and max(abs(peak_under(z, [f["stand_xy"]])[0] - sample_z(z, closest)), 0) < 7
                ):
                    previous = f
                    break
            if previous is not None:
                previous.setdefault("route_ids", []).append(rid)
                mate = next(g for g in selected if g["id"] == previous["mate"])
                mate.setdefault("route_ids", []).append(pair)
                continue
            lip = i % 3 == 1 or rid == "middle" and i % 2 == 0 or ramp
            best = None
            at_mark, _ = at_station(p, station)
            near_deck = any(np.linalg.norm(at_mark - np.asarray(f["xy"])) < 130 for f in L["bridges_overhangs"])
            shifts = (0, -8, 8, -15, 15, -23, 23, -30, 30)
            for ds in shifts:
                t0, u = at_station(p, station + ds)
                side = np.array([-u[1], u[0]])
                for sg in (-1, 1):
                    for off in (46, 52, 40, 35):
                        stand = t0 + sg * off * side
                        bridge_margin = min([np.linalg.norm(stand - a) for a in safe_sites] or [1000])
                        if bridge_margin < 27 or np.min(np.linalg.norm(network - stand, axis=1)) < 28.5:
                            continue
                        arrival = np.linspace(t0, stand, 13)
                        rr = HALF - np.rint(arrival[:, 1]).astype(int)
                        cc = HALF + np.rint(arrival[:, 0]).astype(int)
                        entry_cost = 8 * np.count_nonzero(~available[rr, cc])
                        for direction, bias in ((1, 0), (1, 0.36), (-1, 0.2)):
                            aim = direction * u + sg * bias * side
                            aim /= np.linalg.norm(aim)
                            n = np.array([-aim[1], aim[0]])
                            crest = stand + 16 * aim
                            span = np.array([crest - 8 * n, crest, crest + 8 * n])
                            if np.max(np.abs(span)) > 949:
                                continue
                            dis = min(np.linalg.norm(network - e, axis=1).min() for e in span)
                            if dis < 26.5:
                                continue
                            if (
                                placed
                                and min(
                                    np.min(np.linalg.norm(np.asarray(placed) - e, axis=1))
                                    for e in (stand, crest)
                                )
                                < 29
                            ):
                                continue
                            zroad = sample_z(z, t0)
                            stand_z = peak_under(
                                z, np.array([stand, stand + 5 * n, stand - 5 * n, (stand + t0) * 0.5])
                            )
                            front = peak_under(z, span)
                            # Test cheap clearances before grading. Prefer landing on local ground and borrowing real rock.
                            native = not lip and front.min() - stand_z[0] >= 17 and np.ptp(stand_z) < 2
                            near = min([np.linalg.norm(crest - e) for e in placed] + [100])
                            avoid = min(
                                np.linalg.norm(stand - np.array(sh["xy"])) for sh in L["jet_only_shelves"]
                            )
                            score = (
                                (35 if native else 0)
                                + min(near, 46) * 0.6
                                + min(dis, 32) * 0.6
                                + min(avoid, 68) * 0.5
                            )
                            score -= (
                                np.minimum(abs(stand_z - zroad), 25).mean() * 0.9
                                + abs(ds) * 0.25
                                + abs(off - 39) * 0.13
                            )
                            score -= max(0, (52 - avoid)) * 2
                            score -= entry_cost + 1.2 * np.ptp(stand_z)
                            if lip:
                                score -= 2.1 * max(0, front.max() - min(zroad, stand_z[0]) - 7)
                            if abs(stand_z[0] - zroad) > 13:
                                score -= 65
                            # A cutbank can borrow rock already rising above a route.
                            # Prefer the lower platform where a headwall already exists.
                            local_rise = front.min() - stand_z[0]
                            score += 2.7 * np.clip(local_rise, -6, 15)
                            if len(channel_samples) and (
                                np.min(np.linalg.norm(channel_samples - crest, axis=1)) < 25
                                or np.min(np.linalg.norm(channel_samples - stand, axis=1)) < 17
                            ):
                                score -= 270
                            if np.linalg.norm(stand) < 185 and not ramp:
                                score -= 12
                            if best is None or score > best[0]:
                                best = (score, stand, crest, t0, aim, n, native)
            if best is None:
                # Where routes exactly converge, their common bank may lie farther from one centreline.
                t0, aim = at_station(p, station)
                n = np.array([-aim[1], aim[0]])
                side = max((-1, 1), key=lambda sg: np.linalg.norm(network - (t0 + sg * 49 * n), axis=1).min())
                stand = t0 + side * 49 * n
                crest = stand + 16 * aim
                best = (0, stand, crest, t0, aim, n, False)
            _, stand, crest, t0, aim, n, native = best
            ident = rid + "_" + str(i + 1).zfill(2)
            mate = pair + "_" + str(i + 1).zfill(2) + ("_r" if pair == rid else "")
            base = local_height(z, stand)
            pad_estimate = local_height(z, t0 + (stand - t0) * min(0.58, 21 / np.linalg.norm(stand - t0)))
            if not native and (base > 137 or local_height(z, crest) < 22):
                lip = True
            h = (
                7.7
                if lip
                else max(17.8, min(65, local_height(z, crest) - base))
                if native
                else 17.4 + 1.1 * (0.5 + 0.5 * math.cos(station * 0.071))
            )
            f = dict(
                id=ident,
                mate=mate,
                name=("Shale lip " if lip else "Basal outcrop ") + ident,
                route_id=rid,
                xy=xy(crest),
                crest_xy=xy(crest),
                stand_xy=xy(stand),
                turnout_xy=xy(t0),
                peek_toward=xy(aim),
                polyline=xy([crest - 10 * n, crest + 10 * n]),
                width_m=7.0,
                height_m=round(h, 3),
                natural_wall=bool(native),
                shape_phase=round(float((station * 0.072) % 6.28), 4),
                purpose="Fire over the silt shoulder with both arms."
                if lip
                else "Hide the full chassis against the escarpment during the heat cycle.",
            )
            g = {**f, "id": mate, "mate": ident, "name": f["name"] + " / opposite bank", "route_id": pair}
            for k in ("xy", "crest_xy", "stand_xy", "turnout_xy", "peek_toward", "polyline"):
                g[k] = xy(-np.array(g[k]))
            key = "hull_down_ridges" if lip else "full_cover_walls"
            L[key].extend([f, g])
            selected.extend([f, g])
            placed.extend([crest, -crest, stand, -stand])
    # At the Willow confluence the upper and lower lines run past the same
    # backswale. Its broken gravel brow serves both routes from the open side.
    for sign, tag, rid, mate in ((1, "W", "west", "willow_lip_E"), (-1, "E", "east", "willow_lip_W")):
        stand = np.array([48.0, 570.0]) * sign
        crest = stand + np.array([-16.0, 0.0]) * sign
        turn = _feature_project(stand, roads[rid]["polyline"])[2]
        link = "cattleW" if sign == 1 else "cattleE"
        secondary = _feature_project(stand, roads[link]["polyline"])[2]
        f = dict(
            id="willow_lip_" + tag,
            mate=mate,
            name="Willow backswale",
            route_id=rid,
            xy=xy(crest),
            crest_xy=xy(crest),
            stand_xy=xy(stand),
            turnout_xy=xy(turn),
            secondary_turnouts_xy=[xy(secondary)],
            peek_toward=[-sign, 0.0],
            polyline=xy([crest + [0, -10], crest + [0, 10]]),
            width_m=7.0,
            height_m=7.7,
            natural_wall=False,
            shape_phase=0.8,
            purpose="Trade over a low gravel brow at the junction of the two approaches.",
        )
        L["hull_down_ridges"].append(f)
        selected.append(f)
    # The northern river shoulder also has a side entrance from the bedding-plane
    # connector. Both entrances lead to the same real firing platform.
    for ident, route in [("middle_10", "pilgrimW"), ("middle_10_r", "pilgrimE")]:
        f = next(q for q in selected if q["id"] == ident)
        f["secondary_turnouts_xy"] = [xy(_feature_project(f["stand_xy"], roads[route]["polyline"])[2])]
    return selected


def seat_deployment(z, L):
    """Move any scraped slot to the nearest flat 12.4 m footprint inside the same fan."""
    clear = nav_overheads(z, nav_clear(nav_slope(z), 6.2), L["bridges_overhangs"], radius=6.2)
    first, second = L["spawns"]
    slots = np.array(first["slots_xy"], dtype=float)
    center = np.asarray(first["xy"])
    nearby = sorted(
        ((i, j) for i in range(-16, 17) for j in range(-16, 17)), key=lambda p: p[0] * p[0] + p[1] * p[1]
    )
    for k, p in enumerate(slots.copy()):
        if clear[nav_rc(z.shape, p)] and clear[nav_rc(z.shape, -p)]:
            continue
        for offset in nearby:
            new = p + offset
            if np.linalg.norm(new - center) > first["radius_m"] - 6.2:
                continue
            if not clear[nav_rc(z.shape, new)] or not clear[nav_rc(z.shape, -new)]:
                continue
            if np.min(np.linalg.norm(np.delete(slots, k, axis=0) - new, axis=1)) < 14:
                continue
            slots[k] = new
            break
        else:
            raise ValueError("No full-footprint deployment space near " + str(p))
    first["slots_xy"] = xy(slots)
    second["slots_xy"] = xy(-slots)


def oxbow_island(z, L):
    sl, x, y = district_window(-304, -340, 304, 340)
    a, b = mesa_local(x, y)
    # Differential erosion sculpts the cap's outside facets. Preserve wide angles
    # of approach and both cleft landings at the NE/SW corners.
    warp = np.minimum(1, np.abs(a - b) / 34) * np.sin((a + b) / 25) * 2.8
    aa = a + warp
    bb = b - 0.6 * warp
    qx = np.abs(aa) - 37
    qy = np.abs(bb) - 37
    rim = np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - 45
    crest = np.clip(1 - np.maximum(rim, 0) / 8, 0, 1)

    def stair(s, h):
        u = np.clip((np.abs(s) - 78) / 99, 0, 1)
        lateral = np.clip(1 - (np.abs(h) - 34) / 9, 0, 1)
        return (1 - u * u * (3 - 2 * u)) * lateral

    hill = np.maximum(crest, np.maximum(stair(a, b), stair(b, a)))
    # Bedding fans gently into the long northwest and southeast shoulders.
    # The opposite diagonal clefts have a distinct upper and lower landing.
    along = (aa - bb) * 0.707107
    across = (aa + bb) * 0.707107
    fan_rise = 1 - np.clip((abs(along) - 78) / 99, 0, 1)
    fan_width = np.clip((62.0 - abs(across)) / 18, 0, 1)
    hill = np.maximum(hill, fan_rise * fan_width)
    # A slight folded cap-rock outcrop is confined well inside the shelf rim.
    diag = np.minimum(abs(a - 83) + abs(b - 83), abs(a + 83) + abs(b + 83))

    def ledge(cx, cy):
        j = np.abs(a - cx) - 9
        k = np.abs(b - cy) - 9
        return np.hypot(np.maximum(j, 0), np.maximum(k, 0)) + np.minimum(np.maximum(j, k), 0) - 8

    shelves = np.clip(1 - np.maximum(np.minimum(ledge(83, 83), ledge(-83, -83)), 0) / 5, 0, 1)
    levels = [sample_z(z, sign * mesa_frame(116, 83)) for sign in (1, -1)]
    floor = float(np.mean(levels))
    top = floor + 34.0
    pad = floor + 17.5
    # Adjacent aprons sit at the same sediment datum as the shelf approaches.
    radius = np.hypot(a * 0.91, b * 0.91)
    apron = mesa_smooth((158.0 - radius) / 29.0)
    # Four gravel tongues connect to the island. The cutoff follows each tongue,
    # leaving the other parts of the river braid at their natural elevations.
    for parallel, across_bank in ((a, b), (b, a)):
        apron = np.maximum(
            apron,
            mesa_smooth((236.0 - np.abs(parallel)) / 32.0) * mesa_smooth((68.0 - np.abs(across_bank)) / 20.0),
        )
    region = z[sl]
    region[:] = region * (1 - apron) + floor * apron
    terrain = np.maximum((top - floor) * hill, (pad - floor) * shelves)
    region[:] = np.where(terrain > 0, np.maximum(region, floor + terrain), region)
    waypoint(
        L,
        "landmarks",
        "sundial",
        "Oxbow Island",
        [0, 0],
        "Two branches of the river divide around an eroded island of caprock. Gravel ramps climb four faces, with two broken shelves above the water.",
        top_m=top,
    )
    for d, (ax, ay) in {"north": (0, 1), "south": (0, -1), "west": (-1, 0), "east": (1, 0)}.items():
        pts = [xy(mesa_frame(ax * s, ay * s)) for s in (176, 160, 124, 84, 48, 0)]
        L["ramps"].append(
            dict(
                id="ramp_" + d,
                name=d.title() + " island ramp",
                xy=pts[2],
                polyline=pts,
                width_m=56,
                height_m=34,
                bottom_m=floor,
                top_m=top,
                approach_xy=pts[0],
                summit_xy=pts[-2],
                purpose="A graded natural bedding plane into the center, wide enough for a paired push.",
            )
        )
    for sign, tag in [(1, "NE"), (-1, "SW")]:

        def pt(a, b):
            return xy(sign * mesa_frame(a, b))

        poly = [
            pt(a, b)
            for a, b in [(66, 75), (75, 66), (91, 66), (100, 75), (100, 91), (91, 100), (75, 100), (66, 91)]
        ]
        ff = dict(
            id="cleft_" + tag,
            name=tag + " Cleft",
            xy=pt(83, 83),
            polygon=poly,
            height_m=17.5,
            top_m=pad,
            approach_xy=pt(116, 83),
            landing_xy=pt(91, 83),
            summit_takeoff_xy=pt(80, 80),
            summit_xy=pt(62, 62),
            summit_top_m=top,
            purpose="Jet to the split slab, cool in its lee, then jump the last face to the bench.",
        )
        L["jet_only_shelves"].append(ff)


def alluvial_refuges(z, L):
    """Cut small, asymmetric shelter coves into the existing bench and bank surfaces."""
    base = z.copy()
    items = refuge_stamps(z, L)
    access = []
    for f in items:
        s = np.asarray(f["stand_xy"])
        p = np.asarray(f["crest_xy"])
        road = np.asarray(f["turnout_xy"])
        aim = p - s
        aim /= np.linalg.norm(aim)
        cross = np.array([-aim[1], aim[0]])
        run = s - road
        D = np.linalg.norm(run)
        arrival = run / D
        lat = np.array([-arrival[1], arrival[0]])
        sl, x, y = district_window(*(np.minimum(road, p) - 54), *(np.maximum(road, p) + 54))
        h = (x - s[0]) * aim[0] + (y - s[1]) * aim[1]
        n = (x - s[0]) * cross[0] + (y - s[1]) * cross[1]
        along = (x - road[0]) * arrival[0] + (y - road[1]) * arrival[1]
        offset = (x - road[0]) * lat[0] + (y - road[1]) * lat[1]
        nominal = f["height_m"]
        lip = f in L["hull_down_ridges"]
        toe = local_height(base, road + arrival * 26.0)
        crown = local_height(base, p)
        low = np.clip(crown - nominal, toe - 0.43 * max(1, D - 28), toe + 0.38 * max(1, D - 28))
        low = max(0.2, float(low))
        for entrance in f.get("secondary_turnouts_xy", []):
            e = np.asarray(entrance)
            crossrun = s - e
            span = np.linalg.norm(crossrun)
            shoulder = e + crossrun * min(1.0, 25.0 / span)
            # An intake on the other side of a junction constrains how far the
            # cove can be cut into the existing bench.
            low = max(low, local_height(base, shoulder) - 0.34 * max(2.0, span - 29.0))
        if not lip and f["natural_wall"]:
            low = min(low, local_height(base, s))
        # The road enters through the open side of the recess. The opposite bank
        # rises back to the swept crest and joins the undisturbed hillside.
        ramp = toe + (low - toe) * np.clip((along - 18.0) / max(4, D - 23.0), 0, 1)
        skin = (
            mesa_smooth((along - 17) / 6.0)
            * mesa_smooth((D + 11 - along) / 7.0)
            * mesa_smooth((15.0 - abs(offset)) / 7.0)
        )
        region = z[sl]
        region[:] = region * (1 - skin) + ramp * skin
        wave = np.sin(n / 11.0 + f["shape_phase"]) * 1.8 * np.clip((abs(n) - 7) / 17, 0, 1)
        q = np.clip((h - 6.0 - wave) / 7.2, 0, 1)
        shaped = low + nominal * mesa_smooth(q)
        # A low floor and a flush, original-height brow. Rounded wings erode
        # outward into a larger gravel pocket, and do not make a freestanding wall.
        wing = mesa_smooth((30.0 + 4.0 * np.sin(h / 13.0 + f["shape_phase"]) - abs(n)) / 17.0)
        patch = wing * mesa_smooth((h + 21.0) / 12.0) * mesa_smooth((42.0 - h) / 15.0)
        if f["natural_wall"]:
            patch *= mesa_smooth((14.0 - h) / 7.0)
        region[:] = region * (1 - patch) + shaped * patch
        access.append((road, s, low))
        access.extend((np.asarray(e), s, low) for e in f.get("secondary_turnouts_xy", []))
    # Finish the side entrance after every bluff has been seated; a subsequent
    # nearby shoulder must not leave a vertical step between the turnout and pad.
    for road, stand, low in access:
        D = np.linalg.norm(stand - road)
        v = (stand - road) / D
        across = np.array([-v[1], v[0]])
        sl, x, y = district_window(*(np.minimum(road, stand) - 24), *(np.maximum(road, stand) + 24))
        d = (x - road[0]) * v[0] + (y - road[1]) * v[1]
        n = (x - road[0]) * across[0] + (y - road[1]) * across[1]
        toe = local_height(base, road + v * 26.0)
        target = toe + (low - toe) * np.clip((d - 26.0) / max(1, D - 29.0), 0, 1)
        k = (
            mesa_smooth((d - 18.0) / 4.2)
            * mesa_smooth((D + 9.0 - d) / 5.0)
            * mesa_smooth((12.3 - abs(n)) / 4.1)
        )
        z[sl] = z[sl] * (1 - k) + target * k
    z[:] = (z + z[::-1, ::-1]) * 0.5
    # Preserve the core 40 m walking strips and both physical levels of crossings.
    setback = np.full(z.shape, 100, np.float32)
    paths = [r["polyline"] for r in L["lanes"] + L["connectors"] + L["ramps"]]
    for roof in L["bridges_overhangs"]:
        paths.extend(p for p in (roof.get("upper_path", []), roof.get("lower_path", [])) if len(p) > 1)
    for path in paths:
        for a, b in zip(path, path[1:]):
            carve_segment(setback, a, b, 22.85)
    t = mesa_smooth(setback / 3.3)
    z[:] = z * t + base * (1 - t)
    z[:] = (z + z[::-1, ::-1]) * 0.5
    for road, stand, low in access:
        D = np.linalg.norm(stand - road)
        v = (stand - road) / D
        lat = np.array([-v[1], v[0]])
        sl, x, y = district_window(*(np.minimum(road, stand) - 26), *(np.maximum(road, stand) + 26))
        d = (x - road[0]) * v[0] + (y - road[1]) * v[1]
        n = (x - road[0]) * lat[0] + (y - road[1]) * lat[1]
        high = local_height(base, road)
        target = high + (low - high) * np.clip(d / max(D - 3.0, 1), 0.0, 1.0)
        width = 13.0 + 9.0 * (1 - np.clip((d - 9.0) / (D - 12), 0, 1))
        k = (
            mesa_smooth((width - abs(n)) / (width - 6.6))
            * mesa_smooth((d + 6) / 9.0)
            * mesa_smooth((D + 9.0 - d) / 5.0)
        )
        z[sl] = z[sl] * (1 - k) + target * k
    z[:] = (z + z[::-1, ::-1]) * 0.5
    for f in items:
        low = local_height(z, f["stand_xy"])
        if not f["natural_wall"]:
            a = np.asarray(f["stand_xy"])
            p = np.asarray(f["crest_xy"])
            u = p - a
            u /= np.linalg.norm(u)
            v = np.array([-u[1], u[0]])
            sl, x, y = district_window(*(p - 30), *(p + 30))
            h = (x - a[0]) * u[0] + (y - a[1]) * u[1]
            n = (x - a[0]) * v[0] + (y - a[1]) * v[1]
            rise = f["height_m"]
            shoulder = low + rise * mesa_smooth((h - 4.6) / 8.2)
            k = (
                mesa_smooth((17.0 - abs(n)) / 9.0)
                * mesa_smooth((h - 1.0) / 6.8)
                * mesa_smooth((33.0 - h) / 8.0)
            )
            z[sl] = z[sl] * (1 - k) + shoulder * k
    z[:] = (z + z[::-1, ::-1]) * 0.5
    # Keep the final smoothing of the rock brows and side approaches outside
    # the 40 m drive strips, including where a second route crosses a turnout.
    z[:] = z * t + base * (1 - t)
    z[:] = (z + z[::-1, ::-1]) * 0.5
    for road, stand, low in access:
        run = stand - road
        D = np.linalg.norm(run)
        along = run / D
        sideways = np.array([-along[1], along[0]])
        intervals = np.linspace(0, D, 2 * int(D) + 1)
        trial = road + intervals[:, None] * along
        distances = _sight_height(setback, HALF - trial[:, 1], HALF + trial[:, 0])
        boundary = intervals[(distances < 1.0) & (intervals <= D - 5.0)]
        edge = boundary[-1] if len(boundary) else 0.0
        sl, x, y = district_window(*(np.minimum(road, stand) - 18), *(np.maximum(road, stand) + 18))
        d = (x - road[0]) * along[0] + (y - road[1]) * along[1]
        n = (x - road[0]) * sideways[0] + (y - road[1]) * sideways[1]
        # Each point across the entrance starts on the real crossfall of the
        # original road shoulder. At the stand the entire mech footprint is flat.
        bx = road[0] + along[0] * edge + sideways[0] * n
        by = road[1] + along[1] * edge + sideways[1] * n
        ground = _sight_height(base, HALF - by, HALF + bx)
        u = np.clip((d - edge) / max(1.0, D - 3.5 - edge), 0, 1)
        target = np.where(d < edge, base[sl], ground + (low - ground) * u)
        blend = (
            mesa_smooth((14.0 - np.abs(n)) / 6.0)
            * mesa_smooth((D + 8.0 - d) / 4.0)
            * mesa_smooth((d + 1.0) / 3.0)
        )
        blend *= mesa_smooth(setback[sl] / 1.35)
        z[sl] += blend * (target - z[sl])
    z[:] = (z + z[::-1, ::-1]) * 0.5
    for f in items:
        f["height_m"] = round(local_height(z, f["crest_xy"]) - local_height(z, f["stand_xy"]), 3)
        f["height_reference"] = "rise from the shelter floor to the rock brow"
    for f in items:
        stand = np.asarray(f["stand_xy"])
        f["route_ids"] = [
            r["id"]
            for r in L["lanes"] + L["connectors"] + L["ramps"]
            if r["id"] != f["route_id"] and _feature_project(stand, r["polyline"])[1] <= 54.99
        ]
    seat_deployment(z, L)


def strath_build():
    L = new_layout()
    L["name"] = "Redwater Canyon"
    draw_routes(L)
    z = build_canyons(L)
    # Set a small scoured pool at the low point of the outer drainage to the survey datum.
    rr, cc = np.unravel_index(np.argmin(z), z.shape)
    lowest = float(z[rr, cc])
    for sign in (1, -1):
        cx, cy = sign * (cc - HALF), sign * (HALF - rr)
        sl, x, y = district_window(cx - 67, cy - 65, cx + 67, cy + 65)
        radius = np.hypot((x - cx) / 66.0, (y - cy) / 64.0)
        z[sl] -= lowest * mesa_smooth(1 - radius)
    z[:] = np.maximum(0.0, np.minimum(z, z[::-1, ::-1]))
    strath_sight_breaks(z, L)
    finish_canyon_landmarks(L, z)
    strath_riverbed(z, L)
    oxbow_island(z, L)
    alluvial_refuges(z, L)
    # Place the physical datum in the deepest part of the seasonal drainage.
    # A global constant translation retains every slope, cover rise and sightline.
    z[:] = np.clip(z, 0, 150)
    z[z < 1e-5] = 0
    return z, L


def mesa_mobility(z, L):
    """Metric-matched comparison to the reference study. All positions are sampled at 2 m."""
    heights = z[::2, ::2]
    east = np.arange(heights.shape[1]) * 2 - HALF
    north = HALF - np.arange(heights.shape[0]) * 2
    x, y = east[None, :], north[:, None]
    along = np.where(abs(y) > abs(x), np.sign(y) * x, np.sign(x) * y)
    rim_foot = 951.0 + 10 * np.sin(along / 103) + 5.5 * np.sin(along / 52 + 0.7) + 2.2 * np.sin(along / 18)
    inside = np.maximum(abs(x), abs(y)) <= rim_foot
    dy, dx = np.gradient(heights, 2)
    clear = inside & (np.hypot(dx, dy) <= math.tan(math.radians(47.9)))
    deck_reach = np.zeros_like(clear)
    for roof in L["bridges_overhangs"]:
        x0, y0, x1, y1 = roof["bounds_xy"]
        deck = (east[None, :] >= x0) & (east[None, :] <= x1) & (north[:, None] >= y0) & (north[:, None] <= y1)
        clear &= ~(deck & (heights + 14.38 > roof["bottom_m"]) & (heights < roof["top_m"]))
        if roof.get("upper_path"):
            deck_reach |= (
                (east[None, :] >= x0 + 2.5)
                & (east[None, :] <= x1 - 2.5)
                & (north[:, None] >= y0 + 2.5)
                & (north[:, None] <= y1 - 2.5)
                & (heights <= roof["top_m"])
            )
    padded = np.pad(clear, 1, constant_values=False)
    wide = clear.copy()
    for j in range(3):
        for i in range(3):
            wide &= padded[j : j + len(north), i : i + len(east)]
    s = L["spawns"][0]["xy"]
    rc = (round((HALF - s[1]) / 2), round((HALF + s[0]) / 2))
    ground = nav_regions(wide, [[rc]])[0]
    # A deck contributes XY only once. Its approach, deck and underpass are tested independently.
    both = ground & deck_reach
    foot = ground | deck_reach
    threshold = float(np.quantile(heights[inside], 0.75))
    quarter = inside & (heights >= threshold)
    rate = 100 * np.count_nonzero(foot & inside) / np.count_nonzero(inside)
    highrate = 100 * np.count_nonzero(ground & quarter) / np.count_nonzero(quarter)
    grid = np.zeros_like(ground)
    grid[::5, ::5] = True
    rr, cc = np.where(grid & ground)
    rays = []
    for ang in np.arange(16) * math.pi / 8:
        end = 50 * np.array([math.sin(ang), math.cos(ang)])
        cuts = [0.0, 1.0]
        for d in end:
            if abs(d) > 1e-7:
                cuts.extend(np.arange(0.5, abs(d), 1) / abs(d))
        t = np.unique(np.clip(cuts, 0, 1))
        t = np.unique(np.r_[t, (t[1:] + t[:-1]) / 2])
        offsets = set()
        for s1 in (-1, 1):
            for s2 in (-1, 1):
                offsets.update(
                    map(tuple, np.floor(t[:, None] * end + 0.5 + 1e-8 * np.array([s1, s2])).astype(int))
                )
        ok = np.ones(len(rr), bool)
        for dr, dc in offsets:
            ok &= ground[np.clip(rr + dr, 0, len(north) - 1), np.clip(cc + dc, 0, len(east) - 1)]
        rays.append(ok)
    rays = np.asarray(rays)
    crosses = rays[:4] & rays[4:8] & rays[8:12] & rays[12:]
    openrate = 100 * float(crosses.any(axis=0).mean())
    metrics = dict(
        area_inside_km2=round(4e-6 * int(inside.sum()), 4),
        connected_area_km2=round(4e-6 * int((foot & inside).sum()), 4),
        connected_pct=round(float(rate), 2),
        upper_ground_threshold_m=round(threshold, 3),
        reachable_upper_ground_pct=round(float(highrate), 2),
        ground_and_deck_same_xy_m2=int(4 * both.sum()),
        cross_100m_pct=round(openrate, 2),
        cross_tested_origins=len(rr),
        grid_m=2.0,
        max_slope_deg=47.9,
        body_height_m=14.38,
        capsule_radius_m=2.5,
        previous={"connected_pct": 24.42, "reachable_upper_ground_pct": 0.0, "cross_100m_pct": 1.31},
        reference={"connected_pct": 72.35, "reachable_upper_ground_pct": 60.89, "cross_100m_pct": 5.43},
        passed=bool(rate >= 65 and highrate >= 45 and openrate >= 5 and both.any()),
    )
    return metrics, dict(
        ground=ground,
        foot=foot,
        upper=ground & quarter,
        inside=inside,
        z=heights,
        x=east,
        y=north,
        rr=rr,
        cc=cc,
        cross=crosses,
    )


def mesa_lateral_traverses(z, L, foot, data):
    """Choose actual two-way, off-route movements on the upland and verify at native resolution."""
    route_points = np.concatenate(
        [
            np.asarray([at_station(r["polyline"], s)[0] for s in np.arange(0, length(r["polyline"]), 7)])
            for r in L["lanes"] + L["connectors"]
        ]
    )
    r, c = data["rr"], data["cc"]
    x = data["x"][c]
    y = data["y"][r]
    rng = np.random.default_rng(611)
    best = []
    needed = (y > 45) & (np.abs(x) < 820) & (np.abs(y) < 820) & data["cross"].any(axis=0)
    for idx in rng.permutation(np.flatnonzero(needed))[:2000]:
        p = np.array([x[idx], y[idx]])
        offset = float(np.min(np.linalg.norm(route_points - p, axis=1)))
        if offset < 52:
            continue
        choices = np.flatnonzero(data["cross"][:, idx])
        for j in choices[:1]:
            ang = j * math.pi / 8
            score = min(offset, 195) + 0.8 * sample_z(z, p) + 12 * len(choices)
            best.append((score, p, ang))
    paths = []
    admitted = []
    for score, p, ang in sorted(best, key=lambda s: -s[0]):
        if any(np.linalg.norm(p - other) < 260 for other in admitted):
            continue
        axes = [np.array([math.cos(ang), -math.sin(ang)]), np.array([math.sin(ang), math.cos(ang)])]
        ends = [(p - 100 * v, p + 100 * v) for v in axes]
        if not all(
            foot[HALF - np.rint(ps[:, 1]).astype(int), HALF + np.rint(ps[:, 0]).astype(int)].all()
            for a, b in ends
            for ps in [np.linspace(a, b, 403)]
        ):
            continue
        admitted.append(p)
        for k, (a, b) in enumerate(ends):
            paths.append(
                dict(
                    id=f"open_{len(admitted)}_{k + 1}",
                    polyline=xy([a, p, b]),
                    height_m=round(sample_z(z, p), 2),
                    purpose="Measured 200 m ground-level traverse across the open shoulder.",
                )
            )
        if len(admitted) == 2:
            break
    return paths


def mesa_movement_figure(out, L, M, D):
    surface = D["z"]
    dy, dx = np.gradient(surface, 2)
    shade = np.clip((0.56 - 0.56 * dx - 0.72 * dy) / np.sqrt(1 + dx * dx + dy * dy), -0.7, 1)
    colors = np.empty((*surface.shape, 3), dtype=np.float32)
    colors[:] = [0.16, 0.20, 0.19]
    colors[D["inside"]] = [0.34, 0.38, 0.34]
    colors[D["foot"]] = [0.90, 0.77, 0.55]
    colors[D["upper"]] = [0.41, 0.84, 0.73]
    colors *= 0.85 + 0.15 * shade[:, :, None]
    fig, ax = canyon_canvas(L, "Movement survey")
    canyon_map_base(ax, np.uint8(255 * np.clip(colors, 0, 1)), True)
    for r in L["playtest_traverses"]:
        pts = np.array(r["polyline"])
        ax.plot(
            *pts.T, color="#fff8de", lw=1.7, path_effects=[pe.withStroke(linewidth=3.2, foreground="#34433d")]
        )
    for f in L["spawns"]:
        ax.scatter(*f["xy"], s=50, marker="^", c="white", ec="#283b35", linewidth=0.8)
    for i, f in enumerate(L["bridges_overhangs"]):
        west, south, east, north = f["bounds_xy"]
        ax.add_patch(
            Rectangle(
                (west, south), east - west, north - south, fill=False, edgecolor="white", hatch="///", lw=1
            )
        )
    canyon_panel(fig, 0.823, "Reachable inside the perimeter")
    canyon_text(fig, 0.635, 0.762, f"{M['connected_pct']:.1f}%", 29, fontweight="bold")
    canyon_text(fig, 0.635, 0.696, f"{M['connected_area_km2']:.2f} of {M['area_inside_km2']:.2f} km²", 13)
    canyon_rule(fig, 0.64)
    canyon_panel(fig, 0.60, "Reachable upper ground")
    canyon_text(fig, 0.635, 0.547, f"{M['reachable_upper_ground_pct']:.1f}%", 24, fontweight="bold")
    canyon_text(
        fig,
        0.635,
        0.48,
        "of the highest quarter of terrain is\nconnected to the spawns on foot.",
        10.4,
        linespacing=1.5,
    )
    canyon_rule(fig, 0.393)
    canyon_panel(fig, 0.352, "Movement key")
    for k, (col, text) in enumerate(
        [
            ("#e5c48c", "Ground reachable on foot"),
            ("#68d6ba", "Reachable upper ground"),
            ("#566157", "Isolated or blocked ground"),
            ("#fff8de", "Verified lateral traverses"),
        ]
    ):
        y = 0.295 - 0.042 * k
        fig.add_artist(Rectangle((0.638, y - 0.012), 0.028, 0.014, transform=fig.transFigure, color=col))
        canyon_text(fig, 0.679, y, text, 10)
    canyon_save(fig, out / "playable_ground.png")


def redwater_target_range(z, point, targets, target_heights, labels, roofs, eye_m=12.29):
    """Farthest visible target from a fractional terrain pose, respecting upper-deck elevations."""
    half = (len(z) - 1) // 2
    a = np.asarray(point, float)
    source = float(_sight_height(z, half - a[1], half + a[0])) + eye_m
    delta = targets - a
    target_z = target_heights + eye_m
    difference = target_z - source
    ranges = np.linalg.norm(delta, axis=1)
    active = np.flatnonzero(ranges > 0)
    for roof in roofs:
        x0, y0, x1, y1 = roof["bounds_xy"]
        starts = np.broadcast_to(np.array([a[0], a[1], source])[:, None], (3, len(active)))
        directions = np.stack((delta[active, 0], delta[active, 1], difference[active]))
        active = active[
            ~_sight_box_hit(starts, directions, (x0, y0, roof["bottom_m"]), (x1, y1, roof["top_m"]))
        ]
    for divisor in (2, 4, 8, 16, 32):
        for numerator in range(1, divisor, 2):
            t = numerator / divisor
            xy = a + delta[active] * t
            ground = _sight_height(z, half - xy[:, 1], half + xy[:, 0])
            active = active[ground < source + difference[active] * t - 1e-8]
    for idx in active[np.argsort(-ranges[active])]:
        dr, dc = -delta[idx, 1], delta[idx, 0]
        times = []
        for origin, step in ((half - a[1], dr), (half + a[0], dc), (-a[1] - a[0], dr - dc)):
            if step:
                lo, hi = sorted([origin, origin + step])
                times.append((np.arange(np.floor(lo) + 1, np.ceil(hi)) - origin) / step)
        t = np.unique(np.concatenate(times)) if times else np.empty(0)
        ground = _sight_height(z, half - a[1] + dr * t, half + a[0] + dc * t)
        if np.all(ground < source + difference[idx] * t - 1e-8):
            return {
                "distance_m": round(float(ranges[idx]), 3),
                "from_xy": np.round(a, 3).tolist(),
                "target_xy": targets[idx].tolist(),
                "target_layer": labels[idx],
            }
    return {"distance_m": 0.0, "from_xy": np.round(a, 3).tolist(), "target_xy": None, "target_layer": None}


def redwater_brawler_survey(z, layout, foot, sight):
    """Compare visibility within actual bent routes to visibility from the same positions across the valley."""
    half = (len(z) - 1) // 2
    roofs = layout["bridges_overhangs"]
    targets = np.array(sight["max_by_observer"])[:, :2].astype(int)
    rr, cc = half - targets[:, 1], half + targets[:, 0]
    target_heights = z[rr, cc].copy()
    n = sight["terrain_observers"]
    decks = strath_deck_observers(z, layout)
    target_heights[n:] = decks[rr[n:], cc[n:]]
    labels = sight["observer_layers"]
    tight = np.array([-174, 136])
    # The authored point is the tightest foot stance found in the 1 m design
    # survey of this version. Re-evaluate it directly whenever geometry changes.
    tightest = redwater_target_range(z, tight, targets, target_heights, labels, roofs)
    tightest["name"] = "West side of Oxbow Island"
    tightest["foot_reachable"] = bool(foot[half - tight[1], half + tight[0]])
    near = tight + np.reshape(
        np.stack(np.meshgrid(np.arange(-200, 201, 5), np.arange(-200, 201, 5)), axis=-1), (-1, 2)
    )
    dist = np.linalg.norm(near - tight, axis=1)
    near = near[(dist <= 200) & (dist > 0) & foot[half - near[:, 1], half + near[:, 0]]]
    local = redwater_target_range(
        z, tight, near, z[half - near[:, 1], half + near[:, 0]], ["terrain"] * len(near), roofs
    )
    tightest["also_searched_local_5m_foot_targets"] = len(near)
    tightest["local_200m_disk_max_visible_m"] = local["distance_m"]
    tightest["all_bearings_below_200m_on_sample"] = bool(max(local["distance_m"], tightest["distance_m"]) < 200)
    for index in np.argsort(abs(np.linalg.norm(near - tight, axis=1) - 130)):
        q = near[index]
        sample = np.rint(np.linspace(tight, q, 2 * int(np.linalg.norm(q - tight)) + 2)).astype(int)
        if foot[half - sample[:, 1], half + sample[:, 0]].all() and sight_pair_visible(z, tight, q, roofs):
            tightest["clear_walkable_contact_xy"] = q.tolist()
            tightest["clear_walkable_contact_m"] = round(float(np.linalg.norm(q - tight)), 3)
            break
    sections = []
    for name, ident, entry, exit_station in [
        ("North bench into Willow", "west", 88.0, 432.0),
        ("Southern Copperwash bends", "middle", 1534.0, 1906.0),
    ]:
        route = next(r for r in layout["lanes"] if r["id"] == ident)["polyline"]
        points = np.asarray([at_station(route, t)[0] for t in np.arange(entry, exit_station + 0.01, 2)])
        track = np.rint([at_station(route, t)[0] for t in np.arange(entry, exit_station + 0.01, 1)]).astype(int)
        legal = bool(foot[half - track[:, 1], half + track[:, 0]].all())
        max_dist = 0.0
        pair = None
        for i, a in enumerate(points):
            distances = np.linalg.norm(points[i + 1 :] - a, axis=1)
            for rel in np.argsort(-distances):
                if distances[rel] <= max_dist:
                    break
                b = points[i + 1 + rel]
                if sight_pair_visible(z, a, b, roofs):
                    max_dist = float(distances[rel])
                    pair = [np.round(a, 3).tolist(), np.round(b, 3).tolist()]
                    break
        flanks = [redwater_target_range(z, o, targets, target_heights, labels, roofs) for o in points]
        flank = max(flanks, key=lambda r: r["distance_m"])
        sections.append(
            {
                "name": name,
                "route_id": ident,
                "entry_station_m": entry,
                "exit_station_m": exit_station,
                "centerline_length_m": exit_station - entry,
                "spacing_m": 2,
                "pose_count": len(points),
                "surface": "terrain",
                "endpoints_xy": np.round(points[[0, -1]], 3).tolist(),
                "maximum_physical_separation_m": round(
                    float(np.max(np.linalg.norm(points[:, None] - points[None, :], axis=2))), 3
                ),
                "all_on_spawn_connected_foot_ground": legal,
                "max_visible_between_route_poses_m": round(max_dist, 3),
                "longest_on_route_pair_xy": pair,
                "under_200m_between_route_poses": bool(max_dist < 200 and legal),
                "unrestricted_farthest_grid_opponent": flank,
            }
        )
    return {
        "method": "2 m samples along measured route sections, every on-route pose pair considered. For each pose the unrestricted comparison uses all published 50 m terrain and deck target poses. Pose-to-target occlusion uses exact terrain triangle and solid roof intersections.",
        "tightest_authored_stance": tightest,
        "sections": sections,
    }


def redwater_spawn_sight(z, layout):
    """Test all native deployment slots at both standing heights, including fractional centers."""
    north, south = layout["spawns"]
    checks = {}
    for height in (12.29, 6.9):
        clear = []
        for i, a in enumerate(north["slots_xy"], start=1):
            for j, b in enumerate(south["slots_xy"], start=1):
                if sight_pair_visible(z, a, b, layout["bridges_overhangs"], height):
                    clear.append(
                        {
                            "a_slot": i,
                            "a_xy": a,
                            "b_slot": j,
                            "b_xy": b,
                            "distance_m": round(float(np.linalg.norm(np.subtract(a, b))), 3),
                        }
                    )
        checks[str(height)] = {
            "tested_pairs": len(north["slots_xy"]) * len(south["slots_xy"]),
            "unobstructed_pairs": len(clear),
            "pairs": clear,
        }
    return checks


def mesa_combat_readings(z, layout, foot, sight):
    """Describe representative firing positions on the surveyed collision geometry."""
    half = (len(z) - 1) // 2
    roofs = layout["bridges_overhangs"]
    ground_rows = np.array(sight["max_by_observer"][: sight["terrain_observers"]], float)
    poses = ground_rows[:, :2].astype(int)
    on_foot = foot[half - poses[:, 1], half + poses[:, 0]]
    poses, maxima = poses[on_foot], ground_rows[on_foot, 2]
    landmarks = layout["landmarks"]
    combat = {}
    bands = sight["visible_pair_histogram"]["counts"]
    visible = int(sight["visible_pair_count"])
    long_count = int(sight["visible_pairs_over_600_count"])
    combat["pair_distribution"] = {
        "grid_m": 50,
        "all_visible_pairs": visible,
        "shorter_than_200_m": int(bands[0]),
        "300_to_under_500_m": int(bands[2]),
        "over_600_m": long_count,
        "share_over_600_pct": round(100 * long_count / max(1, visible), 4),
    }

    def walk_segment(a, b):
        count = max(2, int(np.ceil(np.linalg.norm(b - a) * 2)) + 1)
        p = np.rint(np.linspace(a, b, count)).astype(int)
        if np.max(np.abs(p)) >= half:
            return False
        return bool(foot[half - p[:, 1], half + p[:, 0]].all())

    def nearest_landmark(p):
        zone = min(landmarks, key=lambda z: np.linalg.norm(p - np.asarray(z["xy"])))
        return zone["name"].removesuffix(" II").removesuffix(" I")

    def contact(p, peak):
        spans = np.linalg.norm(poses - p, axis=1)
        ids = np.flatnonzero((spans >= 50) & (spans <= min(199.99, peak + 0.01)))
        for k in ids[np.argsort(abs(spans[ids] - 130))]:
            q = poses[k]
            if walk_segment(p, q) and sight_pair_visible(z, p, q, roofs):
                return q, round(float(spans[k]), 3)
        return None

    # Prefer an interior pocket and a continuous walk toward a real opponent.
    # Its maximum sight comes from the separate full pair survey, including upper decks.
    preferred = next(v for v in landmarks if v["id"] == "toothI")
    distance_to_brawl = np.linalg.norm(poses - np.asarray(preferred["xy"]), axis=1)
    distance_to_landmark = np.min(
        [np.linalg.norm(poses - np.asarray(landmark["xy"]), axis=1) for landmark in landmarks], axis=0
    )
    interior = np.max(np.abs(poses), axis=1) <= 880
    ids = np.flatnonzero((maxima >= 50) & (maxima < 200))
    rank = 4 * distance_to_landmark[ids] + 0.12 * distance_to_brawl[ids] + np.where(interior[ids], 0, 2400)
    for k in ids[np.argsort(rank)]:
        p = poses[k]
        match = contact(p, maxima[k])
        if match:
            q, span = match
            combat["brawl_pocket"] = {
                "name": nearest_landmark(p) + " pocket",
                "xy": p.tolist(),
                "contact_xy": q.tolist(),
                "walkable_contact_m": span,
                "max_sampled_visible_m": float(maxima[k]),
                "comparison": "Every surveyed standing enemy on the 50 m grid, including upper crossings.",
            }
            break

    # Test both ends of each surveyed exchange. An enemy should be able to pressure
    # the actual held position from a separate, walking-accessible bearing.
    duels = [d for d in layout["duels"] if d["id"] in ("midA", "longA")]
    flanks = []
    for d in duels:
        ends = np.array([d["a_xy"], d["b_xy"]], float)
        choices = []
        for a, b in (ends, ends[::-1]):
            forward = (b - a) / np.linalg.norm(b - a)
            relative = poses - a
            ranges = np.linalg.norm(relative, axis=1)
            cosine = relative @ forward / np.maximum(0.001, ranges)
            angles = np.degrees(np.arccos(np.clip(cosine, -1, 1)))
            ids = np.flatnonzero((ranges >= 60) & (ranges <= 550) & (angles >= 55) & (angles <= 135))
            rank = abs(angles[ids] - 90) + abs(ranges[ids] - 300) / 8
            for j in np.argsort(rank):
                k = ids[j]
                flank = poses[k]
                if sight_pair_visible(z, flank, a, roofs):
                    choices.append(
                        (
                            rank[j],
                            {
                                "exchange": d["id"],
                                "name": d["name"],
                                "holder_xy": a.tolist(),
                                "opponent_xy": b.tolist(),
                                "duel_range_m": round(float(np.linalg.norm(b - a)), 3),
                                "lateral_shooter_xy": flank.tolist(),
                                "lateral_range_m": round(float(ranges[k]), 3),
                                "angle_from_primary_deg": round(float(angles[k]), 2),
                            },
                        )
                    )
                    break
        if choices:
            flanks.append(min(choices, key=lambda choice: choice[0])[1])
    if any(r["id"] == "strath_north" for r in layout.get("channels", [])):
        combat["deployment_sight"] = redwater_spawn_sight(z, layout)
        combat["brawler_routes"] = redwater_brawler_survey(z, layout, foot, sight)
    combat["side_angles"] = flanks
    return combat


def mesa_combat_lines(combat):
    q = combat["pair_distribution"]
    result = [
        "",
        "## Combat range survey",
        "",
        f"Of {q['all_visible_pairs']:,} visible standing-eye pairs on the 50 m grid, "
        f"**{q['over_600_m']:,} ({q['share_over_600_pct']:.2f}%) exceeded 600 m**. "
        f"{q['shorter_than_200_m']:,} were under 200 m and {q['300_to_under_500_m']:,} were between 300 m and just under 500 m.",
    ]

    def point(xy):
        return f"({xy[0]:g}, {xy[1]:g})"

    if "brawl_pocket" in combat:
        p = combat["brawl_pocket"]
        result.extend(
            [
                "",
                f"**{p['name']}.** From {point(p['xy'])}, the farthest visible sampled opponent was "
                f"{p['max_sampled_visible_m']:.0f} m away. Drive {p['walkable_contact_m']:.0f} m along the clear ground "
                f"to {point(p['contact_xy'])} to play out a short frontal contact.",
            ]
        )
    if "brawler_routes" in combat:
        survey = combat["brawler_routes"]
        tight = survey["tightest_authored_stance"]
        result.extend(
            [
                "",
                f"At {point(tight['from_xy'])} beside Oxbow Island, a standing opponent is visible at "
                f"{tight['distance_m']:.0f} m. The direct walk to {point(tight['clear_walkable_contact_xy'])} "
                f"gives a {tight['clear_walkable_contact_m']:.0f} m encounter.",
            ]
        )
        result.extend(
            [
                "",
                "| Brawler approach | Walked route | Longest view between route poses | Longest view to the surrounding map |",
                "|---|---:|---:|---:|",
            ]
        )
        for row in survey["sections"]:
            flank = row["unrestricted_farthest_grid_opponent"]
            result.append(
                f"| {row['name']} | {row['centerline_length_m']:.0f} m | {row['max_visible_between_route_poses_m']:.0f} m | {flank['distance_m']:.0f} m toward {point(flank['target_xy'])} |"
            )
        spawns = combat["deployment_sight"]
        result.extend(
            [
                "",
                f"Of {spawns['12.29']['tested_pairs']} opposing deployment-slot pairs, {spawns['12.29']['unobstructed_pairs']} "
                f"had direct sight at the Timber Wolf eye and {spawns['6.9']['unobstructed_pairs']} at the 6.9 m reference eye.",
            ]
        )
    if combat["side_angles"]:
        result.extend(["", "| Held position | Primary target | Exposed side |", "|---|---|---|"])
        for flank in combat["side_angles"]:
            result.append(
                f"| {flank['name']} {point(flank['holder_xy'])} | {flank['duel_range_m']:.0f} m "
                f"at {point(flank['opponent_xy'])} | A shooter at {point(flank['lateral_shooter_xy'])} sees the holder "
                f"from {flank['lateral_range_m']:.0f} m, {flank['angle_from_primary_deg']:.0f}° off the primary bearing. |"
            )
    return result


from pathlib import Path
import json
import struct

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.patheffects as pe
from matplotlib.collections import LineCollection
from matplotlib.patches import Polygon, Rectangle
from matplotlib.transforms import blended_transform_factory
import numpy as np
from PIL import Image, ImageDraw


def canyon_noise(rng, shape, wavelength):
    """Seeded, world-scale material variation. No noise is added to terrain."""
    h, w = shape
    small = rng.normal(0, 1, (max(3, int(h / wavelength) + 2), max(3, int(w / wavelength) + 2))).astype("f4")
    return np.asarray(Image.fromarray(small).resize((w, h), Image.Resampling.BICUBIC))


def canyon_sample(field, x, y):
    """Bilinear material sampling in world coordinates with row zero at north."""
    half = (field.shape[0] - 1) / 2
    c = np.clip(x + half, 0, field.shape[1] - 1.001)
    r = np.clip(half - y, 0, field.shape[0] - 1.001)
    i, j = r.astype(np.int32), c.astype(np.int32)
    u, v = c - j, r - i
    if field.ndim == 3:
        u, v = u[..., None], v[..., None]
    return (
        (1 - v) * ((1 - u) * field[i, j] + u * field[i, j + 1])
        + v * ((1 - u) * field[i + 1, j] + u * field[i + 1, j + 1])
    ).astype("f4")


def canyon_channel(shape, layout):
    """A feathered metre-scaled mask following the surveyed channel centrelines."""
    half = (shape[0] - 1) / 2
    field = Image.new("L", (shape[1], shape[0]))
    draw = ImageDraw.Draw(field)
    for item in layout.get("channels", []):
        p = np.asarray(item["polyline"])
        xyline = [(half + a, half - b) for a, b in p]
        width = item["width_m"]
        for fraction, coverage in [(1.6, 38), (1.1, 92), (0.8, 162), (0.5, 220)]:
            draw.line(xyline, fill=coverage, width=max(1, round(float(width) * fraction)), joint="curve")
    from PIL import ImageFilter

    return np.asarray(field.filter(ImageFilter.GaussianBlur(3)), dtype="f4") / 255


def canyon_materials(z, layout):
    rng = np.random.default_rng(layout.get("seed", 90517) + 73)
    n = len(z)
    x = np.arange(n, dtype="f4")[None, :] - (n - 1) / 2
    y = -x.T
    broad = canyon_noise(rng, z.shape, 82)
    med = canyon_noise(rng, z.shape, 17)
    fine = canyon_noise(rng, z.shape, 3.5)
    grain = rng.standard_normal(z.shape, dtype=np.float32)
    gy, gx = np.gradient(z)
    grade = np.hypot(gx, gy)
    exposure = np.clip((grade - 0.16) / 1.28, 0, 1)
    channel = canyon_channel(z.shape, layout)
    stone = (z + 2.0 * np.sin(x / 114.0 + y / 173.0) + 1.45 * broad + 0.44 * med).astype("f4")

    # Several irregular beds share a depositional horizon; only narrow
    # weathered seams read as stripes. Their lengths break up along each face.
    def bed_signal(field, depth):
        q = field / depth
        idx = np.floor(q).astype("i4")
        frac = q - idx
        frac = np.clip((frac - 0.28) / 0.46, 0, 1)
        frac = frac * frac * (3 - 2 * frac)
        lut = rng.normal(0, 0.75, 350).astype("f4")
        return lut[idx % 350] * (1 - frac) + lut[(idx + 1) % 350] * frac

    bedding = 0.60 * bed_signal(stone, 5.9) + 0.29 * bed_signal(stone + 0.4 * med, 2.16)
    seam = np.clip((0.52 - np.abs(np.mod(stone + 1.6 * med, 9.7) - 4.6)) * 1.85, 0, 1) * np.clip(
        0.50 + med * 0.52, 0, 1
    )
    # The colour of the local parent rock persists from plateau to cliff.
    # Variation on exposed bedding is sharper than down in the sandy wash.
    grit = fine * 0.033 + grain * 0.036 + med * 0.030 + broad * 0.020
    stone_value = 1 + grit + exposure * (0.15 * bedding - 0.10 * seam)
    soil = np.clip(0.84 - exposure + 0.13 * med, 0, 1)
    low = np.clip((59 - z) / 52, 0, 1)
    silt = np.clip(channel * 0.98 + low * 0.11, 0, 1) * soil
    dry_grass = np.clip((med * 0.5 + broad * 0.35 + 0.1) * 1.0, 0, 1) * soil * low * (1 - 0.72 * channel)
    palette = np.empty((*z.shape, 3), "f4")
    for i, (rock, sand, wash, grass) in enumerate(
        zip((144, 116, 90), (154, 143, 118), (82, 83, 74), (105, 107, 80))
    ):
        base = rock + (sand - rock) * soil
        base += (wash - base) * silt
        base += (grass - base) * dry_grass * 0.61
        palette[:, :, i] = base * stone_value
    # Sun from the southwest, with real cast shadows and local sky occlusion.
    # Shallow solar angle brings out landforms even on the tactical overhead.
    sun = np.array([-0.73, -0.45, 0.515], dtype="f4")
    sun /= np.linalg.norm(sun)
    nr = 1 / np.sqrt(1 + gx * gx + gy * gy)
    sunlit = np.maximum(0, (-gx * sun[0] + gy * sun[1] + sun[2]) * nr)
    ambient_slope = np.zeros_like(z)
    for dx, dy in [(1, 0), (0, 1), (-1, 0), (0, -1)]:
        horizon = np.zeros_like(z)
        for dist in [7, 21, 57, 115]:
            adj = np.roll(z, (-dy * dist, -dx * dist), axis=(0, 1))
            np.maximum(horizon, (adj - z) / dist, out=horizon)
        ambient_slope += np.clip(np.arctan(horizon) / 1.57, 0, 1) * 0.25
    shade = np.zeros_like(z)
    sxy = np.linalg.norm(sun[:2])
    for distance in range(2, 250, 2):
        dx = round(distance * float(sun[0]) / sxy)
        dr = round(-distance * float(sun[1]) / sxy)
        raised = np.roll(z, (-dr, -dx), axis=(0, 1)) - z - distance * sun[2] / sxy
        np.maximum(shade, np.clip((raised + 0.5) / max(1.5, 0.035 * distance), 0, 1), out=shade)
    light = (0.66 - 0.19 * ambient_slope + 0.64 * sunlit * (1 - 0.89 * shade)).astype("f4")
    for i, tint in enumerate((-0.055, -0.016, 0.042)):
        palette[:, :, i] *= light + shade * tint
    water = strath_water_surface(z, layout)
    wet = water > -900
    for i, color in enumerate((86, 101, 92)):
        palette[:, :, i] = np.where(wet, color * (0.90 + 0.10 * fine + 0.12 * (1 - shade)), palette[:, :, i])
    return {
        "rgb": np.clip(palette, 0, 255).astype("u1"),
        "water": water,
        "shade": shade,
        "soil": soil,
        "channel": channel,
        "sun": sun,
        "exposure": exposure,
        "fine": fine,
    }


def canyon_view_rays(z, water, camera, heading, size, horizon=0.39):
    """First surface hit along each pixel ray, projected from the game world.

    A monotone upper silhouette along each ground ray makes the first depth
    crossing searchable. Near/far intervals are 0.3–1.8 m. A per-pixel
    interpolation resolves height and material between adjacent depth samples.
    """
    w, h = size
    f = 0.5 * w / np.tan(np.radians(66) * 0.5)
    forward = np.array([np.cos(heading), np.sin(heading)])
    right = np.array([forward[1], -forward[0]])
    lateral = (np.arange(w) + 0.5 - w * 0.5) / f
    dx = forward[0] + right[0] * lateral
    dy = forward[1] + right[1] * lateral
    t = np.r_[np.arange(1, 145, 0.30), np.arange(145, 480, 0.64), np.arange(480, 2620, 1.7)].astype("f4")
    angles = (h * horizon - np.arange(h) - 0.5) / f
    distance = np.empty((h, w), "f4")
    for start in range(0, w, 110):
        end = min(start + 110, w)
        xx = camera[0] + t[:, None] * dx[start:end]
        yy = camera[1] + t[:, None] * dy[start:end]
        zz = canyon_sample(z, xx, yy)
        surface = np.maximum(zz, canyon_sample(water, xx, yy))
        k = (surface - camera[2]) / t[:, None]
        k[np.maximum(abs(xx), abs(yy)) > (len(z) - 1) / 2] = -1000
        silhouettes = np.maximum.accumulate(k, axis=0)
        for local in range(end - start):
            indices = np.searchsorted(silhouettes[:, local], angles)
            hit = indices < len(t)
            i = np.minimum(indices, len(t) - 1)
            j = np.maximum(0, i - 1)
            d0 = t[j]
            d1 = t[i]
            low = k[j, local]
            high = k[i, local]
            # Solve ray height against a linearly interpolated cross section.
            denom = d1 * (high - angles) - d0 * (low - angles)
            frac = np.clip(-d0 * (low - angles) / np.where(abs(denom) > 1e-5, denom, 1), 0, 1)
            distance[:, start + local] = np.where(hit, d0 + (d1 - d0) * frac, 10000)
    return distance, dx, dy, angles, f, forward, right


def canyon_dab_plants(image, z, mat, camera, projection, distance, horizon=0.39):
    """Near-field grass tufts are cosmetic and are depth-tested against terrain."""
    from PIL import ImageDraw

    h, w = distance.shape
    f, forward, right = projection
    rng = np.random.default_rng(29315)
    draw = ImageDraw.Draw(image)
    # Scatter in world space with the same seeded distribution between renders.
    xx, yy = (rng.uniform(-1008, 1008, 180000) for _ in range(2))
    rel = np.column_stack((xx - camera[0], yy - camera[1]))
    ahead, side = rel @ forward, rel @ right
    keep = (ahead > 4) & (ahead < 270) & (np.abs(side) < ahead * w / (2 * f) * 1.03)
    xx, yy, ahead, side = xx[keep], yy[keep], ahead[keep], side[keep]
    m = canyon_sample(mat["soil"], xx, yy)
    chan = canyon_sample(mat["channel"], xx, yy)
    dry = canyon_sample(mat["water"], xx, yy) < -925
    keep = dry & (m > 0.60) & (rng.random(len(m)) < (0.29 + 0.34 * chan))
    xx, yy, ahead, side = xx[keep], yy[keep], ahead[keep], side[keep]
    zz = canyon_sample(z, xx, yy)
    px = w / 2 + side * f / ahead
    py = h * horizon - (zz - camera[2]) * f / ahead
    sh = canyon_sample(mat["shade"], xx, yy)
    for i in np.argsort(-ahead):
        ix, iy = int(px[i]), int(py[i])
        if not (0 <= ix < w and 1 <= iy < h) or distance[iy - 1, ix] < ahead[i] - 1.6:
            continue
        length = f / ahead[i] * rng.uniform(0.15, 0.52)
        width = length * rng.uniform(0.55, 1.20)
        shade = 1 - 0.36 * sh[i]
        hue = rng.uniform(0.88, 1.12)
        for _ in range(max(3, min(13, round(length * 0.8)))):
            dx = rng.uniform(-width, width)
            dy = length * rng.uniform(0.34, 1.02)
            tone = rng.choice([(104, 100, 63), (130, 119, 72), (153, 131, 78), (96, 94, 59)])
            rgb = tuple(int(np.clip(v * shade * hue, 0, 255)) for v in tone)
            start = ix + rng.uniform(-width * 0.18, width * 0.18)
            draw.line(
                [(start, iy), ((start + ix + dx) * 0.5, iy - dy * 0.67), (ix + dx, iy - dy)],
                fill=rgb,
                width=max(1, round(length * 0.017)),
            )


def canyon_dressing_image(image, path, camera, projection, distance, mat, horizon):
    """Project the exported GLB's grass, succulents and talus into the terrain view."""
    data = path.read_bytes()
    json_len = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20 : 20 + json_len])
    offset = 20 + json_len + 8

    def attrib(index):
        a = doc["accessors"][index]
        view = doc["bufferViews"][a["bufferView"]]
        n = {"VEC3": 3, "SCALAR": 1}[a["type"]]
        dtype = {5126: "<f4", 5125: "<u4"}[a["componentType"]]
        return np.frombuffer(
            data,
            dtype=dtype,
            count=n * a["count"],
            offset=offset + view.get("byteOffset", 0) + a.get("byteOffset", 0),
        ).reshape(-1, n)

    f, front, right = projection
    h, w = distance.shape
    all_triangles = []
    all_colors = []
    all_depths = []
    for mesh in doc["meshes"]:
        for primitive in mesh["primitives"]:
            if doc["materials"][primitive["material"]]["name"] == "Water":
                # The ray tracer already intersects these planes and shades their reflections.
                continue
            attr = primitive["attributes"]
            p = attrib(attr["POSITION"])[:, [2, 0, 1]].copy()
            d = (p[:, :2] - camera[:2]) @ front
            side = (p[:, :2] - camera[:2]) @ right
            valid = (d > 0.8) & (d < 660) & (abs(side) < d * w / (2 * f) + 3)
            faces = attrib(primitive["indices"]).ravel().reshape(-1, 3)
            tris = faces[np.all(valid[faces], axis=1)]
            if not len(tris):
                continue
            clipped = np.maximum(0.5, d)
            px = w / 2 + f * side / clipped
            py = h * horizon - f * (p[:, 2] - camera[2]) / clipped
            sx, sy = px[tris].mean(axis=1), py[tris].mean(axis=1)
            depth = d[tris].mean(axis=1)
            covered = (sx > 0) & (sx < w - 1) & (sy >= 0) & (sy < h - 1)
            ds = distance[np.clip(sy.astype(int), 0, h - 1), np.clip(sx.astype(int), 0, w - 1)]
            covered &= depth < ds + np.clip(depth * 0.002, 0.18, 0.75)
            tris = tris[covered]
            depth = depth[covered]
            if not len(tris):
                continue
            normals = attrib(attr["NORMAL"])[:, [2, 0, 1]][tris].mean(axis=1)
            sun = np.clip(normals @ mat["sun"], 0.0, 1)
            center = p[tris].mean(axis=1)
            sh = canyon_sample(mat["shade"], center[:, 0], center[:, 1])
            light = 0.62 + 0.43 * sun * (1 - 0.9 * sh) - 0.12 * sh
            colors = attrib(attr["COLOR_0"])[tris].mean(axis=1)
            colors = np.clip(255 * (np.maximum(0.0, colors * light[:, None]) ** (1 / 2.2)), 0, 255)
            haze = 1 - np.exp(-depth / 2600)
            colors = colors * (1 - haze[:, None]) + np.array([193, 184, 160]) * haze[:, None]
            all_colors.append(colors.astype("u1"))
            all_depths.append(depth)
            all_triangles.append(np.stack([px[tris], py[tris]], axis=2).round().astype("i4"))
    if all_depths:
        order = np.argsort(-np.concatenate(all_depths))
        colors = np.concatenate(all_colors)[order].tolist()
        triangles = np.concatenate(all_triangles)[order].reshape(-1, 6).tolist()
        draw = ImageDraw.Draw(image)
        for tri, col in zip(triangles, colors):
            draw.polygon(tri, fill=tuple(col))


def canyon_camera(z, layout, water=None, shots=1):
    """Select a riverbank viewpoint with a visible near wall and an open bend."""
    if "view_camera" in layout:
        c = layout["view_camera"]
        p = np.asarray(c["xy"], dtype=float)
        target = np.asarray(c["look_xy"], dtype=float)
        return np.r_[p, float(canyon_sample(z, *p)) + c.get("eye_m", 5.2)], np.arctan2(*(target - p)[::-1])
    if shots == 1:
        # Scouted on the south ford: the pool fills the near-left bank and
        # side light separates the projecting cliff from the far bedding.
        south = next((p for p in layout.get("water_pools", []) if p["xy"][1] < 0), None)
        if south is not None:
            perch = np.array(south["xy"], float) + [0, -74]
            if float(canyon_sample(z, *perch)) < south["water_level_m"] + 10:
                return np.r_[perch, float(canyon_sample(z, *perch)) + 3.35], np.radians(70.5)
    channels = layout.get("channels") or layout["lanes"]
    candidates = []
    if water is not None and np.any(water > -900):
        # Scout both real shorelines. Score actual water visible from camera
        # height and the relief of the skyline behind it.
        for pool in layout.get("water_pools", []):
            cx, cy = pool["xy"]
            bearing = np.linspace(0, 2 * np.pi, 20, endpoint=False)
            for rr in [16, 25, 37, 54, 74]:
                for polar in bearing:
                    px = cx + rr * np.cos(polar)
                    py = cy + rr * np.sin(polar)
                    if canyon_sample(water, px, py) > -999:
                        continue
                    h0 = float(canyon_sample(z, px, py))
                    if h0 > pool["water_level_m"] + 8:
                        continue
                    origin = np.array([px, py, h0 + 3.35])
                    for delta in (-1.05, -0.7, -0.34, 0, 0.34, 0.7, 1.05):
                        heading = polar + np.pi + delta
                        dirs = heading + np.linspace(-0.51, 0.51, 19)
                        depth = np.r_[np.arange(2, 104, 2), np.arange(105, 801, 8)][:, None]
                        wx = px + depth * np.cos(dirs)
                        wy = py + depth * np.sin(dirs)
                        h = canyon_sample(z, wx, wy)
                        wtr = canyon_sample(water, wx, wy)
                        k = (np.maximum(h, wtr) - origin[2]) / depth
                        skyline = k.max(axis=0)
                        skyfraction = np.mean(np.clip((0.515 - skyline) / 0.69, 0, 1))
                        slopes = np.linspace(-0.18, -0.012, 12)
                        visiblewater = 0
                        for ang in slopes:
                            ix = np.argmax(k >= ang, axis=0)
                            visiblewater += np.mean((wtr[ix, np.arange(len(dirs))] > -500) & (ix > 0))
                        visiblewater /= len(slopes)
                        rockcontrast = np.quantile(skyline, 0.87) - np.quantile(skyline, 0.16)
                        # Keep a readable sky opening and a diagonal bank; a
                        # flat pool filling the lower image earns little credit.
                        score = (
                            -4.75 * abs(skyfraction - 0.29)
                            - 1.35 * abs(visiblewater - 0.32)
                            + 1.15 * min(0.22, rockcontrast)
                            - 0.65 * max(0, skyline.max() - 0.57)
                            + 0.2 * np.mean(np.argmax(k, axis=0) > 65)
                        )
                        candidates.append((score, origin, heading))
        if candidates:
            if shots > 1:
                unique = []
                for q, cam, theta in sorted(candidates, key=lambda r: -r[0]):
                    if all(
                        np.linalg.norm(cam[:2] - other[:2]) > 30
                        or abs(np.angle(np.exp(1j * (theta - phi)))) > 0.58
                        for other, phi in unique
                    ):
                        unique.append((cam, theta))
                    if len(unique) >= shots:
                        break
                return unique
            _, cam, heading = max(candidates, key=lambda q: q[0])
            return cam, heading
    for item in channels:
        p = np.asarray(item["polyline"], dtype=float)
        chain = np.r_[0, np.linalg.norm(np.diff(p, axis=0), axis=1).cumsum()]
        if chain[-1] < 100:
            continue
        for station in np.linspace(35, chain[-1] - 35, min(22, max(4, int(chain[-1] / 80)))):

            def point(s):
                return np.array([np.interp(s, chain, q) for q in p.T])

            center = point(station)
            tangent = point(station + 24) - point(station - 24)
            angle = np.arctan2(tangent[1], tangent[0])
            for side in (-1, 1):
                origin = center + side * np.array([-np.sin(angle), np.cos(angle)]) * min(
                    10, float(item.get("width_m", 30)) * 0.30
                )
                floor_z = float(canyon_sample(z, *origin))
                cam = np.r_[origin, floor_z + 5.2]
                for sign in (0, np.pi):
                    for yaw in (-0.22, 0.13):
                        heading = angle + sign + yaw
                        look = heading + np.linspace(-0.52, 0.52, 21)
                        depth = np.linspace(7, 1200, 125)[:, None]
                        wx = cam[0] + depth * np.cos(look)
                        wy = cam[1] + depth * np.sin(look)
                        k = (canyon_sample(z, wx, wy) - cam[2]) / depth
                        k[np.maximum(abs(wx), abs(wy)) > 1008] = -2
                        sky = k.max(axis=0)
                        front = sky[6:15]
                        score = -abs(np.mean(front) - 0.093) * 4 - abs(np.quantile(sky, 0.84) - 0.25) * 2
                        score += min(0.21, np.quantile(sky, 0.88) - np.quantile(sky, 0.15)) * 1.45
                        score -= max(0, sky.max() - 0.58) * 1.8
                        score -= 0.4 * max(0, 0.03 - front.mean())
                        score -= 0.4 * abs(float(np.mean(np.argmax(k, axis=0))) / 125 - 0.43)
                        score += min(0.07, float(np.std(np.diff(sky))) * 2)
                        score -= 0.35 * max(0, floor_z - 45) / 55
                        candidates.append((score, cam, heading))
    if not candidates:
        return np.array([0, 0, float(canyon_sample(z, 0, 0)) + 7]), 0.0
    _, cam, heading = max(candidates, key=lambda q: q[0])
    return cam, heading


def canyon_micro(x, y, z, rock, depth):
    """Diffuse response from sub-metre bedding and grains in local ground/rock coordinates."""
    ux = x * 0.74 + y * 0.33 + z * 0.42
    uy = y * 0.88 - x * 0.12 + z * 0.54

    def h2(a, b):
        v = np.sin(a * 127.1 + b * 311.7) * 43758.5453123
        return (v - np.floor(v)).astype("f4")

    def fleck(scale):
        a = ux / scale
        b = uy / scale
        i = np.floor(a)
        j = np.floor(b)
        f = a - i
        g = b - j
        f = f * f * (3 - 2 * f)
        g = g * g * (3 - 2 * g)
        return (
            (1 - f) * ((1 - g) * h2(i, j) + g * h2(i, j + 1))
            + f * ((1 - g) * h2(i + 1, j) + g * h2(i + 1, j + 1))
            - 0.5
        )

    n0 = fleck(1.4)
    n1 = fleck(0.38)
    n2 = fleck(0.104)
    stripe = z * 0.55 + 0.85 * np.sin(x * 0.043 + y * 0.027) + 0.61 * n0 + 0.27 * n1
    hard = np.clip((np.cos(stripe * 6.5) - 0.87) * 6.5, 0, 1) * np.clip(0.25 + 1.8 * n0 + 1.1 * n1, 0, 1)
    grains = 0.19 * n0 + 0.18 * n1 + 0.15 * n2 * np.clip((190 - depth) / 135, 0, 1)
    # Exposed bedding runs continuously around a buttress. Bed thickness and
    # hardness vary between successive deposits. Intersecting vertical joints
    # end at bedding contacts and break up otherwise uninterrupted faces.
    deposit = z + 0.025 * x - 0.018 * y + 1.0 * np.sin(x / 48 + y / 75) + 0.35 * n0
    s = (deposit + 3.6 * np.sin(deposit * 0.097 + 0.65) + 0.88 * np.sin(deposit * 0.193)) / 10.3
    bed = np.floor(s)
    phase = s - bed
    breadth = 0.12 + 0.33 * h2(bed, 5)
    lentil = np.clip((phase - 0.15) / 0.09, 0, 1) * np.clip((0.15 + breadth - phase) / 0.09, 0, 1)
    patch = np.clip(0.53 + fleck(12) * 1.72, 0, 1)
    bed_skin = (h2(bed, 86) - 0.5) * 0.30 + lentil * (h2(bed, 7) - 0.62) * 0.34
    joint_height = 0.13 + 0.60 * h2(bed, 27)
    boundary = np.abs(phase - joint_height - 0.022 * n0)
    parting = np.clip((0.034 - boundary) / 0.029, 0, 1) * (1.0 + 0.30 * h2(bed, 77))
    shoulder = np.clip((0.042 - np.abs(phase - joint_height - 0.049)) / 0.03, 0, 1)
    p = (x * 0.74 + y * 0.63) / 15.6 + 0.14 * fleck(14) + 0.15 * phase + 0.56 * h2(bed, 13)
    joint = np.exp(-(((p - np.rint(p)) / 0.014) ** 2)) * np.clip(1.15 - 1.75 * np.abs(phase - 0.48), 0, 1)
    surface = grains + rock * (
        bed_skin
        + (0.051 * shoulder - 0.175 * parting) * patch
        - 0.16 * joint
        + 0.042 * np.sin(stripe * 4.6 + 0.24 * uy)
        - 0.10 * hard
        + 0.10 * n0
    )
    # Tiny clasts in the wash pick up light on one edge and leave a short
    # dark contact shadow. Screen footprint filtering prevents distant sparkle.
    a = ux / 0.39
    b = uy / 0.31
    ia = np.floor(a)
    ib = np.floor(b)
    uu = a - ia - 0.29 - 0.4 * h2(ia + 23, ib)
    vv = b - ib - 0.29 - 0.4 * h2(ia, ib + 41)
    radius = 0.09 + 0.21 * h2(ia - 5, ib + 3)
    pebble = np.clip(1 - (uu * uu + vv * vv) / (radius * radius), 0, 1)
    edge = np.clip(1 - ((uu + 0.045) ** 2 + (vv - 0.027) ** 2) / (radius * radius), 0, 1)
    scale = np.clip(1 - depth / 190, 0, 1) * (1 - rock) * np.clip(1.1 + 2 * n0, 0, 1)
    return surface + scale * (pebble * (0.35 + 0.29 * h2(ia, ib)) - edge * 0.50)


def canyon_sky(w, h, angles, heading):
    # Angular scattering gradient with very thin, high atmospheric cloud.
    a = np.maximum(angles, 0)[:, None]
    t = np.clip(1 - np.exp(-a * 4.8), 0, 1)[:, :, None]
    sky = np.array([208, 205, 193]) + t * (np.array([117, 151, 174]) - np.array([208, 205, 193]))
    sky = np.broadcast_to(sky, (h, w, 3)).copy().astype("f4")
    rng = np.random.default_rng(9079)
    source = rng.normal(0, 1, (max(12, h // 23), max(8, w // 104))).astype("f4")
    veil = np.asarray(Image.fromarray(source).resize((w, h), Image.Resampling.BICUBIC))
    wisps = np.clip((veil - 0.65) * 0.070, 0, 0.11) * np.clip(a * 4 + 0.16, 0, 0.85)
    sky += wisps[:, :, None] * (np.array([238, 231, 209]) - sky)
    # A distant moon has very low contrast in the atmospheric haze.
    yy, xx = np.ogrid[:h, :w]
    mx = 0.32 * w
    my = 0.215 * h
    radius = 0.105 * h
    rr = ((xx - mx) / radius) ** 2 + ((yy - my) / radius) ** 2
    illum = np.clip(0.26 - 0.80 * (xx - mx) / radius + 0.18 * (yy - my) / radius, 0, 1)
    sky += (np.clip((1 - rr) * radius * 0.44, 0, 1) * illum)[:, :, None] * np.array([30, 29, 25])
    return sky


def canyon_perspective(out, z, layout, mat, size=(1680, 930), camera_view=None):
    camera, heading = camera_view if camera_view is not None else canyon_camera(z, layout, mat["water"])
    w, h = size
    horizon = 0.735
    distance, dx, dy, angles, f, forward, right = canyon_view_rays(
        z, mat["water"], camera, heading, size, horizon
    )
    xx = camera[0] + distance * dx
    yy = camera[1] + distance * dy
    hit = distance < 9999
    zz = camera[2] + distance * angles[:, None]
    scene = canyon_sample(mat["rgb"], xx, yy)
    rock = canyon_sample(mat["exposure"], xx, yy)
    shadow = canyon_sample(mat["shade"], xx, yy)
    detail = canyon_micro(xx, yy, zz, rock, distance)
    scene *= 1 + detail[:, :, None] * np.exp(-distance / 1200)[:, :, None]
    # Real mesh vaults share the same coordinates as LRM cover volumes.
    for box in layout.get("bridges_overhangs", []):
        if "bounds_xy" not in box:
            continue
        x0, y0, x1, y1 = box["bounds_xy"]
        with np.errstate(divide="ignore", invalid="ignore"):
            txa, txb = (x0 - camera[0]) / dx, (x1 - camera[0]) / dx
            tya, tyb = (y0 - camera[1]) / dy, (y1 - camera[1]) / dy
            tza, tzb = (box["bottom_m"] - camera[2]) / angles, (box["top_m"] - camera[2]) / angles
        txy = np.maximum(np.minimum(txa, txb), np.minimum(tya, tyb))
        near = np.maximum(txy[None, :], np.minimum(tza, tzb)[:, None])
        far = np.minimum(
            np.minimum(np.maximum(txa, txb), np.maximum(tya, tyb))[None, :], np.maximum(tza, tzb)[:, None]
        )
        box_hit = (near < distance) & (near <= far) & (near > 0)
        if np.any(box_hit):
            iy, ix = np.nonzero(box_hit)
            vx = camera[0] + dx[ix] * near[box_hit]
            vy = camera[1] + dy[ix] * near[box_hit]
            vh = camera[2] + angles[iy] * near[box_hit]
            c = canyon_micro(vx, vy, vh, np.ones_like(vx), near[box_hit])
            scene[box_hit] = (1 + c[:, None]) * np.array([128, 104, 81])
            distance[box_hit] = near[box_hit]
            hit[box_hit] = True
    water = canyon_sample(mat["water"], xx, yy)
    iswater = (water > -900) & (np.abs(water - zz) < 0.28) & hit
    if np.any(iswater):
        sy, sx = np.nonzero(iswater)
        vx, vy = xx[iswater], yy[iswater]
        wav = (
            np.sin(vx * 2.8 + vy * 0.83 + 1.6 * np.sin(vy * 0.48))
            + 0.49 * np.sin(vx * 8.8 + vy * 1.33)
            + 0.23 * np.sin(vx * 4.1 - vy * 4.3)
        )
        shimmer = np.clip((wav - 0.68) * 1.30, 0, 1)
        viewcos = np.maximum(0.0, -angles[sy])
        fresnel = (1 - np.clip(viewcos, 0, 1)) ** 5
        sunalign = (dx[sx] * mat["sun"][0] + dy[sx] * mat["sun"][1]) / np.maximum(
            0.001, np.hypot(dx[sx], dy[sx])
        )
        glow = np.clip((sunalign - 0.43) * 2.4, 0, 1) ** 3
        pitch = -angles[sy] + wav * 0.008
        reflected_sky = np.clip(1 - np.exp(-np.maximum(pitch, 0) * 4.8), 0, 1)
        reflection = np.array([210, 209, 184]) + reflected_sky[:, None] * (
            np.array([58, 125, 170]) - np.array([210, 209, 184])
        )
        active = np.arange(len(vx))
        # Reflected rays strike the real far bank and cliffs. Small angular
        # variations sample different parts of that skyline across each ripple.
        heading_ripple = 0.008 * np.cos(vy * 2.3 + vx * 0.84)
        rx = dx[sx] - dy[sx] * heading_ripple
        ry = dy[sx] + dx[sx] * heading_ripple
        local_level = water[iswater]
        previous = 0.0
        for step in np.geomspace(2.6, 900, 48):
            if not len(active):
                break
            a = active
            wx = vx[a] + step * rx[a]
            wy = vy[a] + step * ry[a]
            surface = canyon_sample(z, wx, wy)
            blocked = surface > local_level[a] + step * pitch[a] + 0.12
            if np.any(blocked):
                target = a[blocked]
                near = np.full(len(target), previous)
                far = np.full(len(target), step)
                for refinement in range(3):
                    mid = (near + far) * 0.5
                    terrain = canyon_sample(z, vx[target] + mid * rx[target], vy[target] + mid * ry[target])
                    above = terrain > local_level[target] + mid * pitch[target] + 0.12
                    far = np.where(above, mid, far)
                    near = np.where(above, near, mid)
                color = canyon_sample(mat["rgb"], vx[target] + far * rx[target], vy[target] + far * ry[target])
                haze_refl = 1 - np.exp(-step / 1500)
                reflection[target] = color * (1 - haze_refl) + np.array([193, 184, 160]) * haze_refl
            active = a[~blocked]
            previous = step
        reflection += shimmer[:, None] * (0.12 + 0.70 * glow[:, None]) * np.array([60, 55, 36])
        amount = (0.27 + 0.49 * fresnel)[:, None]
        scene[iswater] = scene[iswater] * (1 - amount) + reflection * amount
    sky = canyon_sky(w, h, angles, heading)
    haze = 1 - np.exp(-distance / 2600)
    scene = scene * (1 - haze[:, :, None]) + np.array([193, 184, 160]) * haze[:, :, None]
    frame = np.where(hit[:, :, None], scene, sky)
    im = Image.fromarray(np.clip(frame, 0, 255).astype("u1"))
    canyon_dab_plants(im, z, mat, camera, (f, forward, right), distance, horizon)
    dressing = out / "SiltbreakDressing.glb"
    if dressing.exists():
        canyon_dressing_image(im, dressing, camera, (f, forward, right), distance, mat, horizon)
    im.save(out / "terrain_view.png")
    return {
        "xy": [round(float(i), 2) for i in camera[:2]],
        "eye_z_m": round(float(camera[2]), 2),
        "heading_deg_east_ccw": round(float(np.degrees(heading) % 360), 2),
    }


CANYON_BG = "#20282a"
CANYON_INK = "#f4eedf"
CANYON_SECONDARY = "#b4bcb4"
CANYON_RULE = "#525e5b"
CANYON_ROUTE = ["#f1c580", "#95dade", "#e0a4b4"]
CANYON_LINE = ["solid", (0, (4.5, 2.5)), (0, (1, 2.1))]
CANYON_GRADES = ["#aec4ad", "#d3a457", "#795a67"]


def canyon_canvas(layout, title):
    fig = plt.figure(figsize=(13.3, 9.5), facecolor=CANYON_BG)
    fig.text(
        0.06,
        0.962,
        "8 V 8     /     T E A M   D E A T H M A T C H",
        fontsize=8.7,
        color=CANYON_SECONDARY,
        va="center",
        fontweight="bold",
    )
    fig.text(0.058, 0.915, layout["name"], fontsize=35, fontweight="bold", color=CANYON_INK, va="center")
    fig.text(0.952, 0.917, title, fontsize=17.4, color=CANYON_INK, ha="right", va="center")
    fig.add_artist(
        plt.Line2D([0.06, 0.952], [0.87, 0.87], color=CANYON_RULE, lw=0.86, transform=fig.transFigure)
    )
    ax = fig.add_axes([0.060, 0.121, 0.529, 0.741])
    ax.set(xlim=(-1008, 1008), ylim=(-1008, 1008), aspect="equal")
    ticks = [-1000, -500, 0, 500, 1000]
    ax.set_xticks(ticks, ["−1000", "−500", "0", "500", "1000"])
    ax.set_yticks(ticks, ["−1000", "−500", "0", "500", "1000"])
    ax.tick_params(colors=CANYON_SECONDARY, labelsize=7.8, length=3.1, pad=4)
    for spine in ax.spines.values():
        spine.set(color="#a9b2a8", linewidth=0.72)
    fig.text(
        0.015,
        0.492,
        "NORTHING  (m)",
        ha="center",
        va="center",
        fontsize=7.7,
        rotation=90,
        color=CANYON_SECONDARY,
    )
    fig.text(0.590, 0.073, "EASTING  (m)", ha="right", va="center", fontsize=7.7, color=CANYON_SECONDARY)
    trans = blended_transform_factory(ax.transData, ax.transAxes)
    for i in range(4):
        ax.add_patch(
            Rectangle(
                (-1008 + i * 250, -0.095),
                250,
                0.009,
                facecolor=CANYON_INK if i % 2 == 0 else CANYON_BG,
                edgecolor=CANYON_INK,
                lw=0.58,
                transform=trans,
                clip_on=False,
            )
        )
    for x, s, align in [(-1008, "0", "left"), (-508, "500 m", "center"), (-8, "1 km", "center")]:
        ax.text(x, -0.106, s, ha=align, va="top", fontsize=8, color=CANYON_SECONDARY, transform=trans)
    return fig, ax


def canyon_map_base(ax, img, grid=False):
    ax.imshow(img, origin="upper", extent=(-1008.5, 1008.5, -1008.5, 1008.5), interpolation="nearest", zorder=0)
    if grid:
        for coord in np.arange(-750, 751, 250):
            for method in (ax.axvline, ax.axhline):
                method(coord, color="#2b2d26", alpha=0.34, lw=0.85, zorder=0.8)
                method(coord, color="#fff3d6", alpha=0.53, lw=0.37, zorder=0.9)


def canyon_panel(fig, y, title):
    fig.text(0.635, y, title, fontsize=13.0, color=CANYON_INK, fontweight="bold", va="top")


def canyon_text(fig, x, y, text, size=10, **kwargs):
    fig.text(x, y, text, fontsize=size, color=kwargs.pop("color", CANYON_INK), va="top", **kwargs)


def canyon_rule(fig, y):
    fig.add_artist(plt.Line2D([0.635, 0.953], [y, y], lw=0.63, color=CANYON_RULE, transform=fig.transFigure))


def canyon_save(fig, path):
    fig.savefig(path, facecolor=CANYON_BG, dpi=185, metadata={"Title": path.stem})
    plt.close(fig)


def canyon_plan(out, z, layout, mat):
    fig, ax = canyon_canvas(layout, "Tactical survey")
    # Tint the actual movement domain on the material survey. The lines describe
    # approaches through that surface; the ground itself supplies its boundaries.
    _, survey = mesa_mobility(z, layout)
    rgb = np.array(mat["rgb"], dtype=np.float32)
    foot = np.asarray(Image.fromarray(survey["foot"]).resize((len(z), len(z)), Image.Resampling.NEAREST))
    upper = np.asarray(Image.fromarray(survey["upper"]).resize((len(z), len(z)), Image.Resampling.NEAREST))
    # Ink on shaded relief. The separate mobility plate is the categorical map.
    # Keep texture and shadows on the escarpments so the actual canyon reads through the routes.
    rock = rgb * np.array([0.74, 0.70, 0.67]) + np.array([4.0, 5.0, 6.0])
    earth = rgb * np.array([1.02, 0.96, 0.85]) + np.array([6.0, 5.0, 5.0])
    upland = rgb * np.array([0.95, 0.99, 0.87]) + np.array([6.0, 8.0, 4.0])
    image = np.where(foot[:, :, None], np.where(upper[:, :, None], upland, earth), rock)
    outside = np.maximum(abs(X_GRID), abs(Y_GRID)) > strath_rim_foot(X_GRID, Y_GRID)
    image[outside] = 0.32 * rgb[outside] + np.array([19.0, 25.0, 25.0])
    image[mat["water"] > -900] = rgb[mat["water"] > -900] * np.array([0.73, 1.03, 1.08])
    canyon_map_base(ax, np.uint8(np.clip(image, 0, 255)), False)
    x = np.arange(-1008, 1009, 4)
    ax.contour(
        x,
        x[::-1],
        z[::4, ::4],
        levels=np.arange(20, 150, 15),
        colors="#382e25",
        linewidths=0.35,
        alpha=0.32,
        zorder=0.9,
    )
    for key, tone, lw in [("full_cover_walls", "#4e3428", 1.0), ("hull_down_ridges", "#fff0ae", 0.90)]:
        fs = [f["polyline"] for f in layout.get(key, []) if "polyline" in f]
        if fs:
            ax.add_collection(LineCollection(fs, colors=tone, linewidths=lw, zorder=2))
    for r in layout.get("rail_traces", []):
        pts = np.array(r["polyline"])
        ax.plot(*pts.T, color="#563f2d", lw=1.4, ls=(0, (0.9, 1.6)), zorder=2)
    for connector in layout.get("connectors", []):
        pts = np.asarray(connector["polyline"])
        ax.plot(*pts.T, color="#e1e0c4", ls=(0, (1.4, 3.9)), lw=0.56, alpha=0.63, zorder=2.1)
    styles = {
        "west": ("#f6ca8d", (0, (1.6, 4.1))),
        "east": ("#e4bbce", (0, (1.6, 4.1))),
        "middle": ("#abe2df", (0, (3.0, 4.5))),
    }
    for reach in layout.get("brawler_reaches", []):
        pts = np.array(reach["polyline"])
        ax.plot(*pts.T, color="#c16737", lw=2.2, alpha=0.84, zorder=2.25, solid_capstyle="round")
    for lane in layout["lanes"]:
        pts = np.asarray(lane["polyline"])
        tone, ls = styles[lane["id"]]
        ax.plot(
            *pts.T,
            color=tone,
            ls=ls,
            lw=0.96,
            zorder=2.4,
            dash_capstyle="round",
            path_effects=[pe.withStroke(linewidth=1.69, foreground=(0.16, 0.17, 0.14, 0.43))],
        )
    for roof in layout["bridges_overhangs"]:
        x0, y0, x1, y1 = roof["bounds_xy"]
        ax.add_patch(
            Rectangle(
                (x0, y0),
                x1 - x0,
                y1 - y0,
                ec="#d4f6ec",
                facecolor="#426860",
                alpha=0.86,
                hatch="///",
                lw=0.8,
                zorder=3,
            )
        )
    for s in layout["jet_only_shelves"]:
        ax.add_patch(
            Polygon(s["polygon"], closed=True, fill=False, ec="#eed3f0", ls=(0, (1.8, 1.6)), lw=1.1, zorder=3)
        )
    for f in layout["ramps"]:
        a = np.array(f["approach_xy"])
        b = np.array(f["summit_xy"])
        pos = a + 0.43 * (b - a)
        yaw = np.degrees(np.arctan2(*(b - a)[::-1])) - 90
        ax.scatter(*pos, s=25, marker=(3, 0, yaw), fc="#4a614e", ec="#f5edcf", lw=0.7, zorder=3)
    districts = [
        ("sundial", "Sundial Bench", "Contested crown"),
        ("kestrel", "Kestrel Table", "Broad upper bed"),
        ("fan", "Apricot Shoulder", "Open flank"),
        ("shelf", "Hinge Terrace", "Outer shelf"),
        ("tooth", "Split Tooth", "Close rock elbows"),
        ("ford", "Tufa Ford", "Lower stream crossing"),
        ("grade", "Tilted Grade", "Broken rail bench"),
        ("sill", "Sill Trestle", "Rail crossing"),
        ("arch", "Blind Arch", "Rock crossing"),
    ]
    dictionary = layout["landmarks"] + layout["bridges_overhangs"]
    canyon_panel(fig, 0.822, "Ground and crossings")
    for number, (prefix, title, kind) in enumerate(districts, 1):
        rows = [f for f in dictionary if f["id"].startswith(prefix)]
        if rows:
            title = rows[0]["name"].removesuffix(" I")
        y = 0.777 - 0.0388 * (number - 1)
        badge = dict(boxstyle="circle,pad=.22", fc="#2d3933", ec="#e8ddc6", lw=0.85)
        fig.text(
            0.645,
            y - 0.009,
            str(number),
            fontsize=7.6,
            color=CANYON_INK,
            weight="bold",
            ha="center",
            va="center",
            bbox=badge,
        )
        canyon_text(fig, 0.669, y, title, 10.7, fontweight="bold")
        canyon_text(fig, 0.955, y + 0.0004, kind, 9.0, color=CANYON_SECONDARY, ha="right")
        for f in rows:
            px, py = f["xy"]
            if prefix in ("sill", "arch"):
                ax.annotate(
                    str(number),
                    (px, py),
                    xytext=(0, 9 if py > 0 else -9),
                    textcoords="offset points",
                    ha="center",
                    va="center",
                    color=CANYON_INK,
                    fontsize=7.65,
                    weight="bold",
                    bbox=badge,
                    zorder=6,
                    arrowprops=dict(arrowstyle="-", color="#e1dbbe", lw=0.55, shrinkA=1, shrinkB=2),
                )
            else:
                ax.text(
                    px,
                    py,
                    str(number),
                    fontsize=7.7,
                    color=CANYON_INK,
                    weight="bold",
                    ha="center",
                    va="center",
                    bbox=badge,
                    zorder=5,
                )
    canyon_rule(fig, 0.420)
    canyon_panel(fig, 0.392, "Example approaches")
    for i, k in enumerate(("west", "middle", "east")):
        route = next(f for f in layout["lanes"] if f["id"] == k)
        y = 0.349 - i * 0.0292
        tone, ls = styles[k]
        fig.add_artist(
            plt.Line2D(
                [0.636, 0.679],
                [y - 0.009, y - 0.009],
                color=tone,
                linewidth=1.7,
                ls=ls,
                transform=fig.transFigure,
            )
        )
        canyon_text(fig, 0.691, y, route["name"], 9.8)
    canyon_rule(fig, 0.247)
    canyon_panel(fig, 0.223, "Surface key")
    for i, (label, tone) in enumerate(
        [
            ("Walkable ground", "#b79a71"),
            ("Reachable upper quarter", "#a39f7a"),
            ("Blocked or isolated rock", "#655747"),
            ("Short-range canyon bends", "#c16737"),
        ]
    ):
        y = 0.177 - i * 0.028
        fig.add_artist(
            Rectangle((0.637, y - 0.010), 0.024, 0.012, facecolor=tone, lw=0, transform=fig.transFigure)
        )
        canyon_text(fig, 0.671, y, label, 9.4)
    for s in layout["spawns"]:
        px, py = s["xy"]
        ax.scatter(px, py, marker="D", s=48, fc="#fff1c7", ec="#303c35", lw=1.0, zorder=6)
        ax.annotate(
            "SPAWN " + s["id"],
            (px, py),
            xytext=(7, 2),
            textcoords="offset points",
            fontsize=7.9,
            color="#fff2cc",
            fontweight="bold",
            zorder=6,
            path_effects=[pe.withStroke(linewidth=2.4, foreground="#313b33")],
        )
    canyon_save(fig, out / "layout.png")


def canyon_relief(out, z, layout, mat):
    fig, ax = canyon_canvas(layout, "Terrain relief")
    canyon_map_base(ax, mat["rgb"])
    axis = np.arange(-1008, 1009, 4)
    cont = ax.contour(
        axis, -axis, z[::4, ::4], levels=np.arange(20, 150, 20), colors="#f7e6bd", linewidths=0.37, alpha=0.47
    )
    zmin, zmax = float(z.min()), float(z.max())
    canyon_panel(fig, 0.822, "Terrain elevations")
    canyon_text(fig, 0.634, 0.765, f"{zmin:.0f}–{zmax:.0f} m", 26, fontweight="bold")
    canyon_text(fig, 0.636, 0.690, "20 m contours  /  southwest illumination", 9.3, color=CANYON_SECONDARY)
    canyon_rule(fig, 0.646)
    canyon_panel(fig, 0.619, "Cross sections through the origin")
    for index, (sect, name, a, b) in enumerate(
        [(z[1008, :], "West to east", "W", "E"), (z[::-1, 1008], "South to north", "S", "N")]
    ):
        y = 0.550 - index * 0.244
        canyon_text(fig, 0.637, y, name, 11, fontweight="bold")
        aa = fig.add_axes([0.657, y - 0.166, 0.288, 0.132], facecolor=CANYON_BG)
        t = np.arange(-1008, 1009)
        aa.fill_between(t, zmin, sect, facecolor="#a89169")
        aa.plot(t, sect, color="#f1d5a4", lw=0.85)
        aa.set(xlim=(-1008, 1008), ylim=(zmin, zmax))
        aa.set_yticks(np.linspace(zmin, zmax, 3), [f"{v:.0f}" for v in np.linspace(zmin, zmax, 3)])
        aa.set_xticks([-1000, 0, 1000], [f"{a}  1 km", "0", f"1 km  {b}"])
        aa.tick_params(colors=CANYON_SECONDARY, labelsize=7.8, pad=3, length=2)
        for sp in aa.spines.values():
            sp.set_visible(False)
        aa.grid(axis="y", color=CANYON_RULE, alpha=0.45, lw=0.55)
        aa.set_axisbelow(True)
        if index == 0:
            ax.axhline(0, ls=(0, (3, 4)), lw=0.67, color="#e8dbc0", alpha=0.72)
        else:
            ax.axvline(0, ls=(0, (3, 4)), lw=0.67, color="#e8dbc0", alpha=0.72)
    canyon_save(fig, out / "hillshade.png")


def canyon_slope_figure(out, slope, layout, report, mat):
    from matplotlib.colors import to_rgb

    fig, ax = canyon_canvas(layout, "Surface slope")
    bands = (slope > 35).astype("u1") + (slope > 47.9).astype("u1")
    shades = np.array([to_rgb(s) for s in CANYON_GRADES]) * 255
    modulation = 0.90 + 0.10 * (mat["rgb"].mean(axis=2) / 120)
    img = np.clip(shades[bands] * modulation[:, :, None], 0, 255).astype("u1")
    canyon_map_base(ax, img)
    shares = np.bincount(bands.ravel(), minlength=3) * 100 / bands.size
    canyon_panel(fig, 0.823, "Surface classes")
    for i, (name, threshold) in enumerate(
        [("Comfortable", "≤ 35°"), ("Steep", "> 35° to 47.9°"), ("Blocked", "> 47.9°")]
    ):
        y = 0.747 - i * 0.113
        fig.add_artist(
            Rectangle((0.638, y - 0.024), 0.021, 0.026, color=CANYON_GRADES[i], transform=fig.transFigure)
        )
        canyon_text(fig, 0.677, y, name, 11.9, fontweight="bold")
        canyon_text(fig, 0.677, y - 0.034, threshold, 9.7, color=CANYON_SECONDARY)
        canyon_text(fig, 0.948, y, f"{shares[i]:.1f}%", 12.4, ha="right")
    canyon_rule(fig, 0.403)
    canyon_panel(fig, 0.372, "Within the climb limit")
    canyon_text(fig, 0.633, 0.318, f"{sum(shares[:2]):.1f}%", 31, fontweight="bold")
    canyon_text(fig, 0.636, 0.245, "of terrain posts meet the 47.9° limit.", 10, color=CANYON_SECONDARY)
    if "navigation" in report:
        connected = report["navigation"]["foot_connected_pct"]
        canyon_text(
            fig,
            0.636,
            0.182,
            f"{connected:.1f}% of the square is reachable\non foot from the deployment zones.",
            10.5,
            linespacing=1.48,
        )
    canyon_save(fig, out / "slope.png")


def canyon_sight_figure(out, layout, report, mat):
    d = report["sightlines"]
    fig, ax = canyon_canvas(layout, "Sightline survey")
    base = mat["rgb"] * 0.49 + np.array([28, 32, 30]) * 0.51
    canyon_map_base(ax, base.astype("u1"))
    obs = np.asarray(d["max_by_observer"])
    tones = np.array(["#b6d4b9", "#87c6ad", "#60b8b3", "#67b9d8", "#bdaddf", "#ed7a73"])
    if len(obs):
        m = obs[:, 2]
        bands = np.searchsorted([200, 300, 500, 600, np.nextafter(900.0, np.inf)], m, side="right")
        ax.scatter(obs[:, 0], obs[:, 1], s=25, c=tones[bands], marker="s", ec="#253631", lw=0.4, zorder=3)
    example = d.get("longest_pair")
    if example and example["distance_m"] == d["max_m"]:
        ends = np.array([example["a_xy"], example["b_xy"]])
        ax.plot(
            *ends.T,
            color="#fff1cc",
            lw=1.55,
            ls=(0, (3, 2)),
            zorder=4,
            path_effects=[pe.withStroke(linewidth=3.1, foreground="#423d3a")],
        )
        ax.scatter(*ends.T, s=25, ec="#272d2b", fc="#f9e8bd", lw=0.7, zorder=5)
    canyon_panel(fig, 0.823, "Farthest sightline per observer")
    canyon_text(fig, 0.636, 0.772, "Distance", 9.5, color=CANYON_SECONDARY)
    canyon_text(fig, 0.885, 0.772, "12.29 m eye", 9.5, color=CANYON_SECONDARY, ha="right")
    canyon_text(fig, 0.950, 0.772, "6.90 m eye", 9.5, color=CANYON_SECONDARY, ha="right")
    counts = d["histogram"]["counts"]
    lower = report["reference_eye_6p9m"]
    for i, (label, count, low_count) in enumerate(
        zip(d["histogram"]["labels"], counts, lower["histogram"]["counts"])
    ):
        y = 0.705 - i * 0.052
        canyon_text(fig, 0.636, y, label + " m", 10)
        fig.add_artist(Rectangle((0.731, y - 0.015), 0.082, 0.014, color="#394542", transform=fig.transFigure))
        if count:
            fig.add_artist(
                Rectangle(
                    (0.731, y - 0.015),
                    0.082 * count / max(counts),
                    0.014,
                    color=tones[i],
                    transform=fig.transFigure,
                )
            )
        canyon_text(fig, 0.876, y, f"{count:,}", 10, ha="right")
        canyon_text(fig, 0.949, y, f"{low_count:,}", 10, ha="right")
    canyon_rule(fig, 0.353)
    canyon_panel(fig, 0.325, "Longest sampled sightline")
    canyon_text(fig, 0.632, 0.279, f"{d['max_m']:,.1f} m", 29, fontweight="bold")
    canyon_text(
        fig,
        0.636,
        0.204,
        f"{d['observer_count']:,} positions on a 50 m grid\n{d['pair_count']:,} pairs per eye height\n"
        f"{len(d['over_900']):,} pairs over 900 m at the pilot eye\n{len(lower['over_900']):,} at the 6.90 m eye",
        10,
        linespacing=1.48,
    )
    canyon_save(fig, out / "sightlines.png")


def render_maps(out, z, slope, layout, report):
    materials = canyon_materials(z, layout)
    with plt.rc_context({"font.family": "DejaVu Sans", "hatch.linewidth": 0.50}):
        canyon_plan(out, z, layout, materials)
        canyon_relief(out, z, layout, materials)
        canyon_slope_figure(out, slope, layout, report, materials)
        canyon_sight_figure(out, layout, report, materials)
        canyon_perspective(out, z, layout, materials)


def write_brief(out, layout, report):
    """Write the field guide using positions and measurements from this build."""
    nav = report["navigation"]["routes"]
    move = report["movement"]
    sight = report["sightlines"]
    terrain = report["terrain"]
    cover = report["features"]["cover_spacing"]
    cleft = report["features"]["jet_shelves"][0]
    ref = layout["mech"]
    zones = layout["landmarks"]
    spawns = layout["spawns"]
    one = lambda a, prefix: next(f for f in a if f["id"].startswith(prefix))
    duels = {r["id"]: r for r in report["duels"]}
    gap = max(cover[r["id"]]["max_gap_m"] for r in layout["lanes"])
    lines = [
        "# " + layout["name"],
        "",
        "**8v8 team deathmatch · 2,016 m square · 1 m terrain grid**",
        "",
        "The Copperwash splits around Oxbow Island, then bends between stepped sandstone banks and out onto a gravel fan. In its wetter reaches the shallow river follows the outside of the bend. The ore trestle crosses from one bank to the other. "
        "Teams start on opposing alluvial fans and can drive across the tables, descend into the wash or fight along the broken rail grade.",
        "",
        "## Where the team can move",
        "",
        f"The playable ground connected to the spawns covers **{move['connected_area_km2']:.2f} km²** inside the {move['area_inside_km2']:.2f} km² perimeter. "
        f"A walking mech can reach **{move['connected_pct']:.1f}%** of that footprint and **{move['reachable_upper_ground_pct']:.1f}%** of its highest terrain quarter. "
        f"The upper quarter starts at {move['upper_ground_threshold_m']:.1f} m above the map datum.",
        "",
        f"At **{move['cross_100m_pct']:.1f}%** of sampled reachable-ground positions, a mech can drive four straight 100 m legs at right angles without leaving the walking surface. "
        "The movement survey marks four 200 m traverses through the open ground.",
        "",
        f"The walking routes from {spawns[0]['name']} and {spawns[1]['name']} to Oxbow Island take **{nav['A_to_center']['time_s']:.1f} s** and **{nav['B_to_center']['time_s']:.1f} s** at {ref['speed_m_s']:g} m/s. "
        f"The spawn-to-spawn route takes **{nav['A_to_B']['time_s']:.1f} s** before acceleration or combat.",
        "",
        "## Example approaches",
        "",
        "| Approach | Intended fight |",
        "|---|---|",
    ]
    for key in ("west", "middle", "east"):
        f = one(layout["lanes"], key)
        lines.append(f"| {f['name']} | {f['purpose']} |")
    lines += [
        "",
        "## Landmark fights",
        "",
        "Coordinates are metres east and north of the map center. A matched landmark on the far side has both coordinate signs reversed.",
        "",
        "| Landmark | East, north (m) | Tactical use |",
        "|---|---:|---|",
    ]
    for key in ("sundial", "kestrel", "fan", "shelf", "tooth", "ford", "grade", "sill", "arch"):
        f = one(zones + layout["bridges_overhangs"], key)
        x, y = f["xy"]
        name = f["name"].removesuffix(" I")
        if key in ("sill", "arch"):
            desc = f"The upper bank route crosses at {f['top_m']:.0f} m elevation. The drainage continues underneath the {f['bottom_m']:.0f} m soffit, where a pair can break incoming indirect fire."
        else:
            desc = f["purpose"]
        lines.append(f"| **{name}** | {x:g}, {y:g} | {desc} |")
    lines += [
        "",
        "## Four team decisions",
        "",
        "1. **Take width at Red Crown.** Split one pair along the lip and a second around the back of the bed. They can trade from separate angles while the nearest rock nose hides a cooling mech. Keep a route off the table through either shoulder.",
        "2. **Choose a level at the crossings.** A brawler can take the drainage underneath Sill Trestle or Blind Arch and stay covered until the mouth. A second pair can cross the deck from bank to bank and meet the group beyond the portal.",
        f"3. **Pressure Oxbow Island from two bearings.** The four bedding-plane ramps accept foot traffic. A jet pair can use a diagonal Cleft while the foot group attacks another face. The first landing is {cleft['approach_to_landing_m']:.1f} m above the approach. The next jump gains {cleft['shelf_to_summit_m']:.1f} m to reach the bench.",
        "4. **Decide how long to hold an exposed long angle.** A long-laser pair can trade across an opening and fall back into the broken sandstone when a shoulder is threatened. Leave somebody watching the side approach while the lead pilot cools.",
        "",
        "## Firing positions",
        "",
        "| Verified exchange | Range |",
        "|---|---:|",
    ]
    for key in ("brawlA", "midA", "longA"):
        d = one(layout["duels"], key)
        lines.append(f"| {d['name']} | {duels[key]['length_m']:.0f} m |")
    if "combat" in report:
        lines.extend(mesa_combat_lines(report["combat"]))
    lines += [
        "",
        "The installed MWO Timber Wolf Prime measures 15.71 m from the feet to the stock LRM-20 pod tops in its standing pose. The bare shoulder armor reaches 14.38 m and the thin antenna reaches 15.58 m. Redwater uses the 14.38 m armor silhouette for physical clearance.",
        "",
        f"The standing chassis is {ref['hull_height_m']:.2f} m tall and {ref['width_m']:.2f} m wide. The eye sits {ref['eye_m']:.2f} m above ground and the lower arm weapons sit at {ref['lower_muzzle_m']:.2f} m. "
        f"The largest cover gap on the three published approaches is {gap:.1f} m, a {gap / ref['speed_m_s']:.1f} s transfer at full forward speed. "
        f"The longest sampled standing-eye sightline is {sight['max_m']:.1f} m. The visibility survey retains all {len(sight['over_900']):,} lines longer than 900 m, including their endpoints in long_sightlines.csv. The game’s sensor range is 900 m.",
        "",
        "## Rebuild and import the survey",
        "",
        "```powershell",
        "python -m pip install numpy pillow matplotlib",
        f"python {Path(__file__).name} --out build",
        f"python {Path(__file__).name} --out build --validate-only",
        "```",
        "",
        f"Import heightmap.r16 or heightmap_16.png as a 2017 × 2017 Unreal Landscape. Use 16 × 16 components, 2 × 2 sections per component and 63 quads per section. X/Y scale is {terrain['unreal_xy_scale']:g}, Z scale is {terrain['unreal_z_scale']:.6f}, and the center is at {terrain['unreal_actor_center_z_cm']:.0f} cm in Z.",
        "",
        "Row zero is north. The supplied project maps survey (east, north, height) to Unreal (100 × north, 100 × east, 100 × height) cm. "
        "The layout supplies sixteen deployment slots and four double-level crossings. Give the solid interval between bottom_m and top_m both movement and projectile collision. "
        "Each river_reaches section supplies water_level_m and both bank coordinates. The walking surface is the gravel bed beneath the river.",
        "",
    ]
    lines.extend(
        [
            "",
            "## Editing the map",
            "",
            "The named Python functions define the terrain and crossings. Use red_crown and ocher_head to change the two main uplands. "
            "The copper_elbow, willow_confluence and shale_stair functions set the control points for the valley bends. Edit redbank_grade for the rail alignment and strath_riverbed for the wet channel. "
            "The central ramps and jet clefts are in oxbow_island. The sill_trestle and blind_arch functions set the crossing spans and elevations. "
            "Each authored feature has a survey pin in layout.json. Rebuild after changing geometry to recompute the movement and visibility surveys.",
            "",
        ]
    )
    (out / "design_brief.md").write_text("\n".join(lines), encoding="utf-8")


def finalize_survey(z, L):
    # Shallow, embedded cobbles collect in clusters where scree reaches the banks.
    # Their top exposure stays under a metre and their positions mirror across the arena.
    slope = nav_slope(z)
    rr, cc = np.where((z > 2) & (z < 32) & (slope > 3) & (slope < 26) & (Y_GRID > 140) & (Y_GRID < 879))
    rng = np.random.default_rng(SEED + 849)
    route_samples = np.concatenate(
        [
            np.array([at_station(f["polyline"], s)[0] for s in np.arange(0, length(f["polyline"]), 8)])
            for f in L["lanes"] + L["connectors"]
        ]
    )
    placed = []
    cobbles = []
    for idx in rng.permutation(len(rr)):
        r, c = rr[idx], cc[idx]
        pt = np.array([int(c - HALF), int(HALF - r)])
        if np.min(np.linalg.norm(route_samples - pt, axis=1)) < 25 or any(
            np.linalg.norm(pt - q) < 24 for q in placed
        ):
            continue
        placed.append(pt)
        for _ in range(int(rng.integers(3, 9))):
            p = pt + rng.normal(0, 3, 2)
            dz = local_height(z, p)
            if dz < 1.6 or dz > 37 or slope[nav_rc(z.shape, p)] > 30:
                continue
            scale = rng.uniform(0.50, 1.45)
            dims = xy(np.array([1.75, rng.uniform(1.9, 3.0), rng.uniform(0.65, 1.1)]) * scale)
            low = min(local_height(z, p + o) for o in ([1.2, 0], [-1.2, 0], [0, 0.9], [0, -0.9]))
            h = round(low + 0.045 * scale, 3)
            yaw = rng.uniform(-180, 180)
            for sg in (1, -1):
                cobbles.append(
                    dict(
                        xy=xy(p * sg),
                        height_m=h,
                        yaw_degrees=round(yaw + (180 if sg < 0 else 0), 2),
                        size_m=dims,
                        purpose="A low half-buried stone in a mirrored gravel fan.",
                    )
                )
        if len(placed) >= 54:
            break
    L["talus_dressing"] = cobbles
    for group in (
        "spawns",
        "landmarks",
        "chokepoints",
        "lanes",
        "connectors",
        "channels",
        "tributaries",
        "rail_traces",
    ):
        for f in L.get(group, []):
            if "xy" not in f:
                p = f["polyline"]
                f["xy"] = xy(at_station(p, length(p) * 0.5)[0])
            f["height_m"] = round(local_height(z, f["xy"]), 3)
            f["height_reference"] = "ground elevation at xy, metres above the map datum"
            if "top_m" in f and group == "landmarks":
                f["top_m"] = f["height_m"]
            if "polyline" in f:
                f["ground_profile_m"] = [round(local_height(z, pt), 3) for pt in f["polyline"]]
    for f in L["ramps"]:
        f["bottom_m"] = round(local_height(z, f["approach_xy"]), 3)
        f["top_m"] = round(local_height(z, f["polyline"][-1]), 3)
        f["height_m"] = round(f["top_m"] - f["bottom_m"], 3)
        f["height_reference"] = "rise from approach to summit"
    for f in L["jet_only_shelves"]:
        f["top_m"] = round(local_height(z, f["xy"]), 3)
        f["summit_top_m"] = round(local_height(z, f["summit_xy"]), 3)
        f["height_m"] = round(f["top_m"] - local_height(z, f["approach_xy"]), 3)
        f["height_reference"] = "rise from jet approach to shelf"
    for f in L["bridges_overhangs"]:
        f["height_reference"] = "absolute elevation of the solid roof top"
    L["mech"]["full_jet_m"] = 29.0
    L["mech"]["reference"] = "Podless combat-stance dimensions used for cover and visibility"
    L["mech"]["physical_size_basis"] = (
        "Local MWO Timber Wolf Prime, stand.caf frame 0. Blank shoulder armor top 14.38 m, thin mast tip 15.58 m, stock LRM-20 pod tops 15.71 m."
    )
    L["water_description"] = (
        "Two continuous seasonal reaches follow the Copperwash, with dry point bars, tributary beds and paired floodplains."
    )
    L["cover_spacing"] = (
        "Measured along the route to a capsule-reachable firing or hiding stance, including the first and last leg."
    )


def dump_json(path, value):
    def cast(x):
        if isinstance(x, np.integer):
            return int(x)

        if isinstance(x, np.floating):
            return float(x)

        if isinstance(x, np.bool_):
            return bool(x)

        if isinstance(x, np.ndarray):
            return x.tolist()

        raise TypeError(type(x).__name__)

    path.write_text(
        json.dumps(value, indent=2, default=cast, allow_nan=False, ensure_ascii=False) + "\n", encoding="utf-8"
    )


def export_height(out, z):
    lo, hi = float(z.min()), float(z.max())

    packed = np.rint((z.astype(np.float64) - lo) * (65535 / (hi - lo))).astype("<u2")

    np.save(out / "heightmap_m.npy", z.astype("<f4"))

    Image.fromarray(packed).save(out / "heightmap_16.png")

    packed.tofile(out / "heightmap.r16")


def audit_exports(out, z):
    lo, hi = map(float, (z.min(), z.max()))

    raw = np.fromfile(out / "heightmap.r16", dtype="<u2").reshape(z.shape)

    with Image.open(out / "heightmap_16.png") as src:
        image = np.array(src)

    err = float(np.max(np.abs(lo + raw.astype(np.float64) * (hi - lo) / 65535 - z)))

    match = bool(np.array_equal(image, raw))

    return dict(
        shape=list(z.shape),
        orientation="row 0 north; sample (1008,1008) at origin",
        min_m=lo,
        max_m=hi,
        unreal_z_scale=(hi - lo) * 100 / 512,
        unreal_xy_scale=100,
        unreal_actor_center_z_cm=(hi + lo) * 50,
        png_matches_little_endian_r16=match,
        max_quantization_error_m=err,
        symmetry_max_difference_m=float(np.max(np.abs(z - z[::-1, ::-1]))),
        sha256_f32=hashlib.sha256(z.astype("<f4").tobytes()).hexdigest(),
        passed=bool(
            z.shape == (2017, 2017)
            and z.dtype == np.float32
            and lo == 0
            and hi == 150
            and match
            and err <= 0.00115
            and np.array_equal(z, z[::-1, ::-1])
        ),
    )


def check_demos(z, L, foot):
    results = []

    for d in L["duels"]:
        a, b = d["a_xy"], d["b_xy"]

        distance = math.dist(a, b)

        lo, hi = {"brawl": (0, 199.9999), "mid": (300, 500), "long": (600, 900)}[d["band"]]

        ok = foot[nav_rc(z.shape, a)] and foot[nav_rc(z.shape, b)] and lo <= distance <= hi

        results.append(
            dict(
                id=d["id"],
                a_xy=a,
                b_xy=b,
                length_m=round(distance, 2),
                passed=bool(ok and sight_pair_visible(z, a, b, L["bridges_overhangs"], eye_m=12.29)),
            )
        )

    return results


def write_report(out, R):
    n, s, f, e = R["navigation"], R["sightlines"], R["features"], R["terrain"]

    status = "PASS" if R["passed"] else "FAIL"

    lines = [
        "# Redwater Canyon validation",
        "",
        f"**{status}**",
        "",
        f"Heightfield {e['shape'][0]} × {e['shape'][1]} at 1 m. Elevation {e['min_m']:.2f}–{e['max_m']:.2f} m. Unreal Landscape Z scale {e['unreal_z_scale']:.6f}.",
        f"PNG and little-endian R16 match. Maximum quantization error {e['max_quantization_error_m'] * 1000:.3f} mm. Rotation error {e['symmetry_max_difference_m']:.6f} m.",
        "",
        "| Test | Result |",
        "|---|---|",
        *[f"| {k.replace('_', ' ')} | {'PASS' if v else 'FAIL'} |" for k, v in R["checks"].items()],
        "",
        "## Movement",
        "",
        f"Across the full square, **{n['walkable_pct']:.2f}%** meets the 47.9° limit and **{n['comfortable_pct']:.2f}%** is at or below 35°. The exterior cliff rim counts in those totals. After capsule clearance and connectivity, **{n['foot_connected_pct']:.2f}%** can be reached on foot from spawn.",
        "",
        n["method"],
        "",
        "| A* route | Surface distance | Time at 22.5 m/s |",
        "|---|---:|---:|",
    ]

    m = R["movement"]
    lines[lines.index("## Movement") + 2 : lines.index("## Movement") + 2] = [
        f"Within the cliff faces, {m['connected_area_km2']:.2f} of {m['area_inside_km2']:.2f} km² ({m['connected_pct']:.2f}%) is drivable from spawn. Of the highest quarter of terrain, {m['reachable_upper_ground_pct']:.2f}% is accessible on foot.",
        f"At {m['cross_100m_pct']:.2f}% of sampled ground positions a player can travel 100 m straight in four perpendicular directions. Above {m['ground_and_deck_same_xy_m2']:,} m² of lower ground there is also a reachable upper crossing.",
        "",
    ]
    for k, r in n["routes"].items():
        lines.append(
            f"| {k.replace('_', ' ')} | {r.get('length_3d_m', 0):,.1f} m | {r.get('time_s', 0):.2f} s |"
        )

    lines += [
        "",
        "## Visibility",
        "",
        s["method"],
        "",
        f"{s['observer_count']} observers, {s['pair_count']:,} pairs. Maximum {s['max_m']:.2f} m. Visible pairs over 900 m: {len(s['over_900'])}.",
        "",
        "| Farthest visible target (m) | Observer count |",
        "|---|---:|",
    ]

    for bucket, count in zip(s["histogram"]["labels"], s["histogram"]["counts"]):
        lines.append(f"| {bucket} | {count} |")

    low = R["reference_eye_6p9m"]
    lines += [
        "",
        f"At the original 6.9 m eye height, the same {low['observer_count']:,} grid poses give a maximum of {low['max_m']:.2f} m and {len(low['over_900'])} visible pairs over 900 m.",
        "",
        "| Maximum visible distance at 6.9 m eye height (m) | Observer count |",
        "|---|---:|",
    ]
    for bucket, count in zip(low["histogram"]["labels"], low["histogram"]["counts"]):
        lines.append(f"| {bucket} | {count} |")
    lines += [
        "",
        "The open river and mesa skyline have priority in this revision. Actual standing-eye geometry is sampled without a distance cutoff. Weapon and sensor ranges still limit engagement. The file long_sightlines.csv gives both endpoints, the observer surfaces and the 3D length of each sampled line over 900 m.",
        "",
        "## Cover, clearances and encounters",
        "",
        "| Route | Largest gap between usable cover stations, including endpoints |",
        "|---|---:|",
    ]
    for k, r in f["cover_spacing"].items():
        lines.append(f"| {k} | {r['max_gap_m']:.1f} m |")

    lines += ["", "| Named exchange | Distance |", "|---|---:|"]

    for d in R["duels"]:
        lines.append(f"| {d['id']} | {d['length_m']:.1f} m |")

    walls = [r for r in f["cover_features"] if r["kind"] == "full"]
    lips = [r for r in f["cover_features"] if r["kind"] == "hull-down"]
    env = R["environment"]
    lines.extend(
        [
            "",
            f"The {len(lips)} firing lips measure {min(x['height_m'] for x in lips):.2f}–{max(x['height_m'] for x in lips):.2f} m from the gun pad. The lower arm lasers at ±4.95 m clear the crest by at least {min(min(x['lower_muzzle_clearance_m']) for x in lips):.2f} m.",
            f"The {len(walls)} wall crests stand at least {min(x['height_m'] for x in walls):.2f} m above the hiding pad across an 11.85 m frontage.",
            "",
            "| Jet shelf | Approach to shelf | Shelf to summit | Accessible on foot |",
            "|---|---:|---:|---|",
        ]
    )
    for row in f["jet_shelves"]:
        lines.append(
            f"| {row['id']} | {row['approach_to_landing_m']:.2f} m | {row['shelf_to_summit_m']:.2f} m | {'No' if row['jet_only_pad'] else 'Yes'} |"
        )
    sides = env["perimeter"]["sides"].values()
    lines.extend(
        [
            "",
            f"Minimum measured underpass headroom is {min(row['min_headroom_m'] for row in env['underpasses']):.2f} m across the 40 m running strip. Each of the 16 deployment slots is tested at a 6.2 m swept radius.",
            f"Across the four rim faces the smallest tested rise is {min(r['min_rise_m'] for r in sides):.2f} m, and the weakest sampled cross-section still reaches {min(r['min_peak_slope_deg'] for r in sides):.2f}°.",
            "",
            "*Simulation assumptions.* " + env["assumptions"],
        ]
    )
    lines += mesa_combat_lines(R["combat"])
    lines += [
        "",
        "The optics calculation uses the final heightfield and crossing solids. The Unreal screenshots also include decorative plants and embedded face-detail meshes. The native traversal audit is recorded separately in unreal_playtest.txt.",
    ]
    lines += [
        "",
        "The full JSON records individual firing pads, muzzle traces, wall heights, shelf rises, capsule connectivity, corridor widths, deployments, overhead structures, and path coordinates.",
        "",
    ]

    (out / "validation.md").write_text("\n".join(lines), encoding="utf-8")


def record_duels(layout, z, foot):
    """Choose a real exchange near each named landmark, with a clear mirror fixture."""
    axis = np.arange(-900, 901, 30)
    east, north = np.meshgrid(axis, axis)
    points = np.c_[east.ravel(), north.ravel()]
    points = points[foot[HALF - points[:, 1], HALF + points[:, 0]]]
    roofs = layout["bridges_overhangs"]
    for band, ident, target, lower, upper in [
        ("brawl", "toothI", 145, 105, 195),
        ("mid", "fordI", 390, 330, 465),
        ("long", "gradeI", 685, 610, 805),
    ]:
        land = next(s for s in layout["landmarks"] if s["id"] == ident)
        center = np.asarray(land["xy"])
        found = None
        for idx in np.argsort(np.linalg.norm(points - center, axis=1)):
            a = points[idx]
            ds = np.linalg.norm(points - a, axis=1)
            choices = np.flatnonzero((ds >= lower) & (ds <= upper))
            rank = abs(ds[choices] - target) + 0.12 * np.linalg.norm(
                (a + points[choices]) * 0.5 - center, axis=1
            )
            for j in choices[np.argsort(rank)]:
                b = points[j]
                if all(sight_pair_visible(z, a * sign, b * sign, roofs) for sign in (1, -1)):
                    found = a, b
                    break
            if found:
                break
        if found is None:
            raise ValueError("No valid exchange near " + land["name"])
        for sign, suffix in ((1, "A"), (-1, "B")):
            a, b = [xy(p * sign) for p in found]
            layout["duels"].append(
                dict(
                    id=band + suffix,
                    band=band,
                    name=land["name"].rsplit(" ", 1)[0],
                    xy=a,
                    a_xy=a,
                    b_xy=b,
                    polyline=[a, b],
                    height_m=sample_z(z, a),
                    purpose=land["purpose"],
                )
            )


def mesa_foot(z, L):
    clear = nav_overheads(z, nav_clear(nav_slope(z)), L["bridges_overhangs"])
    return nav_regions(clear, [[nav_rc(z.shape, s["xy"]) for s in L["spawns"]]])[0]


def mesa_survey(z, L):
    for f in L["channels"] + L["tributaries"]:
        f["polyline"] = [p for p in f["polyline"] if max(map(abs, p)) < 1008]
    finalize_survey(z, L)
    foot = mesa_foot(z, L)
    _, data = mesa_mobility(z, L)
    L["playtest_traverses"] = mesa_lateral_traverses(z, L, foot, data)
    record_duels(L, z, foot)
    L["brawler_reaches"] = []
    for rid, low, high in [("west", 88.0, 432.0), ("middle", 1534.0, 1906.0)]:
        lane = next(r for r in L["lanes"] if r["id"] == rid)
        path = np.array([at_station(lane["polyline"], k)[0] for k in np.arange(low, high + 1, 2)])
        for sign in (1, -1):
            poly = path * sign
            center = poly[len(poly) // 2]
            L["brawler_reaches"].append(
                dict(
                    id=rid + ("_inner" if sign > 0 else "_opposite"),
                    xy=xy(center),
                    height_m=round(local_height(z, center), 3),
                    polyline=xy(poly),
                    purpose="The next river bend hides opponents driving the same route. The upper rim can see into the reach.",
                )
            )

    def view(p, q, eye, pitch):
        return dict(
            xy=p,
            aim_xy=q,
            eye_m=eye,
            target_above_m=round(
                local_height(z, p) + eye + math.dist(p, q) * math.tan(math.radians(pitch)) - local_height(z, q),
                3,
            ),
        )

    L["playtest_views"] = {
        "riverbank": view([87, 744], [125, 529], 4.1, -2.0),
        "riverpilot": view([87, 744], [125, 529], 12.29, -4.1),
        "upland": view([141, 746], [62, 620], 12.29, -4.3),
        "overview": view([-500, 790], [106, 235], 285, -20),
    }
    if L["bridges_overhangs"]:
        f = next(b for b in L["bridges_overhangs"] if b["id"] == "sillN")
        cx, cy = f["xy"]
        p = [cx - 36.0, cy + 172.0]
        L["playtest_views"]["crossing"] = dict(
            xy=p, aim_xy=f["xy"], eye_m=5.6, target_above_m=f["bottom_m"] - local_height(z, f["xy"]) - 3.0
        )
    L["view_camera"] = dict(xy=[87, 744], look_xy=[125, 529], eye_m=4.1)


def run_validation(out, z, L):
    slopes, clear, foot, _, nav = navigation_audit(
        z, [s["xy"] for s in L["spawns"]], [s["xy"] for s in L["jet_only_shelves"]], [], L["bridges_overhangs"]
    )
    occ, domain = strath_observer_domain(z, clear, foot, L)
    terrain = audit_exports(out, z)
    print("Testing every visibility-grid pair, including views beyond sensor range.", flush=True)
    visibility, cert = strath_visibility(z, occ, L)
    cert.pop("elapsed_s", None)
    lower_eye = sight_audit(z, occ, L["bridges_overhangs"], strath_deck_observers(z, L), eye_m=6.9)
    feats = feature_audit(z, L, foot, occ, slopes)
    env = environment_audit(z, slopes, foot, L)
    duels = check_demos(z, L, foot)
    mobility, data = mesa_mobility(z, L)
    walks = []
    for path in L["playtest_traverses"]:
        endpoints = np.asarray(path["polyline"])[[0, -1]]
        p = np.linspace(*endpoints, 403)
        spans = length(path["polyline"])
        clear_crossing = foot[HALF - np.rint(p[:, 1]).astype(int), HALF + np.rint(p[:, 0]).astype(int)].all()
        walks.append(
            dict(
                id=path["id"], length_m=round(spans, 2), passed=bool(clear_crossing and abs(spans - 200) < 0.02)
            )
        )
    checks = dict(
        exports=terrain["passed"],
        navigation=nav["passes"],
        environment=env["passed"],
        cover_and_jets=feats["passed"],
        open_ground=mobility["passed"],
        lateral_traverses=len(walks) == 4 and all(r["passed"] for r in walks),
        all_six_duels=len(duels) == 6 and all(d["passed"] for d in duels),
        observer_domain=domain["foot_cells_included"],
        sightline_survey_complete=all(
            s["pair_count"] == s["observer_count"] * (s["observer_count"] - 1) // 2
            and sum(s["histogram"]["counts"]) == s["observer_count"]
            and sum(s["pairs_over_900_by_surface"].values()) == len(s["over_900"])
            for s in (visibility, lower_eye)
        ),
    )
    combat = mesa_combat_readings(z, L, foot, visibility)
    sections = combat["brawler_routes"]["sections"]
    checks["short_range_approaches"] = len(sections) == 2 and all(
        b["all_on_spawn_connected_foot_ground"]
        and b["centerline_length_m"] > 300
        and b["maximum_physical_separation_m"] > 200
        and b["under_200m_between_route_poses"]
        for b in sections
    )
    checks["spawn_sight"] = all(
        v["tested_pairs"] == 64 and v["unobstructed_pairs"] == 0 for v in combat["deployment_sight"].values()
    )
    return (
        slopes,
        data,
        dict(
            map=L["name"],
            passed=all(checks.values()),
            checks=checks,
            terrain=terrain,
            navigation=nav,
            observer_domain=domain,
            sightlines=visibility,
            reference_eye_6p9m=lower_eye,
            sightline_design=dict(
                sensor_range_m=900,
                geometry_cap_required=False,
                long_views_csv="long_sightlines.csv",
                range_metric="Horizontal metres. The CSV also gives 3D eye-to-eye length.",
                reason="Preserve the open canyon skyline and report every sampled long view.",
                physical_900m_cap_met=cert["passed"],
            ),
            features=feats,
            environment=env,
            duels=duels,
            movement=mobility,
            off_route_traverses=walks,
            combat=combat,
        ),
    )


def export_long_sightlines(out, report):
    """One record per verified horizontal over-900 m ray, with both supported eye poses."""
    import csv

    destination = out / "long_sightlines.csv"
    surveys = (report["sightlines"], report["reference_eye_6p9m"])
    with destination.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(
            (
                "standing_eye_height_m",
                "a_x_m",
                "a_y_m",
                "a_surface",
                "a_eye_z_m",
                "b_x_m",
                "b_y_m",
                "b_surface",
                "b_eye_z_m",
                "horizontal_distance_m",
                "eye_to_eye_distance_m",
            )
        )
        for survey in surveys:
            rows = sorted(
                survey["over_900"],
                key=lambda r: (-r["distance_m"], r["a_xy"], r["b_xy"], r["a_layer"], r["b_layer"]),
            )
            for ray in rows:
                writer.writerow(
                    (
                        survey["eye_height_m"],
                        *ray["a_xy"],
                        ray["a_layer"],
                        format(ray["a_eye_z_m"], ".3f"),
                        *ray["b_xy"],
                        ray["b_layer"],
                        format(ray["b_eye_z_m"], ".3f"),
                        format(ray["distance_m"], ".3f"),
                        format(ray["eye_to_eye_distance_m"], ".3f"),
                    )
                )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path("redwater_canyon_build"))
    parser.add_argument(
        "--validate-only", action="store_true", help="Audit the files already in the output directory."
    )
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if not args.validate_only:
        print("Building Redwater Canyon.", flush=True)
        z, L = strath_build()
        mesa_survey(z, L)
        export_height(out, z)
        dump_json(out / "layout.json", L)
        ground_dressing(out, z, L)
    z = np.load(out / "heightmap_m.npy", allow_pickle=False)
    L = json.loads((out / "layout.json").read_text(encoding="utf8"))
    slopes, data, report = run_validation(out, z, L)
    export_long_sightlines(out, report)
    dump_json(out / "validation.json", report)
    write_report(out, report)
    import sys

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(errors="replace")
    print((out / "validation.md").read_text(encoding="utf8"), flush=True)
    if not report["passed"]:
        raise SystemExit("Validation failed. Inspect validation.json.")
    if not args.validate_only:
        render_maps(out, z, slopes, L, report)
        mesa_movement_figure(out, L, report["movement"], data)
        write_brief(out, L, report)
    print("Verified output directory", out)


if __name__ == "__main__":
    main()
