"""Generate original Switchyard rail and volcanic map studies as authored-map recipes."""

import argparse
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "ArtSource/Canyon"))
from terrain_gltf import TerrainGlb


PALETTE = {
    "Ballast": ((.24, .23, .21), .0, .92, "rocky_terrain", 5),
    "Paving": ((.40, .41, .41), .0, .9, "concrete", 8),
    "Concrete": ((.56, .53, .47), .0, .85, "concrete", 6),
    "Weathered": ((.55, .66, .69), .5, .68, "rusty_metal_sheet", 7),
    "Steel": ((.15, .20, .23), .65, .62, None, 0),
    "Rail": ((.30, .33, .34), .75, .51, None, 0),
    "Roof": ((.23, .28, .29), .55, .69, "rusty_metal_sheet", 7),
    "Signal": ((.82, .38, .09), .25, .52, None, 0),
    "CargoRed": ((.43, .13, .055), .36, .68, "rusty_metal_sheet", 5),
    "CargoBlue": ((.075, .24, .30), .47, .66, "rusty_metal_sheet", 5),
    "Window": ((.07, .18, .21), .55, .25, None, 0),
    "RoadPaint": ((.77, .63, .32), .05, .81, None, 0),
    "Ash": ((.47, .40, .34), .0, .95, "rocky_terrain", 8),
    "LavaRock": ((.29, .25, .23), .0, .93, "rocky_terrain", 7),
    "Scree": ((.50, .42, .33), .0, .95, "rocky_terrain", 9),
    "ServiceRoad": ((.33, .30, .27), .0, .92, "concrete", 7),
}


class Geometry:
    def __init__(self):
        self.parts = {}

    def add(self, slot, vertices, faces, normals, uv):
        self.parts.setdefault(slot, []).append((np.asarray(vertices), np.asarray(faces), np.asarray(normals), np.asarray(uv)))

    def polygon(self, slot, corners):
        points = np.array(corners, dtype=float)
        cross = np.cross(points[1] - points[0], points[2] - points[0])
        normal = cross / np.linalg.norm(cross)
        tangent = points[1] - points[0]
        tangent /= np.linalg.norm(tangent)
        bitangent = np.cross(normal, tangent)
        repeat = PALETTE[slot][-1] or 4
        uv = np.column_stack((points @ tangent, points @ bitangent)) / repeat
        self.add(slot, points, [(0, i, i + 1) for i in range(1, len(points) - 1)],
                 np.tile(normal, (len(points), 1)), uv)

    def box(self, slot, center, size):
        x, y, z = center
        a, b, c = np.array(size) / 2
        p = [(x-a, y-b, z-c), (x+a, y-b, z-c), (x+a, y+b, z-c), (x-a, y+b, z-c),
             (x-a, y-b, z+c), (x+a, y-b, z+c), (x+a, y+b, z+c), (x-a, y+b, z+c)]
        for face in ((0,3,2,1),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)):
            self.polygon(slot, [p[i] for i in face])

    def gabled_roof(self, x, y, z, width, length, rise):
        x0, x1 = x - width / 2, x + width / 2
        y0, y1 = y - length / 2, y + length / 2
        self.polygon("Roof", [(x0,y0,z),(x1,y0,z),(x1,y,z+rise),(x0,y,z+rise)])
        self.polygon("Roof", [(x0,y,z+rise),(x1,y,z+rise),(x1,y1,z),(x0,y1,z)])
        self.polygon("Weathered", [(x0,y0,z),(x0,y,z+rise),(x0,y1,z)])
        self.polygon("Weathered", [(x1,y1,z),(x1,y,z+rise),(x1,y0,z)])


