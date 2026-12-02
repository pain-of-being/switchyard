"""Read the ocean elevation and placed water polygons from the native scene."""

from collections import defaultdict
import math
import struct
import xml.etree.ElementTree as ET

import numpy as np

from scene import retail_scenery


def volumes(data, start):
    def plausible(pos, end):
        if pos + 44 > end:
            return False
        kind, *box = struct.unpack_from("<I6f", data, pos)
        return (
            1 <= kind <= 30
            and all(math.isfinite(v) and abs(v) < 200000 for v in box)
            and all(box[i] <= box[i + 3] for i in range(3))
            and struct.unpack_from("<I", data, pos + 40)[0] == 0
        )

    records = []

    def scan(offset):
        version, children = struct.unpack_from("<HH", data, offset)
        if version != 4:
            raise ValueError("Unknown water scene node")
        pos = offset + 32
        end = pos + struct.unpack_from("<I", data, offset + 28)[0]
        while pos < end:
            kind = struct.unpack_from("<I", data, pos)[0]
            if kind == 9:
                count = struct.unpack_from("<I", data, pos + 108)[0]
                physics = struct.unpack_from("<I", data, pos + 120)[0]
                records.append((pos, count))
                pos += 124 + 12 * (count + physics)
            elif kind in (1, 2, 7, 12):
                pos += {1: 104, 2: 64, 7: 120, 12: 72}[kind]
            else:
                pos += 44
                while pos < end and not plausible(pos, end):
                    pos += 4
        if pos != end:
            raise ValueError("Damaged water scene record")
        for child in range(8):
            if children & (1 << child):
                pos = scan(pos)
        return pos

    if scan(start) != len(data):
        raise ValueError("Truncated water scene tree")
    return records


def triangulate_boundary(points):
    """Clip ears in XY; this preserves bays in a concave shoreline."""

    def cross(a, b):
        return a[0] * b[1] - a[1] * b[0]

    xy = points[:, :2]
    ring = list(range(len(xy)))
    area = sum(cross(a, b) for a, b in zip(xy, np.roll(xy, -1, axis=0)))
    if area < 0:
        ring.reverse()
    result = []
    while len(ring) > 3:
        for i, b in enumerate(ring):
            a, c = ring[i - 1], ring[(i + 1) % len(ring)]
            if cross(xy[b] - xy[a], xy[c] - xy[a]) <= 1e-7:
                continue

            def inside(p):
                return min(cross(xy[v] - xy[u], xy[p] - xy[u]) for u, v in ((a, b), (b, c), (c, a))) >= -1e-7

            if any(inside(k) for k in ring if k not in (a, b, c)):
                continue
            result.append((a, b, c))
            ring.pop(i)
            break
        else:
            raise ValueError("Cannot triangulate native water boundary")
    result.append(tuple(ring))
    return result


def export(data, terrain, origin, lighting, library, folder):
    _, materials = retail_scenery.asset_tables(data)
    groups = defaultdict(retail_scenery.Soup)
    finishes = {}

    def slot(path, tint):
        path = path.lower().removesuffix(".mtl") + ".mtl"
        record = dict(material=path, color=list(tint), shininess=64.0, specular=[1.0, 1.0, 1.0])
        if path in library.files:
            m = ET.fromstring(library.raw(path))
            record.update(
                shininess=float(m.get("Shininess", "64")),
                specular=[float(v) for v in m.get("Specular", "1,1,1").split(",")],
            )
        for key, item in finishes.items():
            if item == record:
                return key
        name = f"Water{len(finishes):02d}"
        finishes[name] = record
        return name

    def patch(points, triangles, finish):
        verts = (points - origin)[:, [1, 2, 0]]
        indices = np.asarray(triangles, dtype=np.int32)
        down = (
            np.cross(verts[indices[:, 1]] - verts[indices[:, 0]], verts[indices[:, 2]] - verts[indices[:, 0]])[
                :, 1
            ]
            < 0
        )
        indices[down] = indices[down][:, [0, 2, 1]]
        groups[finish].add(verts, indices, np.tile([0.0, 1.0, 0.0], (len(verts), 1)), points[:, :2] * 0.01)

    visible = []
    for pos, count in volumes(data, terrain.object_tree):
        if count < 3:
            continue
        points = (
            np.frombuffer(data, dtype="<f4", count=count * 3, offset=pos + 124).reshape(-1, 3).astype(float)
        )
        if np.any(points[:, :2].max(axis=0) < 0) or np.any(points[:, :2].min(axis=0) > terrain.size):
            continue
        index = struct.unpack_from("<i", data, pos + 56)[0]
        if not 0 <= index < len(materials):
            raise ValueError("Unknown native water material")
        plane = struct.unpack_from("<4f", data, pos + 76)
        points[:, 2] = -(points[:, 0] * plane[0] + points[:, 1] * plane[1] + plane[3]) / plane[2]
        kind = struct.unpack_from("<I", data, pos + 44)[0] & 0xFFFF
        if kind == 3 and count == 4:
            triangles = [(0, 1, 2), (2, 1, 3)]
        else:
            triangles = triangulate_boundary(points)
        finish = slot(materials[index], struct.unpack_from("<3f", data, pos + 64))
        patch(points, triangles, finish)
        visible.append(
            dict(kind=kind, vertices=count, material=finish, fog_density=struct.unpack_from("<f", data, pos + 60)[0],
                 surface_cry_m=points.tolist(), triangles=[list(t) for t in triangles])
        )

    ocean = lighting["ocean"].get("Material")
    has_ocean = bool(ocean and terrain.sea > float(terrain.z.min()))
    if has_ocean:
        size = terrain.size
        points = np.array(
            [[0, 0, terrain.sea], [size, 0, terrain.sea], [size, size, terrain.sea], [0, size, terrain.sea]]
        )
        patch(points, [(0, 1, 2), (0, 2, 3)], slot(ocean, lighting["ocean_fog_color"]))
    if groups:
        retail_scenery.write_glb(
            folder / "Geometry/Water.glb", {"SM_Water": {k: s.part() for k, s in groups.items()}}, finishes
        )
    return dict(
        mesh="SM_Water" if groups else None, global_ocean=has_ocean, volumes=visible, materials=finishes
    )
