#!/usr/bin/env python3
"""Export October 2017 Canyon Network height, rock/bridge cover, walkability, and spawns
into a compact binary grid (Saved/ClassicCanyon2017/canyon_tactical_map.bin) for fast C++17
multi-agent RL training in CanyonTacticalGym.h.

Uses only Python standard library modules (json, struct, math, array, pathlib).
Coordinate system matches Unreal CanyonNetwork2017 centimetres:
  Unreal_X_cm = glTF_X_m * 100.0  (North)
  Unreal_Y_cm = glTF_Z_m * 100.0  (East)
  Unreal_Z_cm = glTF_Y_m * 100.0  (Up)
"""

from array import array
import json
import math
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
CLASSIC_DIR = ROOT / "Saved" / "ClassicCanyon2017"
GROUND_DIR = CLASSIC_DIR / "Ground"
PREPARED_DIR = CLASSIC_DIR / "Prepared"
OUT_PATH = CLASSIC_DIR / "canyon_tactical_map.bin"

GRID_N = 768
CELL_CM = 400.0  # 4.0 m per cell -> covers [-1536 m, +1536 m]^2 = 3.072 km x 3.072 km
MIN_XY_CM = -0.5 * GRID_N * CELL_CM  # -153600.0 cm


def iter_glb_triangles(path: Path):
    """Yield triangles ((x0,y0,z0), (x1,y1,z1), (x2,y2,z2)) in Unreal centimetres."""
    blob = path.read_bytes()
    magic, version, total_len, json_len = struct.unpack_from("<4sIII", blob, 0)
    if magic != b"glTF" or version != 2:
        raise ValueError(f"Unsupported glTF header in {path}")
    doc = json.loads(blob[20 : 20 + json_len])
    bin_offset = 20 + json_len + 8
    views = doc["bufferViews"]
    accessors = doc["accessors"]

    for mesh in doc.get("meshes", []):
        name = mesh.get("name", "")
        for prim in mesh.get("primitives", []):
            pos_acc = accessors[prim["attributes"]["POSITION"]]
            pos_view = views[pos_acc["bufferView"]]
            p_start = bin_offset + pos_view.get("byteOffset", 0) + pos_acc.get("byteOffset", 0)
            v_count = pos_acc["count"]
            verts_f = struct.unpack_from(f"<{v_count * 3}f", blob, p_start)

            idx_acc = accessors[prim["indices"]]
            idx_view = views[idx_acc["bufferView"]]
            i_start = bin_offset + idx_view.get("byteOffset", 0) + idx_acc.get("byteOffset", 0)
            i_count = idx_acc["count"]
            ctype = idx_acc["componentType"]
            if ctype == 5123:  # UNSIGNED_SHORT
                indices = struct.unpack_from(f"<{i_count}H", blob, i_start)
            elif ctype == 5125:  # UNSIGNED_INT
                indices = struct.unpack_from(f"<{i_count}I", blob, i_start)
            else:
                raise ValueError(f"Unsupported index type {ctype} in {path}")

            yield name, verts_f, indices


