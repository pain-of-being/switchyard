"""Readers for the CryEngine 3 compiled files in an installed MWO mech archive (chunk file version 0x745).

Everything here is read only and uses the Python standard library plus numpy. Units are the files' own: metres for
vertices and bone positions, centimetres for the translation inside a node matrix. Nothing here changes an axis;
see convert.py for the single place where model space becomes chassis space.
"""
import collections
import struct
import zipfile

import numpy as np

NODE, MESH, STREAM, SUBSETS, MTLNAME, PHYS, HELPER = 0xCCCC000B, 0xCCCC0000, 0xCCCC0016, 0xCCCC0017, 0xCCCC0014, 0xCCCC0018, 0xCCCC0001
BONES, BONES_PHYS = 0xACDC0000, 0xACDC0001
STREAM_POSITION, STREAM_NORMAL, STREAM_UV, STREAM_INDEX = 0, 1, 2, 5


class Pak:
    """A mech archive's members by lower-case, forward-slash name."""

    def __init__(self, path):
        self.zip = zipfile.ZipFile(path)
        self.names = {n.lower().replace('\\', '/'): n for n in self.zip.namelist()}

    def read(self, name):
        return self.zip.read(self.names[name.lower().replace('\\', '/')])

    def has(self, name):
        return name.lower().replace('\\', '/') in self.names


def chunks(b):
    """The chunk table of a compiled file: id to (type, version, offset, size)."""
    assert b[:6] == b'CryTek', b[:8]
    kind, version, table = struct.unpack_from('<III', b, 8)
    assert version == 0x745, hex(version)
    count = struct.unpack_from('<I', b, table)[0]
    out = {}
    for k in range(count):
        t, v, o, i, s = struct.unpack_from('<IIIII', b, table + 4 + k * 20)
        out[i] = (t, v, o, s)
    return out


def cstring(b):
    return b.split(b'\0', 1)[0].decode('latin1')


def bones(b):
    """The skeleton of a CHR: a list of dicts in file order, with parent index and bind-pose world matrix (3x4)."""
    ch = chunks(b)
    t, v, o, size = next(c for c in ch.values() if c[0] == BONES)
    count, rem = divmod(size - 48, 584)
    assert rem == 0
    out = []
    for i in range(count):
        at = o + 48 + i * 584
        world = np.array(struct.unpack_from('<12f', b, at + 264), dtype=np.float64).reshape(3, 4)
        name = cstring(b[at + 312:at + 568])
        offset = struct.unpack_from('<i', b, at + 568 + 4)[0]
        out.append(dict(index=i, name=name, parent=i + offset if offset else -1, world=world))
    return out


def material_names(b):
    """The material chunks of a model: id to (name, physical type, child ids)."""
    ch = chunks(b)
    out = {}
    for cid, (t, v, o, s) in ch.items():
        if t == MTLNAME:
            pt, nchildren = struct.unpack_from('<II', b, o + 152)
            out[cid] = (cstring(b[o + 24:o + 152]), pt, struct.unpack_from('<%dI' % nchildren, b, o + 160))
    return out


