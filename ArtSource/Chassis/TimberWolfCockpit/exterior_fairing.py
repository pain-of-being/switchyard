"""Fit the extracted Prime cabin to the stocked Switchyard skeleton for a Canyon target.

Run after extract.py: uv run --offline --with numpy python -B ArtSource/Chassis/TimberWolfCockpit/exterior_fairing.py
Use --cabin to select an existing extracted GLB. All fitting dimensions below are feet-origin chassis cm.
The input GLBs share the same model space (metres, +X forward, +Y up, +Z right).
"""
import argparse
import json
import struct
import sys
from collections import defaultdict
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[2]
SAVED = PROJECT / "Saved" / "TimberWolfCockpit"
sys.path.insert(0, str(HERE.parent / "DragonSlayer"))
from cryfile import quaternion_matrix
from gltfwrite import ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER, Glb

DTYPES = {5121: "u1", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
COMPONENTS = {np.dtype(t): k for k, t in DTYPES.items()}
SHAPES = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
HULL, COCKPIT = 0, 1  # MechChassis::ERegion in ChassisModel.h; eight regions.


class Source:
    def __init__(self, path):
        data = path.read_bytes()
        magic, version, size, length, kind = struct.unpack_from("<4sIII4s", data)
        if (magic, version, size, kind) != (b"glTF", 2, len(data), b"JSON"):
            raise ValueError(f"{path}: expected a binary glTF 2.0 file")
        self.doc = json.loads(data[20:20 + length])
        self.bin = memoryview(data)[28 + length:]

    def accessor(self, index):
        acc = self.doc["accessors"][index]
        view = self.doc["bufferViews"][acc["bufferView"]]
        dtype = np.dtype(DTYPES[acc["componentType"]])
        count, size = acc["count"], SHAPES[acc["type"]]
        return np.ndarray((count, size), dtype, self.bin,
                          view.get("byteOffset", 0) + acc.get("byteOffset", 0),
                          strides=(view.get("byteStride", size * dtype.itemsize), dtype.itemsize))

    def geometry(self, prim):
        attrs = {name: self.accessor(i) for name, i in prim["attributes"].items()}
        return attrs, self.accessor(prim["indices"]).reshape(-1, 3)

    def scene_meshes(self):
        def visit(index, parent):
            node = self.doc["nodes"][index]
            if "matrix" in node:
                local = np.array(node["matrix"]).reshape(4, 4).T
            else:
                x, y, z, w = node.get("rotation", [0, 0, 0, 1])
                local = np.eye(4)
                local[:3, :3] = quaternion_matrix(w, x, y, z) * node.get("scale", [1, 1, 1])
                local[:3, 3] = node.get("translation", [0, 0, 0])
            world = parent @ local
            if "mesh" in node:
                yield node, world
            for child in node.get("children", []):
                yield from visit(child, world)
        for root in self.doc["scenes"][self.doc.get("scene", 0)]["nodes"]:
            yield from visit(root, np.eye(4))


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-20)


def used_vertices(attrs, triangles):
    ids, indices = np.unique(triangles.reshape(-1), return_inverse=True)
    return {key: values[ids] for key, values in attrs.items()}, indices.reshape(-1, 3)


def write_slot(writer, material, pieces):
    """Use one indexed primitive per drawn slot, including the controls sharing the cabin panel finish."""
    fields = pieces[0][0].keys()
    if any(a.keys() != fields for a, _ in pieces):
        raise ValueError("Incompatible vertex attributes on a shared material")
    attributes = {}
    for name in fields:
        data = np.concatenate([a[name] for a, _ in pieces])
        kind = f"VEC{data.shape[1]}"
        index = writer.accessor(data, kind, COMPONENTS[data.dtype], ARRAY_BUFFER, name == "POSITION")
        if name == "COLOR_0" and np.issubdtype(data.dtype, np.integer):
            writer.accessors[index]["normalized"] = True
        attributes[name] = index
    offsets = np.cumsum([0] + [len(a["POSITION"]) for a, _ in pieces[:-1]])
    indices = np.concatenate([t.astype(np.int64).ravel() + off for (_, t), off in zip(pieces, offsets)])
    dtype = np.dtype("<u2" if indices.max() < 65536 else "<u4")
    return dict(attributes=attributes, material=material, mode=4, indices=writer.accessor(
        indices.astype(dtype), "SCALAR", COMPONENTS[dtype], ELEMENT_ARRAY_BUFFER))