def write_map_mesh(path, geometry, sources):
    slots = list(geometry.parts)
    writer = TerrainGlb([])
    writer.doc["asset"]["generator"] = "Switchyard authored map studies"
    images, textures, image_ids = [], [], {}

    def texture(file):
        if file not in image_ids:
            data = (sources / file).read_bytes()
            writer.binary.extend(bytes(-len(writer.binary) % 4))
            views = writer.doc["bufferViews"]
            images.append({"name": Path(file).stem, "bufferView": len(views), "mimeType": "image/jpeg"})
            views.append({"buffer": 0, "byteLength": len(data), "byteOffset": len(writer.binary)})
            writer.binary.extend(data)
            textures.append({"source": len(images) - 1})
            image_ids[file] = len(textures) - 1
        return {"index": image_ids[file]}

    primitives = []
    for slot in slots:
        color, metal, rough, scan, _ = PALETTE[slot]
        pbr = {"baseColorFactor": [*color, 1.], "metallicFactor": metal, "roughnessFactor": rough}
        material = {"name": slot, "pbrMetallicRoughness": pbr}
        if scan and (sources / f"{scan}_Diffuse.jpg").is_file():
            pbr["baseColorTexture"] = texture(f"{scan}_Diffuse.jpg")
            # Keep the source hue while retaining the map's variation between surface classes.
            pbr["baseColorFactor"] = [min(c * 2.15, 1.) for c in color] + [1.]
            material["normalTexture"] = texture(f"{scan}_nor_gl.jpg")
        writer.doc["materials"].append(material)
        positions, faces, normals, uv = [], [], [], []
        offset = 0
        for pos, tri, nrm, coords in geometry.parts[slot]:
            positions.append(pos[:, [0, 2, 1]])
            faces.append(tri[:, [0, 2, 1]] + offset)
            normals.append(nrm[:, [0, 2, 1]])
            uv.append(coords)
            offset += len(pos)
        attrs = {
            "POSITION": writer.accessor(np.concatenate(positions).astype("<f4"), "VEC3", 5126, 34962, True),
            "NORMAL": writer.accessor(np.concatenate(normals).astype("<f4"), "VEC3", 5126, 34962),
            "TEXCOORD_0": writer.accessor(np.concatenate(uv).astype("<f4"), "VEC2", 5126, 34962),
        }
        indices = writer.accessor(np.concatenate(faces).astype("<u4").ravel(), "SCALAR", 5125, 34963)
        primitives.append({"attributes": attrs, "indices": indices, "material": len(primitives)})
    writer.doc["meshes"].append({"name": path.stem, "primitives": primitives})
    writer.doc["nodes"].append({"name": path.stem, "mesh": 0})
    writer.doc["scenes"][0]["nodes"].append(0)
    if images:
        writer.doc.update(images=images, textures=textures)
    writer.save(path)


def height_grid(x, y, z, layers, slots):
    geom = Geometry()
    xx, yy = np.meshgrid(x, y, indexing="ij")
    vertices = np.column_stack((xx.ravel(), yy.ravel(), z.ravel()))
    dx, dy = np.gradient(z, x, y)
    normals = np.column_stack((-dx.ravel(), -dy.ravel(), np.ones(z.size)))
    normals /= np.linalg.norm(normals, axis=1, keepdims=True)
    iy = len(y)
    a = np.arange(z.size).reshape(z.shape)[:-1, :-1].ravel()
    b, c, d = a + iy, a + iy + 1, a + 1
    triangles = np.concatenate((np.column_stack((a, b, c)), np.column_stack((a, c, d))))
    layers = np.tile(layers.ravel(), 2)
    for index, slot in enumerate(slots):
        keep = triangles[layers == index]
        used, remap = np.unique(keep, return_inverse=True)
        if len(used):
            pos = vertices[used]
            geom.add(slot, pos, remap.reshape(-1, 3), normals[used], pos[:, :2] / PALETTE[slot][-1])
    return geom


def pad(geom, slot, x, y, z, width, depth, height):
    geom.box(slot, (x, y, z + height / 2), (width, depth, height))


def building(cover, trim, x, y, w, d, h):
    pad(cover, "Concrete", x, y, 0, w, d, 4)
    pad(cover, "Weathered", x, y, 4, w - 1, d - 1, h - 4)
    trim.gabled_roof(x, y, h, w + 2, d + 2, 5)
    for i in np.arange(x - w / 2 + 9, x + w / 2 - 2, 12):
        for wall in (y - d / 2 + .35, y + d / 2 - .35):
            pad(trim, "Steel", i, wall, .1, .65, 1.05, h - .25)
            pad(trim, "Window", i + 4.5, wall, h - 8, 6, 1.08, 3.2)
    for wall in (x - w / 2 + .3, x + w / 2 - .3):
        pad(trim, "Steel", wall, y, .1, 1.1, 15, h * .56)
        pad(trim, "Signal", wall, y, h * .56, 1.12, 15, .48)
    for xoff in (-w * .32, w * .32):
        pad(trim, "Roof", x + xoff, y, h + 3, 4.5, 7, 2.7)


def freight(cover, trim, x, y, length, slot, second=False):
    pad(cover, slot, x, y, 0, length, 14, 9)
    for i in np.arange(x - length / 2 + 3, x + length / 2, 3):
        for side in (-1, 1):
            pad(trim, "Steel", i, y + side * 7, .8, .35, .4, 7.6)
    for end in (-1, 1):
        pad(trim, "Signal", x + end * (length / 2 + .03), y, 3, .11, 12, .5)
    if second:
        pad(cover, "CargoBlue" if slot == "CargoRed" else "CargoRed", x - 1, y, 9, length - 4, 13, 8)


