"""Street-facing render details for Pier 70 and the Dogpatch approach."""

from math import cos, pi, sin

import numpy as np
import shapely as shp
from shapely.geometry import LineString, Point
from shapely.ops import nearest_points, split

from Custom.build import PALETTE


PALETTE.update({
    "ShopBrick": ((.56, .37, .29), 0., .89, "red_brick_03", 1.8),
    "ShipyardMetal": ((.52, .59, .57), .20, .78, "corrugated_iron_03", 2.4),
    "AdminPlaster": ((.59, .56, .48), 0., .88, "painted_plaster_wall", 2.),
    "ClapboardCream": ((.53, .47, .36), 0., .85, "weathered_plank_siding", 2.),
    "ClapboardBlue": ((.31, .45, .53), 0., .85, "weathered_plank_siding", 2.),
    "ClapboardGreen": ((.42, .50, .38), 0., .85, "weathered_plank_siding", 2.),
    "ClapboardRose": ((.55, .36, .31), 0., .85, "weathered_plank_siding", 2.),
    "RoofIron": ((.31, .35, .32), .2, .78, "corrugated_iron_03", 3.),
    "FacadeLimestone": ((.63, .58, .48), 0., .86, "concrete", 2.),
    "FacadeWoodTrim": ((.77, .73, .62), 0., .81, None, 0),
    "FacadeSash": ((.17, .20, .19), .15, .69, None, 0),
    "FacadeGlass": ((.040, .077, .087), .26, .29, None, 0),
    "LoadingDoor": ((.24, .29, .27), .25, .82, "corrugated_iron_03", 2.),
    "ShopBrickArch": ((.40, .22, .15), 0., .85, "red_brick_03", 1.8),
    "CityStripe": ((.49, .31, .086), 0., .84, None, 0),
})

CLAPBOARD = ("ClapboardCream", "ClapboardBlue", "ClapboardGreen", "ClapboardRose")


class FacadePlan:
    def __init__(self, ground, roads):
        # Historic 20th Street buildings 113/114, 101/102 and 104, in the DataSF footprint crop.
        self.shop = Point(ground.local(-122.3856168, 37.7604064))
        self.admin = [Point(ground.local(lon, lat)) for lon, lat in
                      ((-122.38722, 37.76083), (-122.38602, 37.76083))]
        self.residential_streets = shp.union_all([
            street for key in ("MINNESOTA", "TENNESSEE", "22ND") for street, _ in roads[key]
        ])

    def at(self, polygon, height):
        if polygon.covers(self.shop):
            return "Machine shop", "ShopBrick"
        if any(polygon.covers(point) for point in self.admin):
            return "Historic offices", "AdminPlaster"
        north, east = polygon.centroid.coords[0]
        if -115 < north < 147 and 455 < east < 785 and polygon.area > 400:
            return "Shipyard sheds", "ShipyardMetal"
        if (-310 < north < 35 and 168 < east < 362 and 42 < polygon.area < 275
                and 4.8 < height < 13.5 and polygon.distance(self.residential_streets) < 17.):
            color = (round(north * 19.) + round(east * 31.)) % len(CLAPBOARD)
            return "Dogpatch houses", CLAPBOARD[color]
        return None, None

    def is_residential_front(self, a, b, scale):
        midpoint = Point((a + b) / (2. * scale))
        _, street = nearest_points(midpoint, self.residential_streets)
        toward_street = np.asarray(street.coords[0]) - np.asarray(midpoint.coords[0])
        edge = b - a
        outward = np.array((edge[1], -edge[0])) / np.linalg.norm(edge)
        return np.dot(toward_street, outward) > .50 * np.linalg.norm(toward_street)


class Elevation:
    def __init__(self, mesh, a, b):
        self.mesh = mesh
        self.a = a
        self.width = np.linalg.norm(b - a)
        self.tangent = (b - a) / self.width
        self.normal = np.array((self.tangent[1], -self.tangent[0]))

    def surface(self, material, outline, offset):
        points = [(*tuple(self.a + self.tangent * u + self.normal * offset), z) for u, z in outline]
        self.mesh.polygon(material, points)

    def rect(self, material, left, right, base, top, offset):
        self.surface(material, ((left, base), (right, base), (right, top), (left, top)), offset)

    def arch(self, material, center, width, base, spring, offset):
        r = width / 2.
        outline = [(center - r, base), (center + r, base)]
        outline += [(center + r * cos(angle), spring + r * sin(angle))
                    for angle in np.linspace(0., pi, 11)]
        self.surface(material, outline, offset)


