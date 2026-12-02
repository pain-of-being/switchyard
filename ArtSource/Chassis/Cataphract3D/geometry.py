"""Polygonal casting, articulated bearing and recessed-aperture builders, in metres."""
from dataclasses import dataclass, field
import math

import numpy as np


# Display swatches are sRGB. The glTF and native material share the same linear conversion.
FINISH = {
    "Primer": ("536a70", .35, .61),
    "Crown": ("728487", .35, .54),
    "ShadowPlate": ("34484c", .47, .58),
    "Graphite": ("252c30", .61, .58),
    "Gasket": ("171d1f", .08, .82),
    "Steel": ("858d88", .83, .37),
    "Glazing": ("986238", .27, .17),
    "Lens": ("488489", .51, .24),
    "Ceramic": ("b1b5a7", .10, .54),
    "Replacement": ("958269", .28, .68),
    "UnitStripe": ("b7623e", .19, .67),
}


def linear(hexrgb):
    srgb = np.array([int(hexrgb[i:i + 2], 16) for i in (0, 2, 4)]) / 255
    return np.where(srgb <= .04045, srgb / 12.92, ((srgb + .055) / 1.055) ** 2.4).tolist()


def unit(v):
    return v / max(float(np.linalg.norm(v)), 1e-15)


@dataclass
class Face:
    points: np.ndarray
    normals: np.ndarray
    finish: str


@dataclass
class Part:
    name: str
    bone: str
    region: int
    faces: list = field(default_factory=list)
    use_as_hit_proxy: bool = False

    def poly(self, pts, outward, finish, normals=None):
        pts = np.asarray(pts, dtype=float)
        raw = sum(np.cross(pts[i] - pts[0], pts[i + 1] - pts[0]) for i in range(1, len(pts) - 1))
        if np.linalg.norm(raw) < 1e-11:
            raise ValueError(f"Degenerate polygon in {self.name}")
        if np.dot(raw, outward) < 0:
            pts = pts[::-1]
            raw = -raw
            if normals is not None:
                normals = normals[::-1]
        if normals is None:
            normals = np.tile(unit(raw), (len(pts), 1))
        self.faces.append(Face(pts, np.asarray(normals), finish))


def rounded_rect(a, b, ar, br, cut=.27):
    """Eight distinct faces, with independent chamfers along both section axes."""
    return [(a + u * ar, b + v * br) for u, v in
            ((-1 + cut, -1), (1 - cut, -1), (1, -1 + cut), (1, 1 - cut),
             (1 - cut, 1), (-1 + cut, 1), (-1, 1 - cut), (-1, -1 + cut))]


def ring(axis, coord, profile):
    if axis == "z":
        return np.array([[a, b, coord] for a, b in profile])
    if axis == "y":
        return np.array([[a, coord, b] for a, b in profile])
    return np.array([[coord, a, b] for a, b in profile])


class Assembly:
    def __init__(self):
        self.parts = []
        self.bone = "Torso"
        self.region = 0

    def on(self, bone, region):
        self.bone, self.region = bone, region

    def new(self, name):
        part = Part(name, self.bone, self.region)
        self.parts.append(part)
        return part

    def skin(self, name, rings, finish, smooth=False, edge=None):
        """Closed loft. Across-station normals can roll while the profile creases stay crisp."""
        p = self.new(name)
        rings = np.array(rings, dtype=float)
        centers = np.mean(rings, axis=1)
        count = len(rings[0])
        normals = []
        for i in range(len(rings) - 1):
            n = []
            signed = 0.
            for j in range(count):
                k = (j + 1) % count
                a, b, c, d = rings[i, j], rings[i, k], rings[i + 1, k], rings[i + 1, j]
                face = unit(np.cross(b - a, c - a) + np.cross(c - a, d - a))
                outward = (a + b + c + d) / 4 - (centers[i] + centers[i + 1]) / 2
                signed += np.dot(face, outward)
                n.append(face)
            # Use one winding for the complete ring, including any concave recess.
            normals.append(n if signed > 0 else [-face for face in n])
        for i, band in enumerate(normals):
            for j, normal in enumerate(band):
                k = (j + 1) % count
                coords = [rings[i,j], rings[i,k], rings[i+1,k], rings[i+1,j]]
                custom = None
                if smooth:
                    low = unit(normal + normals[max(i-1, 0)][j])
                    high = unit(normal + normals[min(i+1, len(normals)-1)][j])
                    custom = [low, low, high, high]
                mat = edge(i, j) if edge else finish
                p.poly(coords, normal, mat, custom)
        p.poly(rings[0], centers[0] - centers[1], finish)
        p.poly(rings[-1], centers[-1] - centers[-2], finish)
        return p

    def sections(self, name, axis, rows, finish="Primer", cut=.27, smooth=False):
        return self.skin(name, [ring(axis, at, rounded_rect(a, b, ra, rb, cut)) for at, a, b, ra, rb in rows], finish, smooth)

    def cylinder(self, name, start, end, radius, finish="Graphite", sides=16, bore=None):
        """Revolved external profile with bevels, and an optional open lip and recessed back."""
        start, end = np.array(start, float), np.array(end, float)
        delta = end - start
        direction = unit(delta)
        seed = np.array((0., 1., 0.)) if abs(direction[2]) > .8 else np.array((0., 0., 1.))
        u = unit(np.cross(direction, seed))
        v = np.cross(direction, u)
        radial = [u * math.cos(2*math.pi*i/sides) + v * math.sin(2*math.pi*i/sides) for i in range(sides)]
        def section(frac, r):
            return [start + frac * delta + r * d for d in radial]
        bevel = min(.12, .08 * radius / np.linalg.norm(delta))
        rings = [section(at, radius*scale) for at, scale in ((0,.89), (bevel,1), (1-bevel,1), (1,.89))]
        p = self.new(name)
        for i in range(3):
            for j in range(sides):
                k = (j+1)%sides
                outward = radial[j] + radial[k] + direction * ((-1, 0, 1)[i])
                p.poly((rings[i][j],rings[i][k],rings[i+1][k],rings[i+1][j]), outward, finish)
        p.poly(rings[0], -direction, finish)
        if bore is None:
            p.poly(rings[-1], direction, finish)
        else:
            lip = section(1, radius*bore)
            deep = section(max(.06, 1-.53*radius/np.linalg.norm(delta)), radius*bore*.91)
            for j in range(sides):
                k = (j+1)%sides
                p.poly((rings[-1][j],rings[-1][k],lip[k],lip[j]), direction, finish)
                p.poly((lip[j],lip[k],deep[k],deep[j]), -radial[j]-radial[k], "Graphite")
            p.poly(deep, direction, "Gasket")
        return p