def rail_yard():
    x, y = np.linspace(-600, 600, 121), np.linspace(-440, 440, 89)
    z = np.zeros((len(x), len(y)))
    xx, yy = np.meshgrid(x, y, indexing="ij")
    z += np.maximum(abs(xx) - 540, 0) * .20 + np.maximum(abs(yy) - 375, 0) * .23
    xc, yc = np.meshgrid((x[1:] + x[:-1]) / 2, (y[1:] + y[:-1]) / 2, indexing="ij")
    paved = ((abs(yc) > 72) & (abs(yc) < 345) & (abs(xc) < 520)) | ((abs(xc) < 40) & (abs(yc) < 350))
    ground = height_grid(x, y, z, paved.astype(int), ("Ballast", "Paving"))
    cover, trim = Geometry(), Geometry()
    for row in ((-174,-207,175,69,25),(145,-242,146,74,23),(284,168,152,92,30),(-205,177,124,64,21)):
        building(cover, trim, *row)
    for row in ((-305,-42,50,"CargoBlue",False),(-96,43,68,"CargoRed",True),
                (75,-59,63,"CargoRed",True),(226,40,49,"CargoBlue",False),
                (374,-27,95,"Weathered",True),(-330,273,43,"CargoRed",False),
                (-36,-156,44,"CargoBlue",True),(22,218,51,"Weathered",True),(448,234,69,"CargoRed",False),
                (-265,-315,80,"Weathered",False),(208,-336,62,"CargoBlue",True)):
        freight(cover, trim, *row)
    for xg in (-68, 108):
        for yg in (-116, 106):
            pad(cover, "Concrete", xg, yg, 0, 11, 10, 4)
            pad(cover, "Signal", xg, yg, 4, 5.8, 6.4, 30)
            pad(trim, "Steel", xg + 3.5, yg, 8, 1.3, 3.4, 19)
        pad(cover, "Signal", xg, -5, 31, 7.5, 234, 5.1)
        for yg in np.arange(-112, 110, 15):
            pad(trim, "Steel", xg, yg, 34, 9.5, 1.2, 1.2)
    pad(trim, "Steel", -58, -4, 29, 11, 22, 2.5)
    pad(trim, "Steel", -58, -4, 19, .9, .9, 11)
    pad(trim, "Signal", -58, -4, 17, 2.3, 3.5, 2)
    for lane in (-56, -20, 18, 53):
        for delta in (-2.4, 2.4):
            pad(trim, "Rail", 0, lane + delta, .04, 1070, .3, .15)
        for xv in range(-530, 531, 7):
            pad(trim, "Steel", xv, lane, .02, .8, 6, .08)
    for xv in range(-480, 481, 18):
        for lane in (-327, 309, 101):
            pad(trim, "RoadPaint", xv, lane, .04, 9, .33, .025)
    for xv in (-465, -376, 352, 477):
        for side in (-1, 1):
            pad(cover, "Concrete", xv, side * 115, 0, 12, 13, 6.5)
            pad(trim, "Signal", xv, side * 115, 6.5, 12, 13, .22)
    sites = [
        (-452, 2, 0), (452, -8, 180), (135, 101, 180),
        (312, -155, 155), (290, 305, 200), (-28, 278, 200),
    ]
    return (ground, cover, trim), sites, x, y, z