class Model:
    """A compiled CGA or CGF: its drawn meshes with node transforms applied, and its helper nodes."""

    def __init__(self, data):
        self.b = data
        self.ch = chunks(data)
        mats = material_names(data)
        roots = [c for c, m in mats.items() if m[2]]
        top = min(roots) if roots else min(mats)
        self.material_file = mats[top][0]
        self.sub_materials = [mats[c][0] for c in mats[top][2]] if roots else [mats[top][0]]
        self.nodes = {}
        for cid, (t, v, o, s) in self.ch.items():
            if t == NODE:
                name = cstring(data[o + 16:o + 80])
                obj, parent = struct.unpack_from('<ii', data, o + 80)
                matrix = np.array(struct.unpack_from('<16f', data, o + 100), dtype=np.float64).reshape(4, 4)
                self.nodes[cid] = dict(id=cid, name=name, object=obj, parent=parent, matrix=matrix)

    def to_model(self, point, node):
        """A point in a node's own frame to the model's frame. Row-vector matrices; the translation is in centimetres."""
        point = np.asarray(point, dtype=np.float64)
        while node != -1:
            m = self.nodes[node]['matrix']
            point = point @ m[:3, :3] + m[3, :3] * .01
            node = self.nodes[node]['parent']
        return point

    def node_matrix(self, node):
        """The 3x3 and translation (metres) taking a node's frame to the model's: p_model = p @ A + t."""
        a, t = np.eye(3), np.zeros(3)
        while node != -1:
            m = self.nodes[node]['matrix']
            a, t = a @ m[:3, :3], t @ m[:3, :3] + m[3, :3] * .01
            node = self.nodes[node]['parent']
        return a, t

    def helpers(self, prefixes=('fire', 'missile')):
        """Helper nodes by name, each as its origin in the model's frame (metres)."""
        out = {}
        for cid, n in self.nodes.items():
            if n['name'].lower().startswith(prefixes):
                out[n['name']] = self.to_model((0, 0, 0), cid)
        return out

    def stream(self, mesh_offset, kind, width, dtype):
        sid = struct.unpack_from('<16i', self.b, mesh_offset + 44)[kind]
        if not sid:
            return None
        so = self.ch[sid][2]
        f, typ, count, size = struct.unpack_from('<iiii', self.b, so + 16)
        assert typ == kind
        if size != width:
            return None
        return np.frombuffer(self.b, dtype=dtype, count=count * (width // np.dtype(dtype).itemsize), offset=so + 40)

    def drawn(self):
        """Every drawn mesh node: dict(name, node, a, t, pos, normal, uv, tri, subsets) in the node's own frame.

        `subsets` is a list of (first index, index count, material index). Helper meshes ($...) and meshes the file
        flags as not drawn are left out."""
        out = []
        for cid, n in sorted(self.nodes.items()):
            if n['name'].startswith('$') or n['object'] not in self.ch or self.ch[n['object']][0] != MESH:
                continue
            mo = self.ch[n['object']][2]
            flags, flags2, nverts, nidx, nsub, subsets_id = struct.unpack_from('<6i', self.b, mo + 16)
            if flags & 1 or not struct.unpack_from('<16i', self.b, mo + 44)[STREAM_POSITION]:
                continue
            pos = self.stream(mo, STREAM_POSITION, 12, '<f4').reshape(-1, 3).astype(np.float64)
            nrm = self.stream(mo, STREAM_NORMAL, 12, '<f4')
            nrm = nrm.reshape(-1, 3).astype(np.float64) if nrm is not None else None
            uv = self.stream(mo, STREAM_UV, 8, '<f4')
            uv = uv.reshape(-1, 2).astype(np.float64) if uv is not None else np.zeros((len(pos), 2))
            idx = self.stream(mo, STREAM_INDEX, 2, '<u2')
            idx = idx.astype(np.int64) if idx is not None else self.stream(mo, STREAM_INDEX, 4, '<u4').astype(np.int64)
            so = self.ch[subsets_id][2]
            subsets = [struct.unpack_from('<5i', self.b, so + 32 + k * 36) for k in range(struct.unpack_from('<i', self.b, so + 20)[0])]
            a, t = self.node_matrix(cid)
            out.append(dict(name=n['name'], node=cid, a=a, t=t, pos=pos, normal=nrm, uv=uv, tri=idx.reshape(-1, 3),
                            subsets=[(first, count, mat) for first, count, fv, vc, mat in subsets], mesh_offset=mo))
        return out


def quaternion_matrix(w, x, y, z):
    """Rotation matrix R (column vectors, v' = R @ v) of a quaternion given as w, x, y, z."""
    n = np.sqrt(w * w + x * x + y * y + z * z)
    w, x, y, z = w / n, x / n, y / n, z / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
