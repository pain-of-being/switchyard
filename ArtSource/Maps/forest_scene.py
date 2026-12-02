"""Forest Colony's compiled vegetation groups and terrain-conforming road strips."""

from collections import defaultdict
from functools import lru_cache
from pathlib import Path
import struct
import sys

import numpy as np

import retail_scenery

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Chassis" / "DragonSlayer"))
from cryfile import Model


def breakable_parts(data):
    """A compound statobj's trunk and stump are children in separate local frames."""
    model = Model(data)
    slots = defaultdict(retail_scenery.Soup)
    for node in model.drawn():
        matrix, offset = node["a"], node["t"]
        pos = node["pos"] @ matrix + offset
        nrm = node["normal"] @ np.linalg.inv(matrix).T
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-12)
        indices = node["tri"].ravel()
        for start, count, material in node["subsets"]:
            label = model.sub_materials[material].lower()
            if not count or any(word in label for word in ("proxy", "occlu", "nodraw")):
                continue
            used, inverse = np.unique(indices[start : start + count], return_inverse=True)
            slots[material].add(pos[used], inverse.reshape(-1, 3), nrm[used], node["uv"][used])
    parts = {}
    for material, soup in slots.items():
        p = soup.part()
        parts[material] = (model.sub_materials[material], p["pos"], p["nrm"], p["uv"], p["tri"])
    # The serialized physics payload incorporates the helper's own transform. It remains in the
    # frame of the rendered part that owns it. Each Forest Colony breakable has one physical part.
    physical_frames = []
    for cid, node in model.nodes.items():
        chunk = model.ch.get(node["object"])
        if (
            not chunk
            or chunk[0] != retail_scenery.MESH
            or not any(struct.unpack_from("<4i", data, chunk[2] + 108))
        ):
            continue
        owner = node["parent"] if node["name"].startswith("$") else cid
        physical_frames.append(model.node_matrix(owner))
    if len(physical_frames) != 1:
        raise ValueError("Unsupported number of physical parts in Forest Colony breakable")
    return model.material_file, parts, physical_frames[0]


def cylinder_collision(data):
    """Read this CGF's single native CryPhysics cylinder, including its local axis and centre."""
    chunks = retail_scenery.read_chunks(data)
    entries = [at for kind, _, at in chunks.values() if kind == retail_scenery.PHYS]
    if len(entries) != 1:
        raise ValueError("Expected one cylinder proxy")
    at = entries[0] + 40
    if struct.unpack_from("<i", data, at + 68)[0] != 5:
        raise ValueError("Expected a CryPhysics cylinder")
    centre = np.array(struct.unpack_from("<3f", data, at + 72))
    axis = np.array(struct.unpack_from("<3f", data, at + 84))
    radius, half_height = struct.unpack_from("<2f", data, at + 96)
    # Chord error is below 1.6 cm even on the unreduced 105.7 m donor diameter.
    segments = 128
    axis /= np.linalg.norm(axis)
    u = np.cross(axis, np.eye(3)[np.argmin(np.abs(axis))])
    u /= np.linalg.norm(u)
    v = np.cross(axis, u)
    angles = np.arange(segments) * (2 * np.pi / segments)
    ring = radius * (np.cos(angles)[:, None] * u + np.sin(angles)[:, None] * v)
    vertices = np.vstack([centre - half_height * axis + ring, centre + half_height * axis + ring])
    faces = []
    for j in range(segments):
        k = (j + 1) % segments
        faces.extend(((j, k, j + segments), (k, k + segments, j + segments)))
    for j in range(1, segments - 1):
        faces.extend(((0, j + 1, j), (segments, segments + j, segments + j + 1)))
    return vertices, np.array(faces)


