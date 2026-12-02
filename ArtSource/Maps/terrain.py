"""Read the 2017 terrain quadtree, stitch adaptive sector edges and decode the authored colour cover."""

from io import BytesIO
import struct

import numpy as np
from PIL import Image


class Terrain:
    def __init__(self, data):
        version, _, flags, _, length, dim, unit, width, side, _, sea = struct.unpack_from("<4B5I2f", data)
        if (version, flags, length) != (24, 2, len(data)) or dim * unit != side * width or side & (side - 1):
            raise ValueError("Unsupported terrain.dat header")
        self.side, self.unit, self.width, self.dim, self.sea = side, unit, width, dim, sea
        self.cells = width // unit
        self.size = dim * unit
        pos = 36 + 336 * struct.unpack_from("<I", data, 32)[0]
        for _ in range(2):
            pos += 4 + 256 * struct.unpack_from("<I", data, pos)[0]
        self.leaves = {}
        for _ in range((4 * side**2 - 1) // 3):
            ver, holes, east, north, _, right, top, _, base, _, n, colors = struct.unpack_from(
                "<HH8f2i", data, pos
            )
            if ver != 7 or holes > 2 or right - east != top - north or not 0 <= colors <= 16:
                raise ValueError(f"Unsupported terrain node at byte {pos}")
            raw = np.frombuffer(data, "<u2", n * n, pos + 44).reshape(n, n)
            pos += 44 + ((2 * n * n + 3) // 4) * 4 + 20
            ids = np.frombuffer(data, np.uint8, colors, pos)
            pos += ((colors + 3) // 4) * 4
            if not n:
                continue
            if right - east != width or n < 2 or self.cells % (n - 1):
                raise ValueError(f"Unsupported adaptive leaf {n} at {east}, {north}")
            codes = raw[:-1, :-1] & 15
            used = sorted(set(int(k) for k in np.unique(codes)) - {15})
            if len(used) > colors:
                raise ValueError("Truncated terrain surface palette")
            palette = np.zeros(16, dtype=np.int16)
            palette[used] = ids[: len(used)]
            palette[15] = -1 if holes else 0
            cells = palette[codes].T.copy()
            if holes == 2:
                cells.fill(-1)
            # The high 12 bits encode steps of 5 cm above the sector base in these client levels.
            heights = base + (raw >> 4).T.astype(np.float32) * 0.05
            self.leaves[int(east) // width, int(north) // width] = (heights, cells)
        if len(self.leaves) != side * side or data[pos : pos + 2] != b"\x04\x00":
            raise ValueError("Incomplete heightfield or unsupported scene tree")
        self.object_tree = pos
        self.z = np.empty((dim + 1, dim + 1), dtype=np.float32)
        for (e, n), (h, _) in sorted(self.leaves.items(), key=lambda row: len(row[1][0])):
            # The more detailed neighbour supplies their shared boundary samples.
            q = np.linspace(0, len(h) - 1, self.cells + 1)
            lo = np.minimum(q.astype(int), len(h) - 2)
            t = q - lo
            rows = h[lo] * (1 - t[:, None]) + h[lo + 1] * t[:, None]
            self.z[n * self.cells : (n + 1) * self.cells + 1, e * self.cells : (e + 1) * self.cells + 1] = (
                rows[:, lo] * (1 - t) + rows[:, lo + 1] * t
            )

    def elevation(self, east, north):
        if not (0 <= east < self.size and 0 <= north < self.size):
            raise ValueError(f"Survey point outside heightfield: {east}, {north}")
        e, n = east / self.unit, north / self.unit
        # Sample the exported faces, including seam fans, coarse sectors and authored holes.
        triangles, _ = self.faces(int(e) // self.cells, int(n) // self.cells)
        y, x = np.divmod(triangles, self.dim + 1)
        candidate = (x.min(axis=1) <= e) & (x.max(axis=1) >= e) & (y.min(axis=1) <= n) & (y.max(axis=1) >= n)
        for xx, yy in zip(x[candidate], y[candidate]):
            dx, dy = xx[1:] - xx[0], yy[1:] - yy[0]
            det = dx[0] * dy[1] - dx[1] * dy[0]
            u = ((e - xx[0]) * dy[1] - (n - yy[0]) * dx[1]) / det
            v = (dx[0] * (n - yy[0]) - dy[0] * (e - xx[0])) / det
            if min(u, v, 1 - u - v) >= -1e-9:
                return float(np.dot([1 - u - v, u, v], self.z[yy, xx]))
        return None

    def faces(self, east, north):
        _, layers = self.leaves[east, north]
        size = len(layers)
        step = self.cells // size
        pitch = self.dim + 1

        def edge_step(key):
            return min(step, self.cells // len(self.leaves[key][1])) if key in self.leaves else step

        west, top, right, bottom = [
            edge_step(k) for k in ((east - 1, north), (east, north + 1), (east + 1, north), (east, north - 1))
        ]
        x, y = np.meshgrid(
            east * self.cells + np.arange(size) * step, north * self.cells + np.arange(size) * step
        )
        p = y * pitch + x
        plain = np.ones_like(p, dtype=bool)
        if west < step:
            plain[:, 0] = False
        if top < step:
            plain[-1, :] = False
        if right < step:
            plain[:, -1] = False
        if bottom < step:
            plain[0, :] = False
        active = plain & (layers >= 0)
        a = p[active]
        b, d = a + step * pitch, a + step
        c = b + step
        # In glTF coordinates (north, up, east), these wind towards the sky.
        triangles = [np.column_stack((a, c, b)), np.column_stack((a, d, c))]
        surfaces = [layers[active], layers[active]]
        fan, ids = [], []
        for row, col in zip(*np.where(~plain & (layers >= 0))):
            a = int(p[row, col])
            b = a + step * pitch
            c = b + step
            d = a + step
            sides = (
                (a, pitch, west if col == 0 else step),
                (b, 1, top if row == size - 1 else step),
                (c, -pitch, right if col == size - 1 else step),
                (d, -1, bottom if row == 0 else step),
            )
            ring = [corner + i * axis for corner, axis, gap in sides for i in range(0, step, gap)]
            center = a + step // 2 * (pitch + 1)
            fan.extend((center, end, start) for start, end in zip(ring, ring[1:] + ring[:1]))
            ids.extend([layers[row, col]] * len(ring))
        if fan:
            triangles.append(np.array(fan))
            surfaces.append(np.array(ids))
        return np.concatenate(triangles), np.concatenate(surfaces)

    def write_tiles(self, folder, origin, writer):
        dn, de = np.gradient(self.z, self.unit)
        group_size = max(1, self.side // 8)
        tiles, total = [], 0
        for first_n in range(0, self.side, group_size):
            meshes = {}
            for first_e in range(0, self.side, group_size):
                parts = {}
                sectors = [
                    self.faces(e, n)
                    for n in range(first_n, first_n + group_size)
                    for e in range(first_e, first_e + group_size)
                ]
                tris = np.concatenate([s[0] for s in sectors])
                ids = np.concatenate([s[1] for s in sectors])
                for layer in np.unique(ids):
                    vs, inverse = np.unique(tris[ids == layer].ravel(), return_inverse=True)
                    n, e = np.divmod(vs, self.dim + 1)
                    xyz = np.column_stack(
                        (n * self.unit - origin[1], self.z[n, e] - origin[2], e * self.unit - origin[0])
                    )
                    normal = np.column_stack((-dn[n, e], np.ones(len(e)), -de[n, e]))
                    normal /= np.linalg.norm(normal, axis=1, keepdims=True)
                    parts[f"Ground{layer:02d}"] = dict(
                        pos=xyz,
                        tri=inverse.reshape(-1, 3),
                        nrm=normal,
                        uv=np.column_stack((e / self.dim, 1.0 - n / self.dim)),
                    )
                if parts:
                    key = f"SM_Ground_{first_n:03d}_{first_e:03d}"
                    meshes[key] = parts
                    tiles.append(key)
                    total += len(tris)
            if meshes:
                writer(
                    folder / f"Terrain_{first_n:03d}.glb",
                    meshes,
                    {slot: {} for model in meshes.values() for slot in model},
                )
        if not tiles:
            raise ValueError("The level contains no drawn terrain")
        return tiles, total


def cover_image(data, max_size=4096):
    if data[:4] != b"CRY\0" or struct.unpack_from("<H", data, 6)[0] != 9:
        raise ValueError("Unsupported cover.ctc version")
    layers = struct.unpack_from("<H", data, 8)[0]
    tile = struct.unpack_from("<H", data, 16)[0]
    if layers != 2 or tile != 256:
        raise ValueError(f"Unsupported CTC layout: {layers} layers, {tile} pixels")
    count = struct.unpack_from("<H", data, 40)[0]
    entries = iter(struct.unpack_from(f"<{count}h", data, 42))
    start = 42 + 2 * count
    nodes = []

    def walk(x, y, depth):
        idx = next(entries)
        if idx < 0:
            return
        nodes.append((depth, x, y, idx))
        for dx, dy in ((0, 0), (0, 1), (1, 0), (1, 1)):
            walk(2 * x + dx, 2 * y + dy, depth + 1)

    walk(0, 0, 0)
    if next(entries, None) is not None or not nodes:
        raise ValueError("Malformed colour cover index")
    stride = struct.unpack_from("<I", data, 24)[0] + struct.unpack_from("<I", data, 36)[0]
    if stride != 2 * tile * tile or start + (max(row[3] for row in nodes) + 1) * stride > len(data):
        raise ValueError("Unsupported colour cover tile sizes")
    header = bytearray(128)
    header[:4] = b"DDS "
    struct.pack_into("<7I", header, 4, 124, 0x81007, tile, tile, tile * tile, 0, 1)
    struct.pack_into("<II4s", header, 76, 32, 4, b"DXT5")
    struct.pack_into("<I", header, 108, 0x1000)
    size = min(max_size, tile * 2 ** max(n[0] for n in nodes))
    image = Image.new("RGB", (size, size))
    for depth, x, y, idx in sorted(nodes):
        extent = size // 2**depth
        if extent == 0:
            continue
        off = start + stride * idx
        with Image.open(BytesIO(header + data[off : off + tile * tile])) as patch:
            image.paste(
                patch.convert("RGB").resize((extent, extent), Image.Resampling.BILINEAR),
                (x * extent, y * extent),
            )
    return image.transpose(Image.Transpose.ROTATE_90)