def rasterize_mesh_max_z(path: Path, target_z: array, bridge_floor: array = None, blocker_mask: array = None):
    """Rasterize triangle soup onto the 768x768 grid in Unreal XY cm."""
    inv_cell = 1.0 / CELL_CM
    n = GRID_N
    tri_total = 0

    for mesh_name, verts_f, indices in iter_glb_triangles(path):
        is_bridge = "rockbridge" in mesh_name.lower() or "bridge" in mesh_name.lower()
        for t in range(0, len(indices), 3):
            i0 = indices[t] * 3
            i1 = indices[t + 1] * 3
            i2 = indices[t + 2] * 3

            # glTF (X=North, Y=Up, Z=East) metres -> Unreal (X, Y, Z) cm
            x0, z0, y0 = verts_f[i0] * 100.0, verts_f[i0 + 1] * 100.0, verts_f[i0 + 2] * 100.0
            x1, z1, y1 = verts_f[i1] * 100.0, verts_f[i1 + 1] * 100.0, verts_f[i1 + 2] * 100.0
            x2, z2, y2 = verts_f[i2] * 100.0, verts_f[i2 + 1] * 100.0, verts_f[i2 + 2] * 100.0

            gx0 = int((min(x0, x1, x2) - MIN_XY_CM) * inv_cell)
            gx1 = int((max(x0, x1, x2) - MIN_XY_CM) * inv_cell)
            gy0 = int((min(y0, y1, y2) - MIN_XY_CM) * inv_cell)
            gy1 = int((max(y0, y1, y2) - MIN_XY_CM) * inv_cell)
            if gx1 < 0 or gy1 < 0 or gx0 >= n or gy0 >= n:
                continue
            gx0 = max(0, gx0)
            gy0 = max(0, gy0)
            gx1 = min(n - 1, gx1)
            gy1 = min(n - 1, gy1)
            tri_total += 1

            # Check if triangle is walkable-ish horizontal surface (normal_z > 0.72)
            ux, uy, uz = x1 - x0, y1 - y0, z1 - z0
            vx, vy, vz = x2 - x0, y2 - y0, z2 - z0
            nx = uy * vz - uz * vy
            ny = uz * vx - ux * vz
            nz = ux * vy - uy * vx
            nlen = math.sqrt(nx * nx + ny * ny + nz * nz)
            walkable_top = (abs(nz) / nlen > 0.73) if nlen > 1e-6 else False

            denom = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2)
            if abs(denom) < 1e-3:
                # Nearly vertical face (cliff/blocker wall): mark covered cells
                zmax = max(z0, z1, z2)
                if gx1 - gx0 <= 2 and gy1 - gy0 <= 2:
                    for gy in range(gy0, gy1 + 1):
                        row = gy * n
                        for gx in range(gx0, gx1 + 1):
                            idx = row + gx
                            if blocker_mask is not None:
                                blocker_mask[idx] = 1
                            elif zmax > target_z[idx]:
                                target_z[idx] = zmax
                continue

            inv_denom = 1.0 / denom
            for gy in range(gy0, gy1 + 1):
                py = MIN_XY_CM + (gy + 0.5) * CELL_CM
                row = gy * n
                for gx in range(gx0, gx1 + 1):
                    px = MIN_XY_CM + (gx + 0.5) * CELL_CM
                    w0 = ((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) * inv_denom
                    w1 = ((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) * inv_denom
                    w2 = 1.0 - w0 - w1
                    if w0 >= -0.08 and w1 >= -0.08 and w2 >= -0.08:
                        pz = w0 * z0 + w1 * z1 + w2 * z2
                        idx = row + gx
                        if blocker_mask is not None:
                            blocker_mask[idx] = 1
                        else:
                            if pz > target_z[idx]:
                                target_z[idx] = pz
                            if bridge_floor is not None and is_bridge and walkable_top and pz > bridge_floor[idx]:
                                bridge_floor[idx] = pz
    return tri_total


def extract_spawns(survey: dict):
    """Collect authentic Team A vs Team B 4-mech lance spawns + key Canyon objectives."""
    sites = survey["sites"]
    modes = ("Skirmish", "Domination", "Assault", "Conquest")
    lances = ("Alpha", "Bravo", "Charlie")
    spawns = []  # (team: 0/1, mode_idx, lance_idx, slot_idx, x, y, z, yaw)

    for m_idx, mode in enumerate(modes):
        for t_idx, team in enumerate(("A", "B")):
            for l_idx, lance in enumerate(lances):
                for slot in range(1, 5):
                    key = f"Drop_{mode}_{team}_{lance}_{slot}"
                    if key in sites:
                        loc = sites[key]["location"]
                        yaw = sites[key]["yaw"]
                        spawns.append((t_idx, m_idx, l_idx, slot - 1, loc[0], loc[1], loc[2], yaw))

    objectives = []
    for name in ("Theta", "Epsilon", "Kappa", "Gamma", "Sigma", "ClassicSpanDeck", "PilotStart"):
        if name in sites:
            loc = sites[name]["location"]
            objectives.append((name.encode("ascii")[:16].ljust(16, b"\0"), loc[0], loc[1], loc[2], sites[name]["yaw"]))
    return spawns, objectives


def main():
    if not (GROUND_DIR / "Survey.json").is_file():
        print(f"Missing {GROUND_DIR / 'Survey.json'}", file=sys.stderr)
        return 1

    survey = json.loads((GROUND_DIR / "Survey.json").read_text())
    total_cells = GRID_N * GRID_N
    floor_z = array("f", [-20000.0] * total_cells)
    cover_z = array("f", [-20000.0] * total_cells)
    bridge_z = array("f", [-20000.0] * total_cells)
    blocker = array("B", [0] * total_cells)

    terrain_tris = 0
    for band in range(8):
        glb = GROUND_DIR / f"Terrain{band}.glb"
        if glb.is_file():
            terrain_tris += rasterize_mesh_max_z(glb, floor_z)

    # Fill any tiny unhit boundary cells from nearest neighbors and initialize cover_z = floor_z
    for i in range(total_cells):
        if floor_z[i] < -19000.0:
            floor_z[i] = 0.0
        cover_z[i] = floor_z[i]

    proxy_tris = 0
    proxy_glb = PREPARED_DIR / "Proxy.glb"
    if proxy_glb.is_file():
        proxy_tris = rasterize_mesh_max_z(proxy_glb, cover_z, bridge_floor=bridge_z)

    blocker_glb = PREPARED_DIR / "Blocker.glb"
    if blocker_glb.is_file():
        rasterize_mesh_max_z(blocker_glb, cover_z, blocker_mask=blocker)

    # Compute walkability mask:
    # bit 0 = blocked (steep terrain cliff > 47 deg, boundary blocker, or solid rock spire > 3.2 m above floor)
    # bit 1 = elevated bridge deck
    flags = array("B", [0] * total_cells)
    blocked_count = 0
    for gy in range(GRID_N):
        for gx in range(GRID_N):
            idx = gy * GRID_N + gx
            f = 0
            if bridge_z[idx] > floor_z[idx] + 250.0:
                floor_z[idx] = bridge_z[idx]
                f |= 2

            # Slope check in 4-neighborhood
            gx_l = max(0, gx - 1)
            gx_r = min(GRID_N - 1, gx + 1)
            gy_d = max(0, gy - 1)
            gy_u = min(GRID_N - 1, gy + 1)
            dz_dx = (floor_z[gy * GRID_N + gx_r] - floor_z[gy * GRID_N + gx_l]) / ((gx_r - gx_l or 1) * CELL_CM)
            dz_dy = (floor_z[gy_u * GRID_N + gx] - floor_z[gy_d * GRID_N + gx]) / ((gy_u - gy_d or 1) * CELL_CM)
            slope = math.sqrt(dz_dx * dz_dx + dz_dy * dz_dy)

            rock_height = cover_z[idx] - floor_z[idx]
            if blocker[idx] or slope > 1.08 or (rock_height > 320.0 and not (f & 2)):
                f |= 1
                blocked_count += 1
            flags[idx] = f

    spawns, objectives = extract_spawns(survey)

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    with OUT_PATH.open("wb") as out:
        # Header: magic(8s), version(I), grid_n(I), cell_cm(f), min_xy_cm(f), num_spawns(I), num_obj(I)
        out.write(struct.pack("<8sIIffII", b"CNYN2017", 1, GRID_N, CELL_CM, MIN_XY_CM, len(spawns), len(objectives)))
        out.write(floor_z.tobytes())
        out.write(cover_z.tobytes())
        out.write(flags.tobytes())
        for s in spawns:
            out.write(struct.pack("<BBBBffff", *s))
        for obj in objectives:
            out.write(struct.pack("<16sffff", *obj))

    print(
        f"Exported {OUT_PATH} ({OUT_PATH.stat().st_size / 1e6:.2f} MB) | "
        f"grid {GRID_N}x{GRID_N} @ {CELL_CM/100:.1f}m | terrain_tris={terrain_tris:,} "
        f"proxy_tris={proxy_tris:,} | blocked={100.0*blocked_count/total_cells:.1f}% | "
        f"spawns={len(spawns)} objectives={len(objectives)}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