def records(data, start):
    """Walk the October Forest Colony object tree without scanning vertex bytes for record headers."""

    def visit(at):
        version, children = struct.unpack_from("<HH", data, at)
        if version != 4:
            raise ValueError(f"Unknown Forest Colony scene node at {at}")
        pos = at + 32
        end = pos + struct.unpack_from("<I", data, at + 28)[0]
        while pos < end:
            kind = struct.unpack_from("<I", data, pos)[0]
            if kind == 11:
                count = struct.unpack_from("<I", data, pos + 44)[0]
                size = 72 + 12 * count
            elif kind == 9:
                boundary = struct.unpack_from("<I", data, pos + 108)[0]
                physics = struct.unpack_from("<I", data, pos + 120)[0]
                size = 124 + 12 * (boundary + physics)
            else:
                size = {1: 104, 2: 64, 7: 120, 12: 72}.get(kind)
            if size is None or pos + size > end:
                raise ValueError(f"Unsupported Forest Colony scene record {kind} at {pos}")
            offsets[kind].append(pos)
            pos += size
        for bit in range(8):
            if children & (1 << bit):
                pos = visit(pos)
        return pos

    offsets = defaultdict(list)
    if visit(start) != len(data):
        raise ValueError("Incomplete Forest Colony scene tree")
    return offsets


def vegetation(data, offsets, materials):
    groups = []
    for group in range(struct.unpack_from("<I", data, 32)[0]):
        pos = 36 + group * 336
        model = data[pos : pos + 256].split(b"\0", 1)[0].decode().replace("\\", "/").lower()
        mat = struct.unpack_from("<i", data, pos + 328)[0]
        groups.append((model, materials[mat].lower() if mat >= 0 else ""))
    for pos in offsets:
        group = struct.unpack_from("<H", data, pos + 36)[0]
        x, y, z, scale = struct.unpack_from("<4f", data, pos + 44)
        angle = data[pos + 61] * (2 * np.pi / 255)
        c, s = np.cos(angle), np.sin(angle)
        rotation = np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]]) * scale
        yield "vegetation", *groups[group], rotation, (x, y, z), False


def clipped(triangle, sides):
    """Clip in XY, interpolating Z on the actual exported terrain triangle."""
    polygon = triangle
    for a, b, c in sides:
        output = []
        previous = polygon[-1]
        d = a * previous[0] + b * previous[1] + c
        for point in polygon:
            distance = a * point[0] + b * point[1] + c
            if (d > 0) != (distance > 0):
                t = d / (d - distance)
                output.append(tuple(x + t * (y - x) for x, y in zip(previous, point)))
            if distance > 0:
                output.append(point)
            previous, d = point, distance
        if len(output) < 3:
            return []
        polygon = output
    return polygon