def industrial_windows(wall, ground, top, style):
    masonry = style == "Machine shop"
    bay_width = 5.0 if masonry else 3.55
    frame = "ShopBrickArch" if masonry else "FacadeLimestone"
    count = max(1, int(wall.width / bay_width))
    spacing = wall.width / count
    width = min(2.95 if masonry else 1.62, spacing * .65)
    for i in range(count):
        center = (i + .5) * spacing
        sill = ground(center) + (2.35 if masonry else 1.55)
        spring = min(sill + (4.6 if masonry else 2.75), top - width / 2. - 1.)
        if spring < sill + .5:
            continue
        wall.arch(frame, center, width + .36, sill - .18, spring, .075)
        wall.arch("FacadeGlass", center, width, sill, spring, .10)
        wall.rect("FacadeLimestone", center-width/2.-.28, center+width/2.+.28, sill-.23, sill, .16)
        for column in (-1, 0, 1):
            pos = center + width * column / 4.
            wall.rect("FacadeSash", pos-.05, pos+.05, sill, spring + width * .32, .125)
        for division in (.42, .78, 1.0):
            z = sill + (spring - sill) * division
            wall.rect("FacadeSash", center-width/2., center+width/2., z-.06, z+.06, .125)
        if not masonry and spring + 3.3 < top:
            wall.rect(frame, center-width/2.-.15, center+width/2.+.15, spring+1.55, spring+3.25, .075)
            wall.rect("FacadeGlass", center-width/2., center+width/2., spring+1.70, spring+3.1, .10)
            wall.rect("FacadeSash", center-.045, center+.045, spring+1.70, spring+3.1, .125)
    wall.rect(frame, .05, wall.width-.05, top-.57, top-.17, .14)


def loading_bays(wall, ground, top):
    count = max(1, int(wall.width / 12.))
    spacing = wall.width / count
    door = min(4.2, spacing * .57)
    for i in range(count):
        center = (i + .5) * spacing
        floor = ground(center)
        lintel = min(top - 2., floor + 4.7)
        if lintel < floor + 1.8:
            continue
        wall.rect("FacadeSash", center-door/2.-.22, center+door/2.+.22, floor, lintel+.25, .08)
        wall.rect("LoadingDoor", center-door/2., center+door/2., floor, lintel, .11)
        g = lintel + 1.15
        if g + 1.1 < top:
            wall.rect("FacadeGlass", center-door/2., center+door/2., g, g+1.05, .09)
            for bar in (-1, 0, 1):
                u = center + bar * door / 4.
                wall.rect("FacadeSash", u-.045, u+.045, g, g+1.05, .125)


def house_windows(wall, ground, top):
    count = max(1, int(round(wall.width / 3.)))
    spacing = wall.width / count
    for i in range(count):
        center = (i + .5) * spacing
        base = ground(center)
        span = min(1.28, spacing * .52)
        levels = np.arange(base + 1.35, top - 2., 2.75)
        # A shallow projecting bay on one window stack reads above parked-car height.
        projecting = i == 0 and count >= 2 and len(levels) > 1
        depth = .34 if projecting else .09
        if projecting:
            left, right = center - span/2. - .26, center + span/2. + .26
            bottom, cap = levels[0] - .55, levels[-1] + 1.85
            origin = wall.a + wall.tangent * center + wall.normal * depth / 2.
            a = origin + wall.tangent * (left - center)
            b = origin + wall.tangent * (right - center)
            # Sides and cap join the wall and front fascia.
            rear_l, rear_r = a - wall.normal * depth / 2., b - wall.normal * depth / 2.
            front_l, front_r = a + wall.normal * depth / 2., b + wall.normal * depth / 2.
            for corners in (
                [(*rear_l, bottom), (*front_l, bottom), (*front_l, cap), (*rear_l, cap)],
                [(*front_r, bottom), (*rear_r, bottom), (*rear_r, cap), (*front_r, cap)],
                [(*front_l, cap), (*front_r, cap), (*rear_r, cap), (*rear_l, cap)],
                [(*rear_l, bottom), (*rear_r, bottom), (*front_r, bottom), (*front_l, bottom)],
            ):
                wall.mesh.polygon("FacadeWoodTrim", corners)
            wall.rect("FacadeWoodTrim", left, right, bottom, cap, depth)
        for z in levels:
            wall.rect("FacadeWoodTrim", center-span/2.-.20, center+span/2.+.20, z-.11, z+1.74, depth+.01)
            wall.rect("FacadeGlass", center-span/2., center+span/2., z, z+1.57, depth+.03)
            wall.rect("FacadeWoodTrim", center-.037, center+.037, z, z+1.57, depth+.07)
            wall.rect("FacadeWoodTrim", center-span/2., center+span/2., z+.75, z+.81, depth+.07)
            wall.rect("FacadeWoodTrim", center-span/2.-.26, center+span/2.+.26, z-.17, z-.07, depth+.14)
    wall.rect("FacadeWoodTrim", .03, wall.width-.03, top-.53, top-.27, .19)
    for u in (.16, wall.width-.16):
        wall.rect("FacadeWoodTrim", u-.085, u+.085, ground(u), top-.22, .095)