def cabin_geometry(source):
    """Apply the shell attachment and each control's neutral transform once, in feet-origin space."""
    parts = []
    for node, matrix in source.scene_meshes():
        linear = matrix[:3, :3]
        if np.linalg.det(linear) <= 0:
            raise ValueError("The extracted cabin should have positive-handed attachment transforms")
        for prim in source.doc["meshes"][node["mesh"]]["primitives"]:
            attrs, triangles = source.geometry(prim)
            attrs["POSITION"] = (attrs["POSITION"] @ linear.T + matrix[:3, 3]).astype("<f4")
            attrs["NORMAL"] = unit(attrs["NORMAL"] @ np.linalg.inv(linear)).astype("<f4")
            if "TANGENT" in attrs:
                tangent = attrs["TANGENT"].copy()
                tangent[:, :3] = unit(tangent[:, :3] @ linear.T)
                attrs["TANGENT"] = tangent
            parts.append((node["name"], prim["material"], attrs, triangles))
    return parts


def beside_pane(points, panes, distance=.10):
    """Distance to an actual pane face or its edge, to pick the surrounding rigid rails in metres."""
    result = np.zeros(len(points), bool)
    for triangle in panes:
        lower, upper = triangle.min(0) - distance, triangle.max(0) + distance
        ids = np.flatnonzero(~result & np.all((points >= lower) & (points <= upper), axis=1))
        if not len(ids):
            continue
        p = points[ids]
        a, b, c = triangle
        normal = np.cross(b - a, c - a)
        length = np.linalg.norm(normal)
        if length < 1e-9:
            continue
        normal /= length
        inside = np.ones(len(p), bool)
        near = np.zeros(len(p), bool)
        for u, v in ((a, b), (b, c), (c, a)):
            edge = v - u
            t = np.clip((p - u) @ edge / (edge @ edge), 0., 1.)
            near |= np.sum((p - u - t[:, None] * edge) ** 2, axis=1) <= distance ** 2
            inside &= np.cross(edge, p - u) @ normal >= -1e-9
        result[ids] = near | (inside & (np.abs((p - a) @ normal) <= distance))
    return result


def rigid_attributes(count, bone, region):
    joints = np.zeros((count, 4), np.uint8)
    weights = np.zeros((count, 4), "<f4")
    joints[:, 0], weights[:, 0] = bone, 1
    uv1 = np.tile(np.float32([region / 7, .5]), (count, 1))
    return dict(JOINTS_0=joints, WEIGHTS_0=weights, TEXCOORD_1=uv1)


def bind_cabin(parts, materials, joints, slots, offset):
    panes = np.concatenate([a["POSITION"][t] for _, i, a, t in parts if materials[i]["name"] == "glass"])
    rails = {"timberwolf_a_cockpit_standard", "timberwolf_a_cockpit_standard_main", "Steel", "Cables"}
    cockpit_faces = 0
    for node, material, attrs, tri in parts:
        name = materials[material]["name"]
        head = np.full(len(tri), name == "glass")
        if node == "Cabin" and name in rails:
            head = beside_pane(attrs["POSITION"][tri].mean(1), panes)
        for selection, bone, region in ((head, "Cockpit", COCKPIT), (~head, "CabFairing", HULL)):
            if np.any(selection):
                indexed, faces = used_vertices(attrs, tri[selection])
                indexed.update(rigid_attributes(len(indexed["POSITION"]), joints.index(bone), region))
                slots[offset + material].append((indexed, faces))
        cockpit_faces += int(head.sum())
    return cockpit_faces


