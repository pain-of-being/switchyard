"""Turn the saved Dogpatch crop into a Switchyard authored map and a street clearance survey."""

from argparse import ArgumentParser
from collections import defaultdict
import json
from math import atan2, ceil, degrees, isfinite
from pathlib import Path
import sys

import numpy as np
from PIL import Image
import shapely as shp
from shapely.geometry import LineString, Point, box, shape
from shapely.strtree import STRtree

from fetch import OUTPUT, transform

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from Custom.build import Geometry, PALETTE, height_grid, write_map_mesh
from facades import FacadePlan, add_facades, add_street_marks


PALETTE.update({
    "CityGround": ((.39, .36, .31), 0., .98, "concrete", 18),
    "CityStreet": ((.24, .25, .25), 0., .92, "asphalt_03", 5),
    "Bay": ((.05, .15, .19), .23, .32, None, 8),
    "CementWall": ((.49, .45, .395), .0, .91, "concrete", 7),
    "PaintedWall": ((.33, .37, .355), .0, .87, "concrete", 7),
    "BrickWall": ((.42, .30, .25), .0, .94, "red_brick_03", 2.),
    "DockSteel": ((.43, .47, .45), .24, .75, "corrugated_iron_03", 4.),
    "TarRoof": ((.16, .145, .13), .0, .96, None, 8),
    "LightRoof": ((.39, .37, .31), .0, .90, "concrete", 8),
})
SURVEY_STREETS = ("20TH", "22ND", "ILLINOIS", "03RD", "INDIANA", "MINNESOTA", "TENNESSEE")
STATIONS = (
    ("20TH", -122.3875, 37.7603),
    ("20TH", -122.39835, 37.76005),
    ("ILLINOIS", -122.3874, 37.7633),
    ("22ND", -122.3967, 37.7578),
    ("MINNESOTA", -122.3915, 37.75895),
    ("03RD", -122.3889, 37.7566),
)


class Ground:
    def __init__(self, source):
        self.meta = json.loads((source / "Sources.json").read_text())
        self.e0, self.n0 = self.meta["local_origin_en_m"]
        half_e, half_n = self.meta["half_extent_en_m"]
        columns, rows = self.meta["raster_size"]
        self.x = np.linspace(-half_n, half_n, rows)
        self.y = np.linspace(-half_e, half_e, columns)
        self.step = self.meta["sample_spacing_m"]
        self.z = np.asarray(Image.open(source / "Terrain.tif"), dtype=np.float64)[::-1].copy()
        if self.z.shape != (rows, columns) or not np.isfinite(self.z).all() or np.ptp(self.z) > 230:
            raise ValueError("Invalid National Map elevation crop")
        self.bounds = box(self.x[0], self.y[0], self.x[-1], self.y[-1])
        self.to_utm = transform()

    def local(self, lon, lat):
        e, n = self.to_utm.transform(lon, lat)
        return n - self.n0, e - self.e0

    def feature(self, geometry):
        return shp.transform(shape(geometry), self.local, interleaved=False)

    def height(self, coords):
        """Interpolate the baked triangle, including the diagonal's change of plane."""
        coords = np.asarray(coords)
        a = np.clip((coords[..., 0] - self.x[0]) / self.step, 0, len(self.x) - 1)
        b = np.clip((coords[..., 1] - self.y[0]) / self.step, 0, len(self.y) - 1)
        i = np.minimum(a.astype(int), len(self.x) - 2)
        j = np.minimum(b.astype(int), len(self.y) - 2)
        a, b = a - i, b - j
        base, diag = self.z[i, j], self.z[i + 1, j + 1]
        return np.where(a >= b, (1-a)*base + (a-b)*self.z[i+1,j] + b*diag,
                        (1-b)*base + (b-a)*self.z[i,j+1] + a*diag)


def components(geom, kind):
    if geom.geom_type == kind:
        if not geom.is_empty:
            yield geom
    elif hasattr(geom, "geoms"):
        for part in geom.geoms:
            yield from components(part, kind)


def load_vectors(source, ground):
    footprints = []
    for row in json.loads((source / "Buildings.json").read_text()):
        try:
            height = float(row["hgt_median_m"])
        except (ValueError, TypeError, KeyError):
            height = None
        if height is not None and (not isfinite(height) or height <= 0):
            height = None
        boundary = ground.feature(row["shape"])
        # Clean invalid parcel outlines before clipping and retain courtyards in the result.
        outline = shp.make_valid(boundary).intersection(ground.bounds).simplify(.16, preserve_topology=True)
        footprints.extend((p, height) for p in components(outline, "Polygon") if p.area >= 5.0)
    roads = defaultdict(list)
    for row in json.loads((source / "Streets.json").read_text()):
        kind = int(row.get("classcode", 0))
        # Freeway decks are separate structures. The bare-earth survey is below them.
        if kind in (1, 6):
            continue
        road = ground.feature(row["line"]).intersection(ground.bounds)
        roads[row["street"]].extend((p, kind) for p in components(road, "LineString") if p.length >= 5.)
    if not footprints or not all(roads[s] for s in SURVEY_STREETS):
        raise ValueError("Missing Dogpatch features")
    return footprints, roads


