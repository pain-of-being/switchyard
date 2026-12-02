"""Read the compiled physical shapes of a fitted CryEngine attachment in its model frame."""
from itertools import product
import struct

import numpy as np


def _box(blob, material):
    # CryPhysics stores the frame's local axes as rows, followed by the orientation flag,
    # centre and half extents. Triangulating its six flat faces preserves the exact surface.
    basis = np.frombuffer(blob, '<f4', 9, 96).reshape(3, 3)
    oriented, = struct.unpack_from('<i', blob, 132)
    center = np.frombuffer(blob, '<f4', 3, 136)
    half = np.frombuffer(blob, '<f4', 3, 148)
    if (oriented not in (0, 1) or (half <= 0).any() or
            (oriented and not np.allclose(basis @ basis.T, np.eye(3), atol=1e-3))):
        raise ValueError('Invalid attachment box')
    corners = np.array(list(product((-1, 1), repeat=3))) * half
    vertices = (corners @ basis if oriented else corners) + center
    faces = np.array([(0, 1, 3), (0, 3, 2), (4, 6, 7), (4, 7, 5),
                      (0, 4, 5), (0, 5, 1), (2, 3, 7), (2, 7, 6),
                      (0, 2, 6), (0, 6, 4), (1, 5, 7), (1, 7, 3)])
    return vertices, faces, np.full(len(faces), material)


def _triangles(blob, material):
    vertices, faces = struct.unpack_from('<2I', blob, 96)
    if not vertices or not faces or bytes(blob[112:114]) != b'\x00\x00':
        raise ValueError('Unsupported physical triangle mesh encoding')
    points = np.frombuffer(blob, '<f4', vertices * 3, 114).reshape(-1, 3)
    start = 114 + vertices * 12
    indices = np.frombuffer(blob, '<u2', faces * 3, start).reshape(-1, 3)
    start += faces * 6
    ids = np.frombuffer(blob, 'B', faces, start + 1) if blob[start] else np.full(faces, material)
    return points, indices, ids


def _cylinder(blob, material):
    # CryPhysics cylinder::type = 5, followed by center, unit axis, radius and half-height.
    # Sixty-four sides bound the radial tessellation error below 0.13 percent.
    center = np.frombuffer(blob, '<f4', 3, 96)
    axis = np.frombuffer(blob, '<f4', 3, 108)
    radius, half = struct.unpack_from('<ff', blob, 120)
    if abs(np.linalg.norm(axis)-1.) > 1.e-4 or min(radius, half) <= 0:
        raise ValueError('Invalid attachment cylinder')
    tangent = np.cross(axis, np.eye(3)[np.argmin(abs(axis))])
    tangent /= np.linalg.norm(tangent)
    angles = np.arange(64)*2*np.pi/64
    ring = radius * (np.outer(np.cos(angles), tangent) + np.outer(np.sin(angles), np.cross(axis, tangent)))
    vertices = np.concatenate((center-half*axis+ring, center+half*axis+ring))
    faces = []
    for i in range(64):
        j = (i+1)%64
        faces.extend(((i,j,64+j),(i,64+j,64+i)))
    for i in range(1,63):
        faces.extend(((0,i+1,i),(64,64+i,65+i)))
    return vertices, np.asarray(faces), np.full(len(faces), material)


def _sphere(blob, material):
    # CryPhysics sphere::type = 4: centre and radius, then its bounding box (axes, orientation flag,
    # centre, half extents). SHD-IIC proxies use it. A 32 by 16 inscribed UV sphere stays
    # within 0.5 percent of the radius.
    center = np.frombuffer(blob, '<f4', 3, 96)
    radius, = struct.unpack_from('<f', blob, 108)
    if radius <= 0 or not np.allclose(np.frombuffer(blob, '<f4', 3, 152), center, atol=1e-5) or \
            not np.allclose(np.frombuffer(blob, '<f4', 3, 164), radius, rtol=1e-4):
        raise ValueError('Invalid attachment sphere')
    longitude = np.arange(32)*2*np.pi/32
    latitude = np.arange(1, 16)*np.pi/16
    rings = np.stack([np.outer(np.sin(latitude), np.cos(longitude)), np.outer(np.sin(latitude), np.sin(longitude)),
                      np.repeat(np.cos(latitude)[:, None], 32, 1)], -1).reshape(-1, 3)
    vertices = center + radius*np.concatenate(([[0, 0, 1]], rings, [[0, 0, -1]]))
    bottom = len(vertices) - 1
    faces = []
    for i in range(32):
        j = (i+1)%32
        faces.append((0, 1+i, 1+j))
        faces.append((bottom, 1+14*32+j, 1+14*32+i))
        for r in range(14):
            a, b = 1+r*32, 1+(r+1)*32
            faces.extend(((a+i, b+i, b+j), (a+i, b+j, a+j)))
    return vertices, np.asarray(faces), np.full(len(faces), material)


def surfaces(model):
    """Yield vertices (metres), indices and per-face material IDs. The serialized vertices
    and box frame already include the CGA node transform; apply only the CDF attachment."""
    for node in model.nodes.values():
        if not node['name'].lower().startswith('$physics_proxy'):
            continue
        meta = model.ch[node['object']][2]
        refs = [ref for ref in struct.unpack_from('<4i', model.b, meta + 108) if ref]
        if not refs:
            # Donors can retain an empty, non-drawn node header with all 16 stream IDs
            # and all four geometry IDs stripped. There is no collision shape on that node.
            if not any(struct.unpack_from('<16i', model.b, meta + 44)):
                continue
            raise ValueError(f"{node['name']} has no serialized geometry")
        for ref in dict.fromkeys(refs):
            kind, _, offset, length = model.ch[ref]
            blob = memoryview(model.b)[offset + 16:offset + length]
            version, = struct.unpack_from('<I', blob, 24)
            material, = struct.unpack_from('<I', blob, 80)
            geometry, = struct.unpack_from('<I', blob, 92)
            if kind != 0xCCCC0018 or version != 1 or geometry not in (0, 1, 4, 5):
                raise ValueError(f"Unsupported physical geometry {geometry} v{version} in {node['name']}")
            points, indices, ids = {0: _box, 1: _triangles, 4: _sphere, 5: _cylinder}[geometry](blob, material)
            if not np.isfinite(points).all() or indices.max() >= len(points):
                raise ValueError(f"Invalid physical vertices or indices in {node['name']}")
            yield points, indices, ids