# Height of the cut through the stock outer fairing (X forward, Z up, cm). Reset below the
# aft roof tongue, drop behind the seat bulkhead and follow the underside of the native pane sill.
CUT = np.array([(-180, 1375), (4, 1351), (30, 1319), (52, 1291), (161, 1291),
                (175, 1286), (191, 1246), (204, 1144), (220, 1141), (256, 1137),
                (292, 1141), (333, 1144), (361, 1142), (397, 1144), (414, 1140),
                (426, 1134), (440, 1118), (470, 1110)], dtype=float) / 100


def clip_polygon(polygon, signed):
    """Clip interleaved position, normal and UV. Positive distances are on the retained side."""
    result = []
    last = polygon[-1]
    before = signed(last)
    for vertex in polygon:
        after = signed(vertex)
        if (before < 0) != (after < 0):
            result.append(last + (vertex - last) * (before / (before - after)))
        if after >= 0:
            result.append(vertex)
        last, before = vertex, after
    return result


def core_faces(positions):
    """The original two lofts share a station. Window bows have their own disconnected geometry."""
    xyz = np.rint(positions.reshape(-1, 3) * 100000).astype(np.int64)
    _, ids = np.unique(xyz, axis=0, return_inverse=True)
    ids = ids.reshape(-1, 3)
    by_vertex = defaultdict(list)
    for face, vertices in enumerate(ids):
        for v in vertices:
            by_vertex[int(v)].append(face)
    queue = [int(np.argmin(positions[:, :, 0].min(1)))]
    found = set(queue)
    while queue:
        for v in ids[queue.pop()]:
            for face in by_vertex[int(v)]:
                if face not in found:
                    found.add(face)
                    queue.append(face)
    return found


class Sill:
    """Join the cut stock side to the outside of the native tub without a deck across the pilot."""
    def __init__(self, opaque):
        self.opaque = opaque
        # Barycentrics in profile find the outer side wall at any (x,height) on the cut.
        a, b, c = opaque[:, 0], opaque[:, 1], opaque[:, 2]
        self.a, self.ab, self.ac = a, b - a, c - a
        self.det = self.ab[:, 0] * self.ac[:, 1] - self.ab[:, 1] * self.ac[:, 0]
        self.valid = np.abs(self.det) > 1e-10
        self.det = np.where(self.valid, self.det, 1.)
        self.cache = {}
        self.faces = []

    def inner(self, p):
        x, height, outer = p[:3]
        side = np.sign(outer)
        key = (round(x, 6), round(height, 6), side)
        if key not in self.cache:
            dx, dh = x - self.a[:, 0], height - self.a[:, 1]
            u = (dx * self.ac[:, 1] - dh * self.ac[:, 0]) / self.det
            v = (dh * self.ab[:, 0] - dx * self.ab[:, 1]) / self.det
            hit = self.valid & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1.000001)
            widths = side * (self.a[hit, 2] + u[hit] * self.ab[hit, 2] + v[hit] * self.ac[hit, 2])
            self.cache[key] = max(0., widths.max(initial=0.) - .015)
        # Behind the real tub the two sides meet as a closed aft bulkhead.
        width = min(abs(outer), self.cache[key] * np.clip((x - 1.92) / .16, 0., 1.))
        return np.array([x, height, side * width])

    def edge(self, start, end):
        if abs(start[0] - end[0]) < 1e-7:
            return
        # Follow the real tub between the stock loft's much more widely spaced rings.
        divisions = max(1, int(np.ceil(abs(end[0] - start[0]) / .04)))
        rim = np.linspace(start[:3], end[:3], divisions + 1)
        inner = [self.inner(p) for p in rim]
        for a, b, u, v in zip(rim, rim[1:], inner, inner[1:]):
            for face in (np.array([a, b, v]), np.array([a, v, u])):
                normal = np.cross(face[1] - face[0], face[2] - face[0])
                if np.linalg.norm(normal) < 1e-10:
                    continue
                if normal[1] < 0:
                    face = face[::-1]
                    normal = -normal
                # UVs in metres; the stock Frame finish is continuous across the narrow return.
                self.faces.append(np.column_stack((face, np.tile(unit(normal), (3, 1)), face[:, [0, 2]])))