def basin(sources):
    dem = np.asarray(Image.open(sources / "Toutle3DEP.tif"), dtype=float)
    if dem.shape != (261, 261) or not np.isfinite(dem).all() or not 200 < dem.min() < dem.max() < 4000:
        raise ValueError("Expected the 261×261 National Map elevation crop")
    # Raster rows run north-to-south. Local X runs north and Y runs east.
    z = dem[::-1].copy() - 896
    x = y = np.linspace(-650, 650, len(z))
    xx, yy = np.meshgrid(x, y, indexing="ij")
    routes = [
        -258 + 32 * np.sin((x + 300) / 215),
        88 + 88 * np.sin((x + 25) / 352),
        323 + 33 * np.sin(x / 184),
    ]
    road = np.zeros_like(z, dtype=bool)
    for curve in routes:
        d = abs(yy - curve[:, None])
        row_heights = np.array([np.median(z[row, line < 23]) for row, line in enumerate(d)])
        # Smooth glacial channels into traversable service routes at mech scale.
        profile = np.convolve(np.pad(row_heights, (18, 18), mode="edge"), np.ones(37)/37, mode="valid")
        for i in range(1, len(profile)):
            profile[i] = np.clip(profile[i], profile[i-1] - 1.4, profile[i-1] + 1.4)
        weight = np.clip((55 - d) / 38, 0, 1)
        weight = weight**2 * (3 - 2 * weight)
        z += weight * (profile[:, None] - z)
        road |= d <= 12
    pads = [(-443, float(np.interp(-443,x,routes[0])),54), (431, float(np.interp(431,x,routes[1])),56),
            (38, float(np.interp(38,x,routes[1])),54), (246, float(np.interp(246,x,routes[2])),48)]
    for px, py, radius in pads:
        d = np.hypot(xx - px, yy - py)
        weight = np.clip((radius + 24 - d) / 24, 0, 1)
        weight = weight**2 * (3 - 2 * weight)
        z += weight * (np.median(z[d < 15]) - z)
    slope = np.hypot(*np.gradient(z, x, y))
    mix = np.sin(xx / 73) * np.cos(yy / 56) + .32 * np.sin((xx + yy) / 27)
    layers = np.select([road, slope > .42, mix > .12], [3,1,2], default=0)
    ground = height_grid(x, y, z, layers[:-1, :-1], ("Ash", "LavaRock", "Scree", "ServiceRoad"))

    def altitude(east, north):
        return float(np.interp(north, y, [np.interp(east, x, z[:, i]) for i in range(len(y))]))

    cover, trim = Geometry(), Geometry()
    for xh, yh, w, d, h in ((10,76,39,26,11),(60,120,33,22,15),(405,137,35,25,10),
                           (-426,-222,22,17,8),(219,336,24,22,9)):
        at = altitude(xh, yh)
        pad(cover, "Concrete", xh, yh, at - 2.5, w, d, h + 2.5)
        pad(trim, "Weathered", xh, yh, at + h - 1.4, w + 1.8, d + 1.8, 1.9)
        pad(trim, "Window", xh, yh-d*.5-.15, at + h*.52, w*.78, .45, 1.4)
        pad(trim, "Signal", xh, yh+d*.5, at + h*.73, w*.64, .38, .39)
    for xh, yh, height in ((56,144,29),(412,160,18),(219,356,20)):
        at = altitude(xh, yh)
        pad(cover, "Steel", xh, yh, at - 1, 3.2, 3.2, height + 1)
        for angle in (0, 90, 180, 270):
            radians = np.deg2rad(angle)
            pad(trim, "Weathered", xh + 3*np.cos(radians), yh + 3*np.sin(radians), at+height-4, 2.8, 2.8, 4)
        pad(trim, "Signal", xh, yh, at+height, 3,3,.35)
    for xi, route in enumerate(routes):
        for xi_pos in range(-500, 501, 42):
            for sign in (-1, 1):
                yi = float(np.interp(xi_pos, x, route)) + sign * (17 + xi)
                at = altitude(xi_pos, yi)
                pad(trim, "Steel", xi_pos, yi, at - .25, .38, .38, 1.55)
                pad(trim, "Signal", xi_pos, yi, at + 1.3, .56, .56, .32)
    sites = [(pads[0][0],pads[0][1],14),(pads[1][0],pads[1][1],185),(93,121,190),
             (pads[3][0]+32,pads[3][1],205),(-118,-227,175)]
    return (ground, cover, trim), sites, x, y, z


def bake(output, sources, name, builder):
    folder = output / name
    folder.mkdir(parents=True, exist_ok=True)
    chunks, sites, x, y, z = builder()
    mesh_names = ("Terrain", "Structures", "Details")
    for mesh, geom in zip(mesh_names, chunks):
        write_map_mesh(folder / (mesh + ".glb"), geom, sources)
    # Sample spawn height from the same piecewise planar triangles given to Unreal.
    def site(entry):
        u, v, yaw = entry
        i = np.searchsorted(x, u) - 1
        j = np.searchsorted(y, v) - 1
        a = (u - x[i]) / (x[i+1] - x[i])
        b = (v - y[j]) / (y[j+1] - y[j])
        if a >= b:
            h = (1-a)*z[i,j] + (a-b)*z[i+1,j] + b*z[i+1,j+1]
        else:
            h = (1-b)*z[i,j] + (b-a)*z[i,j+1] + a*z[i+1,j+1]
        return {"at_cm": [round(s * 100, 3) for s in (u, v, h)], "yaw_deg": yaw}
    recipe = {
        "version": 1, "name": name, "terrain": "Terrain.glb",
        "pilot": site(sites[0]), "targets": [site(t) for t in sites[1:]],
        "props": [{"name": "Structures", "file": "Structures.glb"},
                  {"name": "Details", "file": "Details.glb", "collision": "visual"}],
    }
    (folder / (name + ".json")).write_text(json.dumps(recipe, indent=2) + "\n")
    print(f"{name}: {x[-1]-x[0]:.0f}×{y[-1]-y[0]:.0f} m, {z.max()-z.min():.1f} m relief, {len(sites)-1} targets")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "Saved/CustomMapStudies")
    args = parser.parse_args()
    sources = args.output / "Sources"
    bake(args.output, sources, "IronWorks", rail_yard)
    bake(args.output, sources, "AshBasin", lambda: basin(sources))


if __name__ == "__main__":
    main()
