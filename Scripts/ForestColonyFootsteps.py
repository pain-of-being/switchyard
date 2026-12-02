"""Bake the visible Forest Colony water beneath planted feet from the prepared 2017 scene."""

import json
import math
import struct
from collections import defaultdict
from pathlib import Path

GRID_CELL_CM = 6400.0


def mesh_triangles(path, name, primitives=None):
    with path.open("rb") as stream:
        magic, version, _, size, kind = struct.unpack("<4sIII4s", stream.read(20))
        if (magic, version, kind) != (b"glTF", 2, b"JSON"):
            raise ValueError(f"Invalid Forest Colony mesh in {path}")
        model = json.loads(stream.read(size))
        size, kind = struct.unpack("<I4s", stream.read(8))
        if kind != b"BIN\0":
            raise ValueError(f"Missing mesh buffer in {path}")
        data = stream.read(size)

    def values(index, expected):
        acc = model["accessors"][index]
        view = model["bufferViews"][acc["bufferView"]]
        formats = {
            (5126, "VEC3"): "<3f",
            (5121, "SCALAR"): "<B",
            (5123, "SCALAR"): "<H",
            (5125, "SCALAR"): "<I",
        }
        if acc["type"] != expected or view["buffer"] != 0:
            raise ValueError(f"Unexpected embedded {expected} accessor in {path}")
        fmt = struct.Struct(formats[acc["componentType"], expected])
        start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
        stride = view.get("byteStride", fmt.size)
        return [fmt.unpack_from(data, start + stride * i) for i in range(acc["count"])]

    mesh = next(m for m in model["meshes"] if m["name"] == name)
    selected = range(len(mesh["primitives"])) if primitives is None else primitives
    for i in selected:
        part = mesh["primitives"][i]
        if part.get("mode", 4) != 4:
            raise ValueError(f"Non-triangle water geometry on {name}")
        # glTF is Y-up metres. The map's prepared instance transforms take UE-local centimetres.
        points = [
            (100 * x, 100 * z, 100 * y)
            for x, y, z in values(part["attributes"]["POSITION"], "VEC3")
        ]
        indices = [r[0] for r in values(part["indices"], "SCALAR")]
        yield points, list(zip(indices[::3], indices[1::3], indices[2::3], strict=True))


def placed(points, transform):
    tx, ty, tz, qx, qy, qz, qw, sx, sy, sz = transform
    result = []
    for x, y, z in points:
        x, y, z = x * sx, y * sy, z * sz
        a, b, c = 2 * (qy * z - qz * y), 2 * (qz * x - qx * z), 2 * (qx * y - qy * x)
        result.append(
            (
                tx + x + qw * a + qy * c - qz * b,
                ty + y + qw * b + qz * a - qx * c,
                tz + z + qw * c + qx * b - qy * a,
            )
        )
    return result


def water_patches(survey, input_folder):
    geom = Path(input_folder) / "Geometry"
    flow = survey["water"]["forest"]["surface_geometry"]
    groups = defaultdict(list)

    def add(region, points, indices):
        for i, j, k in indices:
            a, b, c = points[i], points[j], points[k]
            ux, uy, uz = (b[n] - a[n] for n in range(3))
            vx, vy, vz = (c[n] - a[n] for n in range(3))
            nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
            # The channel floor can be sloped. Folded and near-vertical faces are spray.
            if abs(nz) < 1e-6 or nz * nz < nx * nx + ny * ny:
                continue
            cell = (
                region,
                *(
                    math.floor((a[n] + b[n] + c[n]) / (3 * GRID_CELL_CM))
                    for n in range(2)
                ),
            )
            groups[cell].extend((a, b, c))

    for points, indices in mesh_triangles(
        geom / flow["horizontal"], survey["water"]["mesh"]
    ):
        add("lake", points, indices)

    by_mesh = {p["mesh"]: p for p in flow["flow_primitives"]}
    rivers = islands = 0
    ox, oy, _ = survey["origin_m"]
    for proto in survey["scene"]["prototypes"]:
        name = Path(proto["model"]).stem
        if name == "forestcolony_river":
            instances = proto["instances"]
            rivers += len(instances)
        elif name == "forestcolony_river_stretch" and proto["override"].endswith(
            "forestcolony_water_rapids_snow"
        ):
            # This island channel has a shallow bed above the sea. The other snow instances
            # sit over the main river sheets, and the two upland stretches are cliff effects.
            x, y = 100 * (4027.36 - oy), 100 * (3294.01 - ox)
            instances = [
                t for t in proto["instances"] if math.hypot(t[0] - x, t[1] - y) < 100
            ]
            islands += len(instances)
        else:
            continue
        if instances:
            p = by_mesh[proto["visual"]]
            for points, indices in mesh_triangles(
                geom / p["file"], p["mesh"], p["primitives"]
            ):
                for transform in instances:
                    add("channel", placed(points, transform), indices)
    if (rivers, islands) != (3, 1):
        raise ValueError(
            f"Expected three Forest rivers and one island channel, found {rivers} and {islands}"
        )

    result = []
    for corners in groups.values():
        low = tuple(min(p[n] for p in corners) for n in range(2))
        high = tuple(max(p[n] for p in corners) for n in range(2))
        result.append((low, high, corners))
    return result


def assign(arena, survey, input_folder):
    import unreal as ue

    patches = []
    for low, high, corners in water_patches(survey, input_folder):
        patch = ue.RangeFootstepWaterPatch()
        patch.set_editor_property("min_xy", ue.Vector2D(*low))
        patch.set_editor_property("max_xy", ue.Vector2D(*high))
        patch.set_editor_property("corners", [ue.Vector(*p) for p in corners])
        patches.append(patch)
    arena.set_editor_property("footstep_water_patches", patches)