def fitted_fairing(attrs, triangles, material, sill):
    xyz = attrs["POSITION"][triangles].astype(float)
    core = core_faces(xyz) if material == "Frame" else None
    vertices = np.column_stack((attrs["POSITION"], attrs["NORMAL"], attrs["TEXCOORD_0"])).astype(float)
    pieces = []
    for index, tri in enumerate(triangles):
        if core is not None and index not in core:
            continue  # old window mullions
        points = xyz[index]
        x, heights = points[:, 0], points[:, 1]
        # The old forward/rear lofts each had an internal cap at their common station.
        if core is not None and np.all(np.abs(x - 2.5387) < 1e-5):
            continue
        low, high = x.min(), x.max()
        knots = CUT[(CUT[:, 0] > low) & (CUT[:, 0] < high), 1]
        at_corners = np.interp(x, CUT[:, 0], CUT[:, 1])
        levels = np.r_[at_corners, knots]
        if heights.max() < levels.min() - 1e-7:
            pieces.append(vertices[tri])
            continue
        if heights.min() > levels.max() + 1e-7:
            continue
        for (left, z0), (right, z1) in zip(CUT, CUT[1:]):
            if high < left or low >= right:
                continue
            poly = clip_polygon(vertices[tri], lambda v: v[0] - left)
            if poly:
                poly = clip_polygon(poly, lambda v: right - v[0])
            if not poly:
                continue
            slope = (z1 - z0) / (right - left)
            def clearance(p):
                return z0 + (p[0] - left) * slope - p[1]
            poly = clip_polygon(poly, clearance)
            for corner in range(2, len(poly)):
                face = np.array([poly[0], poly[corner - 1], poly[corner]])
                a, b, c = face[:, :3]
                if np.linalg.norm(np.cross(b - a, c - a)) > 1e-10:
                    pieces.append(face)
            if core is not None and len(poly) >= 3:
                for a, b in zip(poly, poly[1:] + poly[:1]):
                    if abs(clearance(a)) < 1e-7 and abs(clearance(b)) < 1e-7:
                        sill.edge(a, b)
    if core is not None:
        pieces.extend(sill.faces)
    if not pieces:
        return None
    # Merge coincident corners only when their interpolated normals and primary UVs also agree.
    combined = np.concatenate(pieces).astype("<f4")
    combined[:, 3:6] = unit(combined[:, 3:6])
    combined, indices = np.unique(combined, axis=0, return_inverse=True)
    out = dict(POSITION=combined[:, :3], NORMAL=combined[:, 3:6], TEXCOORD_0=combined[:, 6:8])
    bone = attrs["JOINTS_0"][triangles[0, 0], 0]
    out.update(rigid_attributes(len(combined), bone, HULL))
    return out, indices.reshape(-1, 3)


def cabin_slot(source):
    # Unreal remaps these slots to the existing cabin materials, including the pane coverage map.
    pbr = {k: v for k, v in source["pbrMetallicRoughness"].items() if not k.endswith("Texture")}
    material = dict(name="Cabin_" + source["name"], pbrMetallicRoughness=pbr)
    for key in ("doubleSided", "alphaMode", "emissiveFactor"):
        if key in source:
            material[key] = source[key]
    if source["name"] == "glass":
        pbr["baseColorFactor"] = [*pbr["baseColorFactor"][:3], .017]  # clean-pane alpha for untextured viewers
    return material