def shop_roof(mesh, outline, top, scale):
    rectangle = np.asarray(outline.minimum_rotated_rectangle.exterior.coords)[:4]
    edges = np.roll(rectangle, -1, axis=0) - rectangle
    axis = edges[np.argmax(np.linalg.norm(edges, axis=1))]
    axis /= np.linalg.norm(axis)
    cross = np.array((-axis[1], axis[0]))
    center = rectangle.mean(axis=0)
    radius = abs(np.dot(rectangle[0] - center, cross))
    rise = min(4.2, radius * .17)
    cuts = split(outline, LineString([center - axis * 500., center + axis * 500.]))

    def peak(point):
        return top + .035 + rise * np.clip(1. - abs(np.dot(point - center, cross)) / radius, 0., 1.)

    for panel in cuts.geoms:
        for tri in shp.constrained_delaunay_triangles(panel).geoms:
            corners = [(*tuple(point * scale), peak(point)) for point in
                       np.asarray(shp.orient_polygons(tri).exterior.coords)[:-1]]
            mesh.polygon("RoofIron", corners)
        for ring in (shp.orient_polygons(panel).exterior, *panel.interiors):
            points = np.asarray(ring.coords)
            for a, b in zip(points, points[1:]):
                if abs(np.dot((a + b) / 2. - center, cross)) < .001:
                    continue
                mesh.polygon("ShopBrick", [(*tuple(a*scale), top), (*tuple(b*scale), top),
                                            (*tuple(b*scale), peak(b)), (*tuple(a*scale), peak(a))])


def add_facades(mesh, outline, ground, plan, scale, top, style):
    points = np.asarray(outline.exterior.coords) * scale
    for a, b in zip(points, points[1:]):
        minimum = 3.1 if style == "Dogpatch houses" else 5.2
        if np.linalg.norm(b - a) < minimum:
            continue
        if style == "Dogpatch houses" and not plan.is_residential_front(a, b, scale):
            continue
        wall = Elevation(mesh, a, b)
        floor = lambda u: float(ground.height((a + wall.tangent * u) / scale))
        if style == "Dogpatch houses":
            house_windows(wall, floor, top)
        elif style == "Shipyard sheds":
            loading_bays(wall, floor, top)
        else:
            industrial_windows(wall, floor, top, style)
    if style == "Machine shop":
        shop_roof(mesh, outline, top, scale)


def add_street_marks(mesh, ground, roads, scale):
    for street in ("20TH", "22ND"):
        for line, kind in roads[street]:
            if kind == 0 or line.length < 30.:
                continue
            # Leave intersections open at either end of the street segment.
            for distance in np.arange(14., line.length - 13., 11.):
                at = np.asarray(line.interpolate(distance).coords[0])
                if not (-305. < at[0] < 55. and 174. < at[1] < 725.):
                    continue
                direction = np.asarray(line.interpolate(distance + .8).coords[0]) - at
                direction /= np.linalg.norm(direction)
                across = np.array((-direction[1], direction[0]))
                corners = [at + u * direction + v * across for u, v in
                           ((-1.65, -.065), (1.65, -.065), (1.65, .065), (-1.65, .065))]
                mesh.polygon("CityStripe", [(*tuple(point * scale), float(ground.height(point)) + .16)
                                            for point in corners])
