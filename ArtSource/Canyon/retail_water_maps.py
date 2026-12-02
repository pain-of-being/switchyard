"""Bake the October Canyon water/oil textures from the converted client data. Water only; reads Saved/ClassicCanyon2017/Ground, writes Saved/ClassicCanyon2017/Water.

    uv run --offline --python 3.11 --with numpy --with scipy --with pillow python -I -B ArtSource/Canyon/retail_water_maps.py [--client <October 2017 Game folder>] [--only shore|sky|normal]
  (about 3 minutes; env WATER_ROOT / WATER_GROUND relocate the checkout / the Ground input folder for isolated runs)

  T_RetailWaterShore.png   RGBA8 over the surveyed water area, 2 m per pixel, north-up like the level's X/Y:
                           R depth of water over the terrain (0..4 m), G distance to the shoreline inside the water (0..48 m), B 255 where a water surface lies, A 255
                           (the shoreline itself is the geometry's; this only lets the shader tint, foam and calm the water by depth and distance)
  T_RetailWaterNormal.png  512 px seamless wind-chop normal map (RGB tangent = world axes, A = height)
  T_RetailWaterSky*.png    the three environment probes the client's water shader reflected, as 512 x 256 latitude/longitude images (Z up)
  Water.json               the shore map's frame and the sources' sha256
"""
import argparse
import hashlib
import json
import os
import struct
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

HERE = Path(__file__).resolve().parent
ROOT = Path(os.environ.get("WATER_ROOT", HERE.parents[1]))
GROUND = Path(os.environ.get("WATER_GROUND", ROOT / "Saved" / "ClassicCanyon2017" / "Ground"))
OUT = ROOT / "Saved" / "ClassicCanyon2017" / "Water"
RES = 2.0                      # metres per shore pixel
X0, X1, Z0, Z1 = -1504.0, 1484.0, -1224.0, 696.0   # glTF metres covering every water patch with a margin
DEPTH_MAX, SHORE_MAX = 4.0, 48.0


def read_glb(path):
    b = Path(path).read_bytes()
    length, kind = struct.unpack_from("<I4s", b, 12)
    doc = json.loads(b[20:20 + length])
    bin_off = 20 + length + 8
    out = []
    for mesh in doc["meshes"]:
        for prim in mesh["primitives"]:
            def acc(i):
                a = doc["accessors"][i]; v = doc["bufferViews"][a["bufferView"]]
                comp = {5126: "<f4", 5125: "<u4", 5123: "<u2", 5121: "u1"}[a["componentType"]]
                n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
                off = bin_off + v.get("byteOffset", 0) + a.get("byteOffset", 0)
                return np.frombuffer(b, comp, a["count"] * n, off).reshape(a["count"], n)
            out.append((acc(prim["attributes"]["POSITION"]), acc(prim["indices"]).reshape(-1, 3).astype(np.int64), prim.get("material", 0)))
    return doc, out