def compose(body_path, cabin_path, output):
    body, cabin = Source(body_path), Source(cabin_path)
    doc = body.doc
    (mesh_node, transform), = body.scene_meshes()
    if not np.allclose(transform, np.eye(4)):
        raise ValueError("Expected the stock body mesh at the feet-origin datum")
    skin = doc["skins"][mesh_node["skin"]]
    joints = [doc["nodes"][i]["name"] for i in skin["joints"]]
    mesh = doc["meshes"][mesh_node["mesh"]]
    stock = doc["materials"]
    finishes = cabin.doc["materials"]
    materials = stock + [cabin_slot(m) for m in finishes]
    if len(finishes) != 11 or len({m["name"].casefold() for m in materials}) != len(materials):
        raise ValueError("Expected eleven distinct cabin slots, disjoint from all body FNames")

    parts = cabin_geometry(cabin)
    opaque = np.concatenate([a["POSITION"][t] for node, i, a, t in parts
                             if node == "Cabin" and finishes[i]["name"] != "glass"])
    sill = Sill(opaque.astype(float))
    slots = defaultdict(list)
    stock_faces = 0
    for prim in mesh["primitives"]:
        material = prim["material"]
        attrs, tris = body.geometry(prim)
        bone = attrs["JOINTS_0"][tris, 0]
        if np.any(bone != bone[:, :1]):
            raise ValueError("Found a stock triangle spanning rigid sections")
        fairing = bone[:, 0] == joints.index("CabFairing")
        original = ~fairing & (bone[:, 0] != joints.index("Cockpit"))
        if np.any(original):
            slots[material].append(used_vertices(attrs, tris[original]))
            stock_faces += int(original.sum())
        name = stock[material]["name"]
        if name != "Glass" and np.any(fairing):
            piece = fitted_fairing(attrs, tris[fairing], name, sill)
            if piece is not None:
                slots[material].append(piece)

    head_count = bind_cabin(parts, finishes, joints, slots, len(stock))
    writer = Glb("Switchyard fitted Timber Wolf Canyon target")
    inverse = body.accessor(skin["inverseBindMatrices"])
    skin["inverseBindMatrices"] = writer.accessor(inverse, "MAT4", COMPONENTS[inverse.dtype])
    primitives = [write_slot(writer, i, slots[i]) for i in sorted(slots)]
    mesh_name = "SK_TimberWolfRangeTarget"
    mesh_node["name"] = mesh_name
    fitted = dict(mesh, name=mesh_name, primitives=primitives)
    scene = doc["scenes"][doc["scene"]]
    output.parent.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory(dir=output.parent, prefix=".fit-") as work:
        staged = Path(work) / output.name
        writer.save(staged, doc["nodes"], [fitted], materials, scene["nodes"], doc["skins"], scene["name"])
        staged.replace(output)
    total = sum(len(t) for pieces in slots.values() for _, t in pieces)
    native = sum(len(t) for _, _, _, t in parts)
    print(f"{output}\n{total:,} triangles: {stock_faces:,} stock body, "
          f"{total - stock_faces - native:,} fitted fairing, {native:,} donor cabin "
          f"({head_count:,} Cockpit / {native - head_count:,} Hull). "
          f"{len(joints)} stock joints, {len(primitives)} drawn material slots.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--body", type=Path, default=HERE.parent / "Switchyard.glb")
    parser.add_argument("--cabin", type=Path, default=SAVED / "SM_TimberWolfCockpit.glb")
    parser.add_argument("--output", type=Path, default=SAVED / "SK_TimberWolfRangeTarget.glb")
    args = parser.parse_args()
    if args.output.resolve() in (args.body.resolve(), args.cabin.resolve()):
        parser.error("Select an output different from either source mesh")
    compose(args.body, args.cabin, args.output)