def road_samples(line, step):
    count = max(2, int(ceil(line.length / step)))
    distances = np.linspace(0, line.length, count + 1)[1:-1]
    points = shp.line_interpolate_point(line, distances)
    tangents = (shp.get_coordinates(shp.line_interpolate_point(line, distances + .5)) -
                shp.get_coordinates(shp.line_interpolate_point(line, distances - .5)))
    keep = np.linalg.norm(tangents, axis=1) > 1e-6
    return shp.get_coordinates(points)[keep], tangents[keep]


def clearance(roads, tree):
    survey = {}
    for name in SURVEY_STREETS:
        gaps, probes = [], []
        for line, _ in roads[name]:
            for at, tangent in zip(*road_samples(line, 12.)):
                perpendicular = np.array([-tangent[1], tangent[0]]) / np.linalg.norm(tangent)
                sides = []
                for sign in (-1, 1):
                    end = at + sign * perpendicular * 54.
                    sight = LineString([at, end])
                    hits = tree.query(sight, predicate="intersects")
                    if len(hits) == 0:
                        break
                    distance = min(Point(at).distance(sight.intersection(tree.geometries[index])) for index in hits)
                    sides.append(float(distance))
                if len(sides) == 2 and min(sides) > .45:
                    gaps.append(sum(sides))
                    probes.append({"at_ne_m": at.tolist(), "side_ne": perpendicular.tolist(), "side_m": sides})
        if gaps:
            smallest = sorted(range(len(gaps)), key=gaps.__getitem__)[min(len(gaps)-1, len(gaps)//10)]
            survey[name] = {"samples": len(gaps), "p10_m": float(np.percentile(gaps, 10)),
                            "median_m": float(np.median(gaps)), "check": probes[smallest]}
    return survey


def build_structures(ground, footprints, scale, plan):
    mesh, detail = Geometry(), Geometry()
    styles = defaultdict(int)
    approximate = 0
    for index, (polygon, height) in enumerate(footprints):
        outline = shp.orient_polygons(polygon)
        ring = np.asarray(outline.exterior.coords)[:-1]
        samples = ground.height(ring)
        bottom = float(samples.min()) - .7
        if height is None:
            height = 7.0 if polygon.area > 65. else 3.5
            approximate += 1
        top = max(bottom + 2.5, float(np.median(samples)) + min(105., max(2.5, height)))
        style, wall = plan.at(polygon, height)
        if style:
            styles[style] += 1
            add_facades(detail, outline, ground, plan, scale, top, style)
        else:
            wall = ("DockSteel" if polygon.area > 510 else
                    ("CementWall", "PaintedWall", "BrickWall", "CementWall")[index % 4])
        roof = "LightRoof" if polygon.area > 580 or index % 6 == 0 else "TarRoof"
        for contour in [outline.exterior, *outline.interiors]:
            points = np.asarray(contour.coords) * scale
            for (a,b),(c,d) in zip(points, points[1:]):
                mesh.polygon(wall, [(a,b,bottom), (c,d,bottom), (c,d,top), (a,b,top)])
        triangles = shp.constrained_delaunay_triangles(outline)
        for triangle in triangles.geoms:
            corners = [(a*scale,b*scale,top) for a,b in shp.orient_polygons(triangle).exterior.coords[:-1]]
            mesh.polygon(roof, corners)
    if styles["Machine shop"] != 1 or styles["Historic offices"] != 2:
        raise ValueError(f"Historic Pier 70 footprints shifted: {dict(styles)}")
    return mesh, detail, approximate, dict(styles)


def street_geometry(ground, roads, scale):
    mesh = Geometry()
    for lines in roads.values():
        for line, kind in lines:
            count = max(2, int(ceil(line.length / 2.5)))
            p = shp.get_coordinates(shp.line_interpolate_point(line, np.linspace(0, line.length, count+1)))
            tangents = np.gradient(p, axis=0)
            length = np.linalg.norm(tangents, axis=1)
            keep = length > 1e-7
            p, tangents, length = p[keep], tangents[keep], length[keep]
            if len(p) < 2:
                continue
            perpendicular = np.column_stack((-tangents[:, 1], tangents[:, 0])) / length[:, None]
            width = {0: 6., 2: 16., 3: 12., 4: 10., 5: 7.5}.get(kind, 7.5)
            # Surface ribbons only. The DEM underneath is the physical street and sidewalk.
            tracks = np.concatenate((p-perpendicular*width/2, p, p+perpendicular*width/2))
            z = ground.height(tracks) + .12
            edges = np.arange(len(p)-1)
            offset = len(p)
            faces = np.concatenate([
                np.column_stack((edges, edges+1, edges+offset+1)),
                np.column_stack((edges, edges+offset+1, edges+offset)),
                np.column_stack((edges+offset, edges+offset+1, edges+2*offset+1)),
                np.column_stack((edges+offset, edges+2*offset+1, edges+2*offset)),
            ])
            geo = np.column_stack((tracks*scale,z))
            mesh.add("CityStreet", geo, faces, np.tile((0.,0.,1.), (len(geo),1)),
                     geo[:,:2] / PALETTE["CityStreet"][-1])
    x_max, y_max = ground.x[-1]*scale, ground.y[-1]*scale
    # The bay surface sits over the low elevations east of the historic waterfront.
    mesh.polygon("Bay", [(-x_max,430.*scale,.65),(x_max,430.*scale,.65),
                         (x_max,y_max,.65),(-x_max,y_max,.65)])
    return mesh


def station_locations(ground, roads, tree):
    sites = []
    for label, lon, lat in STATIONS:
        ideal = np.array(ground.local(lon, lat))
        candidates = []
        for line, kind in roads[label]:
            if kind in (1, 6):
                continue
            for at, tangent in zip(*road_samples(line,5.)):
                origin = Point(at)
                neighbors = tree.query(origin.buffer(7.), predicate="intersects")
                if len(neighbors):
                    continue
                dz = ground.height([at+[3.,0.],at-[3.,0.],at+[0.,3.],at-[0.,3.]])
                if np.ptp(dz) > 2.5:
                    continue
                distance = np.linalg.norm(at - ideal)
                candidates.append((distance, at, tangent))
        if not candidates:
            raise ValueError(f"No clear landing on {label}")
        _, at, tangent = min(candidates,key=lambda entry: entry[0])
        heading = np.array([0.,-1.]) if not sites else sites[0][1] - at
        if np.dot(tangent, heading) < 0:
            tangent = -tangent
        sites.append((label, at, degrees(atan2(tangent[1], tangent[0]))))
    return sites


def output_map(out, source, scale):
    ground = Ground(source)
    footprints, roads = load_vectors(source, ground)
    tree = STRtree([p for p, _ in footprints])
    metrics = clearance(roads, tree)
    sites = station_locations(ground, roads, tree)
    out.mkdir(parents=True, exist_ok=True)
    def sit(value):
        _, point, yaw = value
        return {"at_cm": [round(float(x)*100,2) for x in (*tuple(point*scale),ground.height(point))], "yaw_deg": round(yaw,3)}
    recipe = {"version": 1,"name":"Pier70","terrain":"Ground.glb",
              "pilot":sit(sites[0]), "targets":[sit(site) for site in sites[1:]],
              "props":[{"name":"Buildings","file":"Buildings.glb"},
                       {"name":"Streets","file":"Streets.glb","collision":"visual"},
                       {"name":"Facades","file":"Facades.glb","collision":"visual"}]}
    (out / "Pier70.json").write_text(json.dumps(recipe,indent=2)+"\n")
    results = {"horizontal_scale":scale, "vertical_scale":1.0, "source_buildings":len(footprints),
               "street_segments":sum(len(v) for v in roads.values()), "street_clearance_native":metrics,
               "stations":[{"street":s[0],"native_ne_m":s[1].tolist(),**sit(s)} for s in sites]}
    print("Lateral clearance in metres between mapped structures:")
    for name, row in metrics.items():
        print(f"{name:10} {row['samples']:3}: 10th percentile {row['p10_m']:5.1f} → {row['p10_m']*scale:5.1f}; median {row['median_m']:5.1f} → {row['median_m']*scale:5.1f}")
    for entry in results["stations"]:
        print(entry["street"], entry["at_cm"], entry["yaw_deg"])
    surfaces = np.zeros((len(ground.x)-1,len(ground.y)-1), dtype=int)
    mesh = height_grid(ground.x*scale,ground.y*scale,ground.z,surfaces,("CityGround",))
    build_mesh, facades, approx, styles = build_structures(ground, footprints, scale, FacadePlan(ground, roads))
    add_street_marks(facades, ground, roads, scale)
    results["building_heights_estimated"] = approx
    results["facade_styles"] = styles
    (out / "Survey.json").write_text(json.dumps(results,indent=2)+"\n")
    for name, chunks in (("Ground", mesh), ("Buildings", build_mesh),
                         ("Streets", street_geometry(ground, roads, scale)), ("Facades", facades)):
        write_map_mesh(out / (name + ".glb"), chunks, source)
    print(f"Map has {len(footprints)} shells, {approx} fallback heights, horizontal ×{scale:g}, vertical ×1.")
    print("Street art:", styles)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, default=OUTPUT)
    parser.add_argument("--scale", type=float, default=1.18, help="Horizontal scale. Terrain and building heights stay native.")
    args = parser.parse_args()
    if not .65 <= args.scale <= 1.8:
        parser.error("Choose a horizontal scale between 0.65 and 1.8.")
    output_map(args.base / "Prepared", args.base / "Sources", args.scale)