def roads(data, offsets, materials, terrain, origin, library):
    """Drape native strip edges over the same faces (and holes) as the exported ground."""

    @lru_cache(maxsize=256)
    def sector(e, n):
        ids, _ = terrain.faces(e, n)
        y, x = np.divmod(ids, terrain.dim + 1)
        triangles = np.stack((x * terrain.unit, y * terrain.unit, terrain.z[y, x]), axis=2)
        # Match the shading normals in Terrain.write_tiles, including one-sided derivatives at the boundary.
        xm, xp = np.maximum(x - 1, 0), np.minimum(x + 1, terrain.dim)
        ym, yp = np.maximum(y - 1, 0), np.minimum(y + 1, terrain.dim)
        dx = (terrain.z[y, xp] - terrain.z[y, xm]) / ((xp - xm) * terrain.unit)
        dy = (terrain.z[yp, x] - terrain.z[ym, x]) / ((yp - ym) * terrain.unit)
        normals = np.stack((-dx, -dy, np.ones_like(dx)), axis=2)
        normals /= np.linalg.norm(normals, axis=2, keepdims=True)
        return (
            np.concatenate((triangles, normals), axis=2),
            triangles[:, :, :2].min(axis=1),
            triangles[:, :, :2].max(axis=1),
        )

    # Batch nearby strips for culling. Positions are relative to the scene origin, just like ground tiles.
    parts = defaultdict(lambda: defaultdict(retail_scenery.Soup))
    counts = defaultdict(int)
    for pos in offsets:
        count, _, material, u0, u1 = struct.unpack_from("<IIIff", data, pos + 44)
        if count < 4 or count % 2:
            raise ValueError(f"Invalid road strip at {pos}")
        path = materials[material].lower().replace("\\", "/")
        slot = library.finish(path, 0, "")
        if slot is None:
            raise ValueError(f"Unresolved Forest Colony road material: {path}")
        library.finishes[slot]["terrain_overlay"] = True
        pairs = np.frombuffer(data, "<f4", count * 3, pos + 72).reshape(-1, 2, 3)[:, :, :2].astype(float)
        step = (u1 - u0) / (len(pairs) - 1)
        counts[path] += 1
        for i, (start, end) in enumerate(zip(pairs, pairs[1:])):
            # Four inward unit half-planes: the two ends then the two shoulders.
            edges = np.stack((start, end, [start[0], end[0]], [start[1], end[1]]))
            corners = edges[:2].reshape(4, 2)
            centre = corners.mean(axis=0)
            tangents = edges[:, 1] - edges[:, 0]
            lengths = np.linalg.norm(tangents, axis=1)
            if np.min(lengths) < 1e-6:
                continue
            axes = np.column_stack((-tangents[:, 1], tangents[:, 0])) / lengths[:, None]
            offsets_xy = -(axes * edges[:, 0]).sum(axis=1)
            signs = np.sign(axes @ centre + offsets_xy)
            sides = np.column_stack((axes * signs[:, None], offsets_xy * signs))
            low, high = corners.min(axis=0), corners.max(axis=0)
            first = np.maximum(np.floor(low / terrain.width).astype(int), 0)
            last = np.minimum(np.floor(high / terrain.width).astype(int), terrain.side - 1)
            tile = tuple(np.floor(centre / 256).astype(int))
            planes = sides.tolist()
            vertices, faces = [], []
            for n in range(first[1], last[1] + 1):
                for e in range(first[0], last[0] + 1):
                    triangles, mins, maxes = sector(e, n)
                    keep = ((mins < high) & (maxes > low)).all(axis=1)
                    for tri in triangles[keep].tolist():
                        poly = clipped(tri, planes)
                        begin = len(vertices)
                        vertices.extend(poly)
                        faces.extend((begin, begin + k, begin + k + 1) for k in range(1, len(poly) - 1))
            if not faces:
                continue
            vertices = np.array(vertices)
            xyz = vertices[:, :3]
            indices = np.array(faces)
            a, b, c = xyz[indices].transpose(1, 0, 2)
            normal = np.cross(b - a, c - a)
            # Intersections on shared edges can coincide exactly. Omit zero-area triangles.
            keep = normal[:, 2] > 1e-8
            if not np.any(keep):
                continue
            used, inverse = np.unique(indices[keep].ravel(), return_inverse=True)
            indices = inverse.reshape(-1, 3)
            xyz, normals = xyz[used], vertices[used, 3:]
            normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-12)
            distances = xyz[:, :2] @ sides[:, :2].T + sides[:, 2]
            fractions = distances[:, ::2] / np.maximum(distances[:, ::2] + distances[:, 1::2], 1e-10)
            uv = np.column_stack((u0 + (i + fractions[:, 0]) * step, fractions[:, 1]))
            # A small separation gives the unphysicalized layer its own depth in Unreal.
            xyz[:, 2] += 0.06
            parts[tile][slot].add((xyz - origin)[:, [1, 2, 0]], indices, normals[:, [1, 2, 0]], uv)
    meshes = {
        f"SM_ForestRoad_{e:02d}_{n:02d}": {slot: soup.part() for slot, soup in tile.items()}
        for (e, n), tile in sorted(parts.items())
    }
    return meshes, dict(counts)