def raster(pos, tris, shape):
    """Rasterise triangles (glTF x, y up, z) onto a north-up (row = z) grid of pixel centres; returns heights (nan where uncovered)."""
    ny, nx = shape
    grid = np.full(shape, np.nan, np.float32)
    tri = pos[tris]
    px = (tri[:, :, 0] - X0) / RES - .5
    pz = (tri[:, :, 2] - Z0) / RES - .5
    i0 = np.floor(px.min(1)).astype(int); i1 = np.ceil(px.max(1)).astype(int)
    j0 = np.floor(pz.min(1)).astype(int); j1 = np.ceil(pz.max(1)).astype(int)
    keep = (i1 >= 0) & (i0 < nx) & (j1 >= 0) & (j0 < ny)
    idx = np.nonzero(keep)[0]
    size = np.maximum(i1[idx] - i0[idx], j1[idx] - j0[idx]) + 1
    for lo, hi in ((1, 3), (3, 6), (6, 12), (12, 24), (24, 64), (64, np.inf)):
        sel = idx[(size >= lo) & (size < hi)]
        if len(sel) == 0: continue
        w = int(size[(size >= lo) & (size < hi)].max())
        for s in range(0, len(sel), max(1, 4_000_000 // (w * w))):
            t = sel[s:s + max(1, 4_000_000 // (w * w))]
            ii = i0[t, None, None] + np.arange(w)[None, None, :] + np.zeros((1, w, 1), int)
            jj = j0[t, None, None] + np.arange(w)[None, :, None] + np.zeros((1, 1, w), int)
            x, z = (ii + .5) * RES + X0, (jj + .5) * RES + Z0
            ax, az = px[t, 0] * RES + X0 + .5 * RES, pz[t, 0] * RES + Z0 + .5 * RES
            bx, bz = px[t, 1] * RES + X0 + .5 * RES, pz[t, 1] * RES + Z0 + .5 * RES
            cx, cz = px[t, 2] * RES + X0 + .5 * RES, pz[t, 2] * RES + Z0 + .5 * RES
            den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz)
            den = np.where(np.abs(den) < 1e-9, 1e-9, den)[:, None, None]
            l0 = ((bz - cz)[:, None, None] * (x - cx[:, None, None]) + (cx - bx)[:, None, None] * (z - cz[:, None, None])) / den
            l1 = ((cz - az)[:, None, None] * (x - cx[:, None, None]) + (ax - cx)[:, None, None] * (z - cz[:, None, None])) / den
            l2 = 1 - l0 - l1
            inside = (l0 >= -1e-6) & (l1 >= -1e-6) & (l2 >= -1e-6) & (ii >= 0) & (ii < nx) & (jj >= 0) & (jj < ny)
            h = l0 * tri[t, 0, 1][:, None, None] + l1 * tri[t, 1, 1][:, None, None] + l2 * tri[t, 2, 1][:, None, None]
            np.fmax.at(grid, (jj[inside], ii[inside]), h[inside])
    return grid


def shore_map():
    nx, ny = int(round((X1 - X0) / RES)), int(round((Z1 - Z0) / RES))
    shape = (ny, nx)
    terrain = np.full(shape, np.nan, np.float32)
    sources = {}
    for path in sorted(GROUND.glob("Terrain*.glb")):
        _, prims = read_glb(path)
        sources[Path(path).name] = hashlib.sha256(Path(path).read_bytes()).hexdigest()
        for pos, tris, _ in prims:
            t = raster(pos, tris, shape)
            terrain = np.fmax(terrain, t)
        print("terrain", Path(path).name, flush=True)
    doc, prims = read_glb(GROUND / "SurfaceWater.glb")
    sources["SurfaceWater.glb"] = hashlib.sha256((GROUND / "SurfaceWater.glb").read_bytes()).hexdigest()
    level = np.full(shape, np.nan, np.float32)
    for pos, tris, mat in prims:
        level = np.fmax(level, raster(pos, tris, shape))
    # terrain holes (unrasterised cracks) take the nearest known height
    hole = np.isnan(terrain)
    if hole.any():
        near = ndimage.distance_transform_edt(hole, return_distances=False, return_indices=True)
        terrain = terrain[tuple(near)]
    surface = ~np.isnan(level)
    depth = np.where(surface, level - terrain, 0.0)
    wet = surface & (depth > 0.0)
    dist = ndimage.distance_transform_edt(wet) * RES
    rgba = np.zeros((ny, nx, 4), np.uint8)
    rgba[:, :, 0] = np.clip(depth / DEPTH_MAX * 255 + .5, 0, 255).astype(np.uint8) * wet
    rgba[:, :, 1] = np.clip(dist / SHORE_MAX * 255 + .5, 0, 255).astype(np.uint8) * wet
    rgba[:, :, 2] = np.where(surface, 255, 0)
    rgba[:, :, 3] = 255
    OUT.mkdir(parents=True, exist_ok=True)
    Image.fromarray(rgba, "RGBA").save(OUT / "T_RetailWaterShore.png", optimize=True)
    stats = {"wet_pixels": int(wet.sum()), "surface_pixels": int(surface.sum()), "mean_depth_m": float(depth[wet].mean()), "p95_depth_m": float(np.percentile(depth[wet], 95)), "mean_shore_m": float(dist[wet].mean())}
    print("shore map", rgba.shape, stats, flush=True)
    return {"origin_gltf_m": [X0, Z0], "size_px": [nx, ny], "metres_per_pixel": RES, "depth_max_m": DEPTH_MAX, "shore_max_m": SHORE_MAX, "uv": "u=(X_cm/100-x0)/(nx*res), v=(Y_cm/100-z0)/(ny*res)", "stats": stats, "sources_sha256": sources}


def normal_map(size=512, seed=7, slope=0.30):
    rng = np.random.default_rng(seed)
    k = np.fft.fftfreq(size) * size
    kx, ky = np.meshgrid(k, k)
    kk = np.hypot(kx, ky)
    amp = np.where(kk > 1.5, np.maximum(kk, 1.0) ** -1.55, 0.0) * np.exp(-(kk / 150.0) ** 2)
    phase = rng.uniform(0, 2 * np.pi, (size, size))
    spec = amp * np.exp(1j * phase)
    h = np.fft.ifft2(spec).real
    gy, gx = np.gradient(h)
    gx, gy = gx * size / (2 * np.pi), gy * size / (2 * np.pi)
    scale = slope / np.sqrt(np.mean(gx ** 2 + gy ** 2) / 2)
    nx, ny = -gx * scale, -gy * scale
    n = np.stack([nx, ny, np.ones_like(nx)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    height = (h - h.min()) / (np.ptp(h) + 1e-12)
    rgba = np.zeros((size, size, 4), np.uint8)
    rgba[:, :, :3] = np.clip((n * .5 + .5) * 255 + .5, 0, 255).astype(np.uint8)
    rgba[:, :, 3] = np.clip(height * 255 + .5, 0, 255).astype(np.uint8)
    OUT.mkdir(parents=True, exist_ok=True)
    Image.fromarray(rgba, "RGBA").save(OUT / "T_RetailWaterNormal.png", optimize=True)
    print("normal map", size, "rms slope %.3f" % slope, flush=True)
    return {"seed": seed, "rms_slope": slope, "size": size}


# The client's probes: 128 px BGRA cube faces in the file order +X -X +Y -Y +Z -Z of the level's own axes (Z up), seven mips.
PROBES = {"River": "Textures/cubemaps/canyonnetwork/cn_environmentprobe_river_cm.dds", "Lake": "Textures/cubemaps/canyonnetwork/cn_environmentprobe_lake_cm.dds",
          "Oil": "Textures/cubemaps/forestcolony/environmentprobe_sideenterance_cm.dds"}


def cube_faces(data, size=128, mips=7):
    per = sum(max(1, size >> m) ** 2 * 4 for m in range(mips))
    faces = []
    for f in range(6):
        px = np.frombuffer(data, np.uint8, size * size * 4, 128 + f * per).reshape(size, size, 4)
        faces.append(px[:, :, [2, 1, 0]].astype(np.float32) / 255.0)
    return faces


TANGENTS = {0: (1, 2), 1: (1, 2), 2: (0, 2), 3: (0, 2), 4: (0, 1), 5: (0, 1)}     # face index -> the two axes its (u, v) start from
# The eight ways a face image can sit on its cube face: a rotation by 0..3 quarter turns, optionally mirrored.
VARIANTS = [(0, False), (1, False), (2, False), (3, False), (0, True), (1, True), (2, True), (3, True)]


def face_uv(f, d, variant):
    s, t = TANGENTS[f]
    u, v = d[:, s], d[:, t]
    rot, mirror = VARIANTS[variant]
    if mirror: u = -u
    for _ in range(rot): u, v = -v, u
    return u, v


def lookup(face, f, d, variant):
    u, v = face_uv(f, d, variant)
    size = face.shape[0]
    x = np.clip((u * .5 + .5) * size - .5, 0, size - 1.001); y = np.clip((v * .5 + .5) * size - .5, 0, size - 1.001)
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int); fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    return face[y0, x0] * (1 - fx) * (1 - fy) + face[y0, x0 + 1] * fx * (1 - fy) + face[y0 + 1, x0] * (1 - fx) * fy + face[y0 + 1, x0 + 1] * fx * fy


def edge_points(fa, fb, n=64, inset=0.03):
    """Directions on the two cube faces fa and fb along the edge they share, nudged inward on each face."""
    aa, ab = fa // 2, fb // 2
    sa, sb = (1 if fa % 2 == 0 else -1), (1 if fb % 2 == 0 else -1)
    free = ({0, 1, 2} - {aa, ab}).pop()
    t = np.linspace(-0.97, 0.97, n)
    pa = np.zeros((n, 3)); pb = np.zeros((n, 3))
    for p, (own, other, so, sother) in ((pa, (aa, ab, sa, sb)), (pb, (ab, aa, sb, sa))):
        p[:, own] = so
        p[:, other] = sother * (1 - inset)
        p[:, free] = t
    return pa, pb


def solve_orientation(faces):
    adjacent = [(a, b) for a in range(6) for b in range(a + 1, 6) if a // 2 != b // 2]
    cache = {}
    def cost(fa, va, fb, vb):
        key = (fa, va, fb, vb)
        if key not in cache:
            pa, pb = edge_points(fa, fb)
            cache[key] = float(np.mean(np.abs(lookup(faces[fa], fa, pa, va) - lookup(faces[fb], fb, pb, vb))))
        return cache[key]
    order = [2, 0, 3, 1, 4, 5]
    choice = {2: 0}
    for f in order[1:]:
        placed = [g for g in choice if (min(f, g), max(f, g)) in adjacent]
        choice[f] = min(range(8), key=lambda v: sum(cost(f, v, g, choice[g]) for g in placed))
    for _ in range(4):                                   # coordinate descent on the whole ring of 12 seams
        for f in order:
            nbr = [g for g in range(6) if g // 2 != f // 2]
            choice[f] = min(range(8), key=lambda v: sum(cost(f, v, g, choice[g]) for g in nbr))
    total = sum(cost(a, choice[a], b, choice[b]) for a, b in adjacent) / len(adjacent)
    return [choice[f] for f in range(6)], total


def latlong(faces, variants, width=512, height=256):
    lon = (np.arange(width) + .5) / width * 2 * np.pi - np.pi
    lat = np.pi / 2 - (np.arange(height) + .5) / height * np.pi
    lo, la = np.meshgrid(lon, lat)
    d = np.stack([np.cos(la) * np.cos(lo), np.cos(la) * np.sin(lo), np.sin(la)], -1).reshape(-1, 3)
    ax = np.abs(d)
    major = np.argmax(ax, -1)
    sign = np.take_along_axis(d, major[:, None], -1)[:, 0] >= 0
    face = major * 2 + (~sign)
    out = np.zeros((width * height, 3), np.float32)
    for f in range(6):
        sel = face == f
        if sel.any():
            out[sel] = lookup(faces[f], f, d[sel] / ax[sel][np.arange(sel.sum()), f // 2][:, None], variants[f])
    return out.reshape(height, width, 3)


def sky_maps(client):
    OUT.mkdir(parents=True, exist_ok=True)
    info = {}
    with zipfile.ZipFile(Path(client) / "Textures.pak") as archive:
        probes = {name: archive.read(path) for name, path in PROBES.items()}
    for name, data in probes.items():
        path = PROBES[name]
        faces = cube_faces(data)
        variants, seam = solve_orientation(faces)
        img = latlong(faces, variants)
        Image.fromarray(np.clip(img * 255 + .5, 0, 255).astype(np.uint8)).save(OUT / f"T_RetailWaterSky{name}.png", optimize=True)
        info[name] = {"source": path, "sha256": hashlib.sha256(data).hexdigest(), "face_variants": variants, "mean_seam_error": round(seam, 4)}
        print("sky", name, variants, "seam error %.4f" % seam, flush=True)
    return info


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--client", type=Path, help="Preserved October 2017 Game directory")
    parser.add_argument("--only", choices=("shore", "sky", "normal"))
    args = parser.parse_args()
    if args.only in (None, "sky") and args.client is None:
        parser.error("--client is required to read the three October reflection probes")
    meta = {}
    if args.only in (None, "normal"): meta["normal"] = normal_map()
    if args.only in (None, "sky"): meta["sky"] = sky_maps(args.client)
    if args.only in (None, "shore"): meta["shore"] = shore_map()
    path = OUT / "Water.json"
    old = json.loads(path.read_text()) if path.exists() else {}
    old.update(meta)
    path.write_text(json.dumps(old, indent=1) + "\n")


if __name__ == "__main__":
    main()
