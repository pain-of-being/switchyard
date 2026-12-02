"""Author the Switchyard weapon models. Run with Blender 4.5's bpy.

    python build_weapons.py            export Weapons.glb and read it back
    python build_weapons.py --preview  also render a studio picture of each weapon

A weapon is one rigid mesh that fits any station on any chassis, with +X out of the barrel and +Z up. It uses
the chassis palette so it takes the same finishes. A chassis models an empty mount at each station and no
weapon, so a weapon carries everything it shows.

The shapes are drawn in the design units the chassis housings are drawn in, and every one is exported SCALE
times that size in centimetres, as the housings are, so a weapon seats in a mount exactly as it was drawn to.
All numbers below are design units unless they say centimetres.

Each mesh names where its shots leave. `Exit` is the centre of its front lip on the firing axis, or of the lip
plane of a launcher, which adds `Tube_00` up to one per mouth, row by row from the bottom with each row running
toward +Y. They travel in the export as the object's `Fitting` property, in exported centimetres, for the Unreal
importer to make sockets of. A chassis locates a station by where the shot leaves, so the game stands a weapon
back from the station by its own `Exit`, and a weapon carries a trunk far enough behind its origin to reach the
housing from the longest station.
"""
import argparse
import functools
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE.parent / "Chassis"))

import bpy
from mathutils import Vector

from build_chassis import PALETTE, Part, X, Y, Z, blender_axes, make_material

GLB = HERE / "Weapons.glb"
PREVIEW = ROOT / "Artifacts" / "Weapons"
SCALE = 2.5     # Exported centimetres per design unit, as ArtSource/Chassis/timberwolf_upper.py.
# The widest mount a chassis models at a station today is a 12 unit bezel. The starter weapons seat in it, and
# stay this slim ahead of it so that two of them fit one above the other on a forearm.
SEAT_RADIUS = 11.5
SLIM_RADIUS = 12.0
TRUNK = 62.0
# Launchers. Every rack's mouths are the native launcher's, in centimetres across (toward mech right) and up
# from their centroid, which is the station, in the order of the native fire helpers: MWO 1.4.343.0, read from
# the named model. A side's rack is very nearly the mirror image of the other's, and each has its own mesh.
# The full rack fills a shoulder bay; the cassettes are the same salvo through fewer tubes, for a torso face.
MOUTHS = {
    "SM_LRM20": [  # tbr_left_torso_shoulder_missile20_mh1
        (84.75, -0.22), (84.75, 50.15), (59.7, -24.68), (34.16, 50.15), (9.1, -24.68), (-14.78, -50.17),
        (-39.84, 24.92), (-14.78, -0.22), (-64.04, 50.15), (-89.1, -24.68), (59.7, 24.92), (9.1, 24.92),
        (-14.78, 50.15), (-64.04, -50.17), (-64.04, -0.22), (34.16, -50.17), (-39.84, -24.68), (84.75, -50.17),
        (-89.1, 24.92), (34.16, -0.22)],
    "SM_LRM20_R": [  # tbr_right_torso_shoulder_missile20_mh1
        (88.03, 24.89), (63.98, -0.03), (63.98, -49.72), (15.29, -0.03), (15.29, -49.72), (-10, -24.65),
        (-34.06, 49.51), (-10, 24.89), (-83.7, -0.03), (-83.7, -49.72), (63.98, 49.51), (15.29, 49.51),
        (-34.06, -0.03), (-59.65, -24.65), (-59.65, 24.89), (39.35, -24.65), (-34.06, -49.72), (88.03, -24.65),
        (-83.7, 49.51), (39.35, 24.89)],
    "SM_LRM20_15": [  # tbr_left_torso_missile15_mh2
        (72.48, 69.6), (-4.47, 69.6), (-22.39, 39.55), (-3.54, 8.62), (34.18, 8.62), (-9.65, -54.7),
        (-47.31, -61.45), (-14.87, -88.32), (34.77, 69.6), (54.56, 39.55), (-28.85, -24.14), (-47.85, -100.54),
        (16.84, 39.55), (8.87, -24.14), (-42.77, 8.62)],
    "SM_LRM20_15_R": [  # tbr_right_torso_missile15_mh1
        (3.83, 69.91), (-73.4, 69.91), (-54.53, 38.93), (4.79, 9.53), (43.41, 9.53), (29.83, -26.01),
        (8.56, -55.63), (47.45, -100.66), (-34.8, 69.91), (22.7, 38.93), (-9.07, -23.55), (14.76, -88.66),
        (-15.93, 38.93), (46.21, -60.61), (-33.82, 9.53)],
    "SM_LRM20_6": [  # tbr_left_torso_missile6_mh2
        (24.4, 39.12), (-4.97, 34.14), (13.47, 10.95), (2.54, -17.09), (-27.13, -22.26), (-8.32, -44.86)],
    "SM_LRM20_6_R": [  # tbr_right_torso_missile6_mh2
        (-24.4, 39.5), (4.97, 33.95), (-13.47, 11.34), (-2.54, -17.28), (8.32, -45.05), (27.13, -22.45)],
    "SM_LRM20_6_Inner": [  # tbr_left_torso_missile6_mh3
        (17.05, -3.28), (-39.71, -22.46), (-34.49, 6.47), (-11.46, -12.93), (45.65, 6.45), (22.96, 25.75)],
    "SM_LRM20_6_Inner_R": [  # tbr_right_torso_missile6_mh3
        (-17.34, -3.03), (11.61, -13.05), (39.85, -22.59), (34.64, 6.35), (-22.81, 25.63), (-45.95, 6.7)],
}
FULL_RACKS = ("SM_LRM20", "SM_LRM20_R")
RACKS = tuple(MOUTHS)
TUBE_RADIUS = {20: 6.0, 15: 5.0, 6: 5.0}     # A tube's lip, by how many share the rack.
CASSETTE_WALL = 3.0
TUBE_LIP = -6.0


# Heavy guns fire from long donor muzzles. Each is listed with how far its exit stands ahead of its own origin,
# then ahead of each housing face it seats in: an upper side torso, a lower side torso and a forearm. Its
# sleeve runs back through all of them and SLEEVE_INSERT into the deepest. The game's tip offsets for these
# guns (TimberWolfBallisticFits.h) are the same distances in centimetres.
HEAVY = {
    "SM_GaussRifle": (108.0, (83.38, 108.15, 131.35)),
    "SM_AutoCannon": (138.0, (142.18, 138.41, 178.27)),
}
# Two of them stack on a side torso with their bores as close as STACK_PITCH (an autocannon under a Gauss
# rifle), so nothing on either stands further than HEAVY_RADIUS above or below its bore.
STACK_PITCH = 31.46
HEAVY_RADIUS = 13.5
SLEEVE_RADIUS = 10.8
SLEEVE_INSERT = 35.0
RING_STANDOFF = 2.2     # A mount bezel stands 1.6 off its face, and a locking ring clears it.


def sleeve(part, name, front):
    """The mounting the heavy guns share: a keyed sleeve from deep in a housing forward to `front`, and a
    locking ring that stands just off each face it can seat in. Faces close together share the ring that
    clears the foremost of them."""
    exit_x, reaches = HEAVY[name]
    faces = sorted(exit_x - reach for reach in reaches)
    rear = faces[0] - SLEEVE_INSERT
    part.cylinder(X * rear, X * front, SLEEVE_RADIUS, "Frame", 24)
    for angle in (45, 135, 225, 315):
        out = around_bore(angle, 1)
        part.block(X * (rear + front) / 2 + out * (SLEEVE_RADIUS + 0.5), ((front - rear) / 2 - 1, 1.6, 1.0), "Steel", 0.4,
                   (X, out.cross(X), out))
    for face, ahead in zip(faces, faces[1:] + [math.inf]):
        if ahead - face >= 6:
            part.annulus(X * (face + RING_STANDOFF), X * (face + RING_STANDOFF + 3), HEAVY_RADIUS, SLEEVE_RADIUS - 0.3, "Steel", 24)
    return faces


def gauss_rifle():
    """A long accelerator: six drive coils on a slim barrel between four rails, with a lit band behind each coil
    and the capacitors that feed them slung either side of the breech, all ahead of the sleeve that seats it."""
    part = Part(SCALE)
    sleeve(part, "SM_GaussRifle", 31)
    part.cylinder(X * 30, X * 52, 12.0, "Frame", 20)
    for side in (1, -1):
        centre = Vector((0, side * 16.5, -4))
        part.cylinder(centre + X * 33, centre + X * 49, 5.0, "Ceramic", 12)
        part.cylinder(centre + X * 49, centre + X * 51.5, 3.8, "Steel", 12)
        part.hose([centre + X * 51.5, Vector((55, side * 11, -3)), Vector((58, side * 8.2, -1))], 1.2)

    part.cylinder(X * 52, X * 98, 7.6, "Frame", 20)
    for station in range(6):
        x = 58 + station * 6.4
        part.annulus(X * x, X * (x + 4.2), 12.5, 7.5, "Steel", 20)
        part.annulus(X * (x - 1.2), X * x, 10.0, 7.5, "Signal", 20)
    for angle in (45, 135, 225, 315):
        out = around_bore(angle, 1)
        part.block(X * 75 + out * 12.5, (21, 1.6, 0.9), "Frame", 0.5, (X, out.cross(X), out))

    part.annulus(X * 96, X * 104, 11.0, 5.5, "Steel", 20)
    part.annulus(X * 104, X * 108, 12.5, 6.0, "Frame", 20)
    part.cylinder(X * 97.5, X * 99, 5.7, "Seal", 16, bevel=0)
    return part


def autocannon():
    """A long heavy gun: a fluted jacket over a thick banded barrel, a slotted brake at the muzzle and the feed
    that brings its shells out of the housing along the sleeve to a box on one side."""
    part = Part(SCALE)
    faces = sleeve(part, "SM_AutoCannon", 7)
    part.cylinder(X * 6, X * 44, 12.0, "Frame", 20)
    for angle in range(0, 360, 45):
        out = around_bore(angle + 22.5, 1)
        part.block(X * 25 + out * 12.1, (15, 3.0, 1.1), "Armor", 0.5, (X, out.cross(X), out))
    part.cylinder(X * 44, X * 122, 8.6, "Steel", 20)
    for x in (56, 80, 104):
        part.annulus(X * x, X * (x + 3), 10.6, 8.5, "Frame", 20)

    # The brake: a wider sleeve cut by three slots a side.
    part.annulus(X * 118, X * 134, 12.5, 7.5, "Frame", 20)
    for side in (1, -1):
        for slot in range(3):
            part.block((122.5 + slot * 3.6, side * 12.4, 0), (1.1, 0.9, 6.0), "Seal", 0.3)
    part.annulus(X * 134, X * 138, 11.0, 7.5, "Steel", 20)
    part.cylinder(X * 120.5, X * 122.5, 7.6, "Seal", 16, bevel=0)

    # The feed leaves the rearmost locking ring, so it is seen wherever the sleeve is.
    duct = faces[0] + RING_STANDOFF + 3.5
    part.block(((duct + 16) / 2, 13.0, 0), ((16 - duct) / 2, 2.4, 5.0), "Frame", 1.0)
    part.block((26, 14.5, 0), (12, 5.0, 8.5), "Frame", 2)
    part.stripes(Vector((15.5, 19.3, -3)), X, Z, Y, 21, 6)
    return part


def seat(part, body):
    """The mounting the starter weapons share: a flange that fills a chassis mount bezel, on the spigot that
    carries the weapon back into the housing."""
    part.cylinder(X * -TRUNK, X * -16, body, "Frame", 20)
    part.cylinder(X * -19, X * -17, SEAT_RADIUS, "Frame", 24, bevel=0.4)


def around_bore(angle, radius):
    a = math.radians(angle)
    return Vector((0, math.cos(a), math.sin(a))) * radius


def revolve_ring(part, xr_loop, material, sides=24):
    """Closed solid of revolution around the X barrel axis from a (x, radius) polygon loop."""
    rings = [[Vector((x, r * math.cos(a), r * math.sin(a)))
              for a in (math.tau * (i + 0.5) / sides for i in range(sides))] for x, r in xr_loop]
    first = part.add([p for ring in rings for p in ring])
    count = len(xr_loop)
    for k in range(count):
        lo, hi = first + k * sides, first + ((k + 1) % count) * sides
        for i in range(sides):
            j = (i + 1) % sides
            part.face((lo + i, lo + j, hi + j, hi + i), material)


def arc_hood(part, stations, material):
    """Curved shroud or collar segment swept across bore angles; each station is
    (angle_deg, x_aft_out, x_fore_out, x_fore_in, x_aft_in, r_out, r_in)."""
    part.loft([[
        X * x_ao + around_bore(ang, r_out),
        X * x_fo + around_bore(ang, r_out),
        X * x_fi + around_bore(ang, r_in),
        X * x_ai + around_bore(ang, r_in),
    ] for ang, x_ao, x_fo, x_fi, x_ai, r_out, r_in in stations], material)


def er_large_laser():
    """The Clan extended-range large laser: a splined ceramic-insulated breech, swept teal industrial fairing
    with dorsal ceramic heat-shields over an exposed steel cryo-radiator core, twin ventral coolant lines, an
    exposed collimator neck, and a flared bi-visor emitter head housing recessed multi-layer optics."""
    part = Part(SCALE)
    seat(part, 11.0)

    # 1. Breech receiver: dual Steel locking collars, Ceramic dielectric segments, and Frame splines (x = -16..-3.0).
    part.cylinder(X * -16.0, X * -2.8, 9.35, "Seal", 24, bevel=0)
    revolve_ring(part, [(-16.0, 9.3), (-16.0, 11.0), (-13.5, 11.0), (-13.1, 10.3), (-13.1, 9.3)], "Frame", 24)
    for x0 in (-12.8, -5.8):
        revolve_ring(part, [
            (x0, 9.3), (x0, 11.35), (x0 + 0.35, 11.82), (x0 + 2.25, 11.82),
            (x0 + 2.6, 11.35), (x0 + 2.6, 9.3),
        ], "Steel", 24)
    for base in (0, 90, 180, 270):
        arc_hood(part, [
            (base - 28 + 56 * k / 4, -9.8, -6.1, -6.0, -9.9, 11.28, 9.45)
            for k in range(5)
        ], "Ceramic")
    for angle in (45, 135, 225, 315):
        out = around_bore(angle, 1)
        part.block(X * -8.0 + out * 10.55, (5.0, 1.10, 1.08), "Frame", 0.32, (X, out.cross(X), out))

    # 2. Aft mechanical waist & side-torso bezel journal (x = -3.0..+3.6, crisp silhouette step-down).
    part.cylinder(X * -3.1, X * 4.0, 7.20, "Frame", 24, bevel=0)
    revolve_ring(part, [
        (-3.0, 7.1), (-3.0, 10.25), (-2.4, 9.10), (0.9, 9.10),
        (1.3, 8.35), (1.3, 7.1),
    ], "Frame", 24)
    revolve_ring(part, [(-1.3, 9.0), (-1.1, 9.58), (0.5, 9.58), (0.7, 9.0)], "Steel", 24)
    revolve_ring(part, [(1.5, 7.1), (1.7, 8.05), (3.1, 8.05), (3.3, 7.1)], "Seal", 24)

    # 3. Inner optical-pump core & exposed Steel cryo-radiator fin bank (x = +3.2..+29.0).
    part.cylinder(X * 3.2, X * 29.2, 6.10, "Seal", 20, bevel=0)
    for idx in range(8):
        fx = 5.6 + idx * 2.95
        revolve_ring(part, [
            (fx, 6.0), (fx, 8.75), (fx + 0.22, 9.08), (fx + 1.08, 9.08),
            (fx + 1.30, 8.75), (fx + 1.30, 6.0),
        ], "Steel", 20)
    for side in (-1, 1):
        part.block((16.5, side * 7.85, -1.95), (10.2, 1.35, 0.72), "Frame", 0.22)
        part.block((16.5, side * 8.18, -1.95), (9.6, 1.18, 0.32), "Signal", 0.12)

    # 4. Elongated Clan Teal industrial fairing cowl (planar arch rings, swept intake & nose taper, r <= 11.85).
    arch = [
        (-11.42, -1.30, -9.35, -1.30),
        (-11.18, 3.30, -9.20, 2.72),
        (-7.75, 8.35, -6.35, 6.85),
        (-3.75, 10.45, -3.05, 8.75),
        (3.75, 10.45, 3.05, 8.75),
        (7.75, 8.35, 6.35, 6.85),
        (11.18, 3.30, 9.20, 2.72),
        (11.42, -1.30, 9.35, -1.30),
    ]
    cowl_rings = []
    for yo, zo, yi, zi in arch:
        t_crown = max(0.0, (zo + 1.30) / 11.75)
        x_aft = 3.6 - 0.7 * t_crown
        x_fore = 28.0 + 1.2 * t_crown
        cowl_rings.append([
            Vector((x_aft, yi, zi)),
            Vector((x_aft + 2.4, yo, zo)),
            Vector((x_fore - 2.8, yo, zo)),
            Vector((x_fore, yi, zi)),
        ])
    part.loft(cowl_rings, "Armor")

    # Recessed Frame dorsal spine plinth + split Ceramic dorsal thermal-shield plates & hex fasteners.
    part.section_loft("x", [
        (5.2, 0.0, 9.85, 3.45, 0.80, 0.45),
        (6.2, 0.0, 10.02, 3.72, 0.92, 0.50),
        (26.6, 0.0, 10.02, 3.45, 0.92, 0.50),
        (27.8, 0.0, 9.65, 2.95, 0.72, 0.40),
    ], "Frame")
    part.section_loft("x", [
        (6.2, 0.0, 10.50, 3.10, 0.58, 0.45),
        (7.0, 0.0, 10.68, 3.32, 0.64, 0.55),
        (18.8, 0.0, 10.68, 3.32, 0.64, 0.55),
        (19.5, 0.0, 10.50, 3.10, 0.58, 0.45),
    ], "Ceramic")
    part.section_loft("x", [
        (20.5, 0.0, 10.48, 2.95, 0.56, 0.45),
        (21.2, 0.0, 10.64, 3.18, 0.62, 0.50),
        (26.2, 0.0, 10.64, 3.05, 0.62, 0.50),
        (27.0, 0.0, 10.35, 2.65, 0.50, 0.38),
    ], "Ceramic")
    part.bolts([Vector((bx, side * 2.05, 11.28)) for bx in (8.2, 17.6, 22.3, 25.2) for side in (-1, 1)], Z, 0.48, 0.18)

    # Clean lateral chine rail (tucked cleanly within x = 6.0..25.2), aft Ceramic flank plate, proud Amber latch, & 3 Seal vents.
    for side in (-1, 1):
        part.section_loft("x", [
            (6.0, side * 10.10, -1.55, 0.80, 0.90, 0.35),
            (6.9, side * 10.38, -1.55, 0.92, 1.12, 0.42),
            (24.3, side * 10.38, -1.55, 0.92, 1.12, 0.42),
            (25.2, side * 10.00, -1.45, 0.75, 0.85, 0.32),
        ], "Frame")
        part.section_loft("x", [
            (6.2, side * 10.55, 0.45, 0.72, 1.45, 0.42),
            (7.0, side * 10.85, 0.45, 0.82, 1.68, 0.48),
            (14.8, side * 10.85, 0.45, 0.82, 1.68, 0.48),
            (15.6, side * 10.50, 0.45, 0.68, 1.40, 0.40),
        ], "Ceramic")
        part.block((7.6, side * 10.95, 2.55), (1.05, 0.55, 0.68), "Frame", 0.20)
        part.block((7.6, side * 11.15, 2.55), (0.76, 0.46, 0.42), "Amber", 0.14)
        for lx in (18.8, 21.1, 23.4):
            part.block((lx, side * 11.08, 0.40), (0.60, 0.46, 1.08), "Seal", 0.16)

    # 5. Ventral cryo-coolant conduits & slim undercut keel strake.
    for angle in (228, 312):
        radial = around_bore(angle, 1)
        p0 = X * 0.8 + radial * 8.15
        p1 = X * 4.4 + radial * 9.65
        p2 = X * 28.4 + radial * 9.65
        p3 = X * 31.6 + radial * 8.65
        p4 = X * 35.0 + radial * 9.15
        for a, b in ((p0, p1), (p1, p2), (p2, p3), (p3, p4)):
            part.cylinder(a, b, 0.96, "Seal", 14, bevel=0)
        part.cylinder(p0 - X * 0.2, p0 + X * 0.9, 1.38, "Steel", 14, bevel=0.18)
        part.cylinder(p4 - X * 0.8, p4 + X * 0.2, 1.38, "Steel", 14, bevel=0.18)
        for cx in (6.8, 13.6, 20.4, 26.8):
            part.cylinder(X * (cx - 0.5) + radial * 9.65, X * (cx + 0.5) + radial * 9.65, 1.26, "Steel", 14, bevel=0.16)
            part.bar(X * cx + radial * 7.8, X * cx + radial * 9.5, 0.42, 0.58, "Frame", 0.15)

    part.section_loft("x", [
        (6.4, 0.0, -7.55, 1.55, 1.15, 0.45),
        (8.2, 0.0, -8.15, 1.85, 1.55, 0.55),
        (23.2, 0.0, -8.15, 1.85, 1.55, 0.55),
        (25.2, 0.0, -7.45, 1.45, 1.05, 0.42),
    ], "Frame")
    part.section_loft("x", [
        (17.6, 0.0, -9.45, 1.50, 0.48, 0.35),
        (18.3, 0.0, -9.60, 1.65, 0.54, 0.40),
        (22.5, 0.0, -9.60, 1.65, 0.54, 0.40),
        (23.2, 0.0, -9.38, 1.42, 0.44, 0.32),
    ], "Ceramic")

    # 6. Exposed precision collimator barrel neck (x = +28.2..+34.8).
    revolve_ring(part, [(27.8, 5.8), (27.8, 7.55), (35.0, 7.55), (35.0, 5.8)], "Steel", 24)
    revolve_ring(part, [(29.1, 7.4), (29.3, 8.12), (30.7, 8.12), (30.9, 7.4)], "Seal", 24)
    revolve_ring(part, [(29.55, 7.95), (29.55, 8.40), (30.25, 8.40), (30.25, 7.95)], "Signal", 24)
    revolve_ring(part, [
        (31.4, 7.45), (31.4, 8.92), (31.7, 9.32), (32.8, 9.32),
        (33.1, 8.92), (33.1, 7.45),
    ], "Frame", 24)
    part.bolts([X * 32.25 + around_bore(ang, 9.28) for ang in range(30, 360, 60)], X, 0.46, 0.26)

    # 7. Flared Angular Emitter Head & Bi-Visor Blast Hood (x = +34.3..+44.0, exact Exit lip at x = +44.0).
    revolve_ring(part, [
        (34.3, 7.45), (34.3, 8.85), (35.5, 11.35), (36.35, 11.35),
        (36.55, 10.85), (36.55, 7.45),
    ], "Steel", 24)
    revolve_ring(part, [(36.45, 8.4), (36.45, 10.75), (36.9, 10.75), (36.9, 8.4)], "Seal", 24)
    revolve_ring(part, [
        (36.85, 8.55), (36.85, 11.05), (37.2, 11.48), (40.35, 11.48),
        (40.8, 10.95), (40.8, 8.55),
    ], "Frame", 24)

    for base in (90, 270):
        arc_hood(part, [
            (base - 40 + 80 * k / 6, 37.0, 40.5, 40.4, 36.9, 11.82, 11.20)
            for k in range(7)
        ], "Armor")
        arc_hood(part, [
            (base - 18 + 36 * k / 4, 37.2, 41.9, 41.6, 37.0, 11.88, 11.42)
            for k in range(5)
        ], "Ceramic")
    for base in (0, 180):
        arc_hood(part, [
            (base - 22 + 44 * k / 4, 37.05, 40.2, 40.1, 36.95, 11.74, 11.18)
            for k in range(5)
        ], "Steel")
        out = around_bore(base, 1)
        part.block(X * 38.6 + out * 11.55, (1.05, 1.25, 0.35), "Seal", 0.14, (X, out.cross(X), out))

    # Inner machined Steel collimator crown + symmetric Top/Bottom Blast Visors reaching x = 44.0.
    revolve_ring(part, [
        (40.2, 8.55), (40.2, 9.80), (42.15, 9.80), (42.5, 9.42),
        (42.5, 8.75), (42.15, 8.55),
    ], "Steel", 28)
    visor_offsets = [
        (-46, 40.75), (-34, 42.15), (-22, 44.0), (-11, 44.0),
        (0, 44.0), (11, 44.0), (22, 44.0), (34, 42.15), (46, 40.75),
    ]
    for base in (90, 270):
        arc_hood(part, [
            (base + da, 40.3, xf, xf if xf >= 43.99 else xf - 0.15, 40.2, 11.82, 9.62)
            for da, xf in visor_offsets
        ], "Frame")

    # 8. Five-Layer Recessed Collimator Optics (x = +35.8..+42.3, inside r = 8.65).
    revolve_ring(part, [
        (35.8, 8.75), (42.25, 8.75), (42.25, 8.20), (41.3, 8.20), (41.3, 8.45),
        (40.3, 8.45), (40.3, 7.85), (39.5, 7.85), (39.5, 7.45), (35.8, 7.45),
    ], "Seal", 28)
    for angle in (45, 135, 225, 315):
        out = around_bore(angle, 1)
        part.block(X * 41.1 + out * 7.85, (0.68, 0.70, 0.55), "Steel", 0.16, (X, out.cross(X), out))
    revolve_ring(part, [(39.05, 7.05), (39.05, 7.55), (39.65, 7.55), (39.65, 7.12), (39.35, 7.05)], "Steel", 28)
    revolve_ring(part, [(38.45, 6.28), (38.45, 7.12), (39.20, 7.12), (39.20, 6.38), (38.95, 6.28)], "Signal", 28)
    revolve_ring(part, [(38.55, 6.12), (38.55, 6.42), (39.05, 6.42), (39.05, 6.18)], "Steel", 28)
    revolve_ring(part, [
        (37.75, 3.42), (37.75, 6.22), (38.58, 6.22),
        (38.98, 5.35), (39.24, 4.42), (39.32, 3.48), (38.60, 3.42),
    ], "Glass", 28)
    revolve_ring(part, [
        (38.05, 2.88), (38.05, 3.52), (39.18, 3.52),
        (39.18, 3.05), (38.88, 2.88),
    ], "Steel", 24)
    revolve_ring(part, [(36.0, 2.55), (36.0, 2.96), (38.2, 2.96), (38.2, 2.55)], "Seal", 24)
    part.loft([
        [X * x + around_bore(360 * (i + 0.5) / 24, r) for i in range(24)]
        for x, r in ((36.2, 2.68), (37.35, 2.68), (37.78, 2.05), (38.02, 1.25), (38.10, 0.45))
    ], "Signal")
    return part


def er_medium_laser():
    """The Clan extended-range medium laser: a splined breech and stepped thermal-break waist, a dark
    octagonal housing with an exposed dorsal steel radiator spine, faceted teal and ceramic protective
    cheeks cradling the neck, and a compact stepped-in emitter snout with a recessed glass lens."""
    part = Part(SCALE)
    seat(part, 9.5)

    # 1. Clean splined breech journal & forearm-front Steel locking collar (x = -16.0..-4.8).
    part.cylinder(X * -16.0, X * -4.7, 8.95, "Seal", 16, bevel=0)
    revolve_ring(part, [
        (-16.0, 8.90), (-16.0, 9.50), (-13.6, 9.50), (-13.2, 8.90),
    ], "Frame", 16)
    revolve_ring(part, [
        (-10.4, 8.90), (-10.0, 9.45), (-7.1, 9.45), (-7.1, 8.90),
    ], "Frame", 16)
    for angle in (45, 135, 225, 315):
        out = around_bore(angle, 1)
        part.block(X * -11.8 + out * 9.18, (1.65, 0.78, 0.45), "Frame", 0.16, (X, out.cross(X), out))
    revolve_ring(part, [
        (-7.15, 5.80), (-7.15, 9.48), (-6.75, 9.78), (-5.45, 9.78),
        (-4.85, 8.95), (-4.75, 5.80),
    ], "Steel", 16)

    # 2. Slim stepped-down thermal-break coupler waist (x = -4.8..+0.6).
    part.cylinder(X * -4.8, X * 0.8, 5.75, "Seal", 16, bevel=0)
    revolve_ring(part, [(-2.55, 5.70), (-2.55, 6.42), (-1.45, 6.42), (-1.45, 5.70)], "Frame", 16)
    for x0 in (-4.05, -1.25):
        revolve_ring(part, [
            (x0, 5.70), (x0, 6.92), (x0 + 0.18, 7.18), (x0 + 0.98, 7.18),
            (x0 + 1.16, 6.92), (x0 + 1.16, 5.70),
        ], "Steel", 16)
    for angle in (45, 135, 225, 315):
        out = around_bore(angle, 1)
        part.block(X * -2.05 + out * 6.55, (2.35, 0.72, 0.74), "Frame", 0.22, (X, out.cross(X), out))

    # 3. Dark octagonal structural housing, exposed dorsal Steel radiator spine & ventral keel (x = +0.1..+20.2).
    part.section_loft("x", [
        (0.1, 0.0, 0.0, 5.95, 6.35, 2.05),
        (1.4, 0.0, 0.0, 6.55, 7.45, 2.35),
        (18.6, 0.0, 0.0, 6.55, 7.45, 2.35),
        (20.2, 0.0, 0.0, 5.85, 6.25, 1.95),
    ], "Frame")
    part.section_loft("x", [
        (1.8, 0.0, 7.28, 2.20, 0.42, 0.22),
        (2.6, 0.0, 7.38, 2.32, 0.48, 0.25),
        (17.8, 0.0, 7.38, 2.32, 0.48, 0.25),
        (18.6, 0.0, 7.22, 2.05, 0.38, 0.20),
    ], "Seal")
    for side in (-1, 1):
        part.section_loft("x", [
            (1.4, side * 2.90, 7.55, 0.58, 0.52, 0.22),
            (2.4, side * 2.90, 7.76, 0.68, 0.65, 0.26),
            (18.0, side * 2.90, 7.76, 0.68, 0.65, 0.26),
            (19.2, side * 2.70, 7.38, 0.55, 0.46, 0.20),
        ], "Frame")
    for fx in (3.6, 6.5, 9.4, 12.3, 15.2):
        part.block((fx, 0.0, 7.66), (0.56, 2.06, 0.58), "Steel", 0.16)

    part.section_loft("x", [
        (1.4, 0.0, -7.38, 2.00, 0.58, 0.30),
        (2.6, 0.0, -7.68, 2.25, 0.74, 0.35),
        (17.6, 0.0, -7.68, 2.25, 0.74, 0.35),
        (19.0, 0.0, -7.22, 1.80, 0.52, 0.25),
    ], "Frame")
    for angle in (232, 308):
        radial = around_bore(angle, 1)
        p0 = X * -0.5 + radial * 6.85
        p1 = X * 2.0 + radial * 8.05
        p2 = X * 18.2 + radial * 8.05
        p3 = X * 20.2 + radial * 6.85
        for a, b in ((p0, p1), (p1, p2), (p2, p3)):
            part.cylinder(a, b, 0.64, "Seal", 8, bevel=0)
        for cx in (5.6, 14.4):
            part.cylinder(X * (cx - 0.42) + radial * 8.05, X * (cx + 0.42) + radial * 8.05, 0.88, "Steel", 10, bevel=0.12)

    # 4. Crisp faceted Clan Teal & Ceramic protective cheeks sweeping forward to shield the neck (x = +0.8..+20.8).
    cheek_stations = [
        (-5.75, 7.15, -5.15, 5.75, 1.8, 18.5),
        (-3.45, 9.35, -3.25, 6.45, 0.8, 20.8),
        (3.65, 9.35, 3.45, 6.45, 0.9, 20.4),
        (6.05, 7.05, 5.55, 5.55, 1.9, 18.2),
    ]
    upper_n = Vector((0.0, 2.40, 2.30)).normalized()
    for side in (-1, 1):
        part.section_loft("x", [
            (1.6, side * 6.55, 0.10, 0.28, 3.85, 0.30),
            (2.4, side * 6.72, 0.10, 0.32, 4.05, 0.35),
            (16.2, side * 6.72, 0.10, 0.32, 4.05, 0.35),
            (17.0, side * 6.50, 0.10, 0.26, 3.75, 0.28),
        ], "Seal")
        part.loft([[
            Vector((x_aft, side * y_in, z_in)),
            Vector((x_aft + 1.75, side * y_out, z_out)),
            Vector((x_fore - 2.45, side * y_out, z_out)),
            Vector((x_fore, side * y_in, z_in)),
        ] for z_out, y_out, z_in, y_in, x_aft, x_fore in cheek_stations], "Armor")

        # Main Ceramic cheek strike-plate + flush upper-bevel Ceramic thermal strip.
        part.section_loft("x", [
            (2.5, side * 9.22, 1.25, 0.32, 1.55, 0.32),
            (3.3, side * 9.52, 1.25, 0.38, 1.86, 0.42),
            (12.2, side * 9.52, 1.25, 0.38, 1.86, 0.42),
            (13.0, side * 9.22, 1.25, 0.32, 1.50, 0.32),
        ], "Ceramic")
        cheek_n = Vector((0.0, side * upper_n.y, upper_n.z))
        part.block((14.1, side * 8.32, 4.78), (1.55, 0.80, 0.28), "Ceramic", 0.12,
                   (X, cheek_n.cross(X), cheek_n))
        part.bolts([Vector((bx, side * 9.88, 2.32)) for bx in (4.0, 11.4)], Y * side, 0.40, 0.15)
        part.block((2.35, side * 8.42, 4.65), (0.76, 0.42, 0.38), "Frame", 0.14,
                   (X, cheek_n.cross(X), cheek_n))
        part.block((2.35, side * 8.58, 4.80), (0.54, 0.30, 0.28), "Amber", 0.10,
                   (X, cheek_n.cross(X), cheek_n))
        for lx in (14.6, 16.5):
            part.block((lx, side * 9.32, 0.35), (0.50, 0.36, 1.28), "Seal", 0.13)

    # 5. Stepped-in Steel collimator neck & compact X-crowned dark emitter snout (x = +19.2..+26.0, Exit at +26.0).
    revolve_ring(part, [
        (19.2, 5.45), (19.2, 6.95), (21.25, 6.95), (21.45, 5.45),
    ], "Steel", 16)
    revolve_ring(part, [
        (20.35, 5.55), (20.35, 7.08), (20.92, 7.08), (20.92, 6.62), (21.75, 6.62), (21.75, 5.55),
    ], "Seal", 16)

    # Compact tight-caliber dark emitter barrel (r_out = 7.52) with 4 diagonal corner guards & open side sight-cuts.
    revolve_ring(part, [
        (21.65, 5.55), (21.65, 7.18), (22.05, 7.52), (24.55, 7.52),
        (24.85, 7.18), (24.85, 5.55),
    ], "Frame", 18)
    for base in (0, 180):
        arc_hood(part, [
            (base - 18 + 36 * k / 3, 21.85, 24.45, 24.35, 21.75, 7.68, 7.28)
            for k in range(4)
        ], "Steel")
        out = around_bore(base, 1)
        part.block(X * 23.15 + out * 7.58, (0.62, 0.78, 0.24), "Seal", 0.10, (X, out.cross(X), out))

    prong_offsets = [
        (-28, 24.85), (-18, 25.60), (-10, 26.0),
        (10, 26.0), (18, 25.60), (28, 24.85),
    ]
    for base in (45, 135, 225, 315):
        arc_hood(part, [
            (base + da, 22.05, xf, xf if xf >= 25.99 else xf - 0.10, 21.95, 7.66, 5.55)
            for da, xf in prong_offsets
        ], "Frame")

    # 6. Recessed optical lens & compact green focal emitter inside deep Seal muzzle baffle.
    revolve_ring(part, [
        (21.6, 5.65), (24.85, 5.65), (24.85, 5.18), (24.25, 5.18),
        (24.25, 4.98), (23.25, 4.98), (23.25, 4.65), (21.6, 4.65),
    ], "Seal", 18)
    for angle in (0, 90, 180, 270):
        out = around_bore(angle, 1)
        part.block(X * 24.32 + out * 5.16, (0.38, 0.44, 0.32), "Steel", 0.10, (X, out.cross(X), out))

    revolve_ring(part, [
        (23.15, 4.62), (23.15, 5.14), (24.08, 5.14),
        (24.08, 4.82), (23.72, 4.62),
    ], "Steel", 18)
    revolve_ring(part, [
        (23.25, 4.34), (23.25, 4.68), (23.82, 4.68),
        (23.82, 4.40), (23.62, 4.34),
    ], "Signal", 18)
    revolve_ring(part, [
        (22.95, 1.98), (22.95, 4.42), (23.74, 4.42),
        (24.02, 3.65), (24.16, 2.82), (24.18, 2.04), (23.55, 1.98),
    ], "Glass", 18)
    revolve_ring(part, [
        (22.85, 1.72), (22.85, 2.05), (24.10, 2.05),
        (24.10, 1.84), (23.75, 1.72),
    ], "Steel", 18)
    revolve_ring(part, [(22.10, 1.55), (22.10, 1.78), (23.65, 1.78), (23.65, 1.55)], "Seal", 18)
    part.loft([
        [X * x + around_bore(360 * (i + 0.5) / 18, r) for i in range(18)]
        for x, r in ((22.2, 1.66), (23.42, 1.66), (23.62, 1.32), (23.72, 0.78), (23.76, 0.25))
    ], "Signal")
    return part


def medium_pulse_laser():
    """The pulse laser: a capacitor drum banded by two lit rings, and the short nozzle it fires through."""
    part = Part(SCALE)
    seat(part, 9.0)
    part.cylinder(X * -16, X * -1, 9.0, "Frame", 24)
    part.cylinder(X * -2, X * 9, 11.0, "Ceramic", 24)
    for x in (1.2, 5.2):
        part.annulus(X * x, X * (x + 1.2), 11.4, 10.6, "Signal", 24)
    part.bolts([X * 9 + around_bore(angle, 8.6) for angle in range(30, 360, 60)], X, 1.1, 0.6)

    part.cylinder(X * 8, X * 13, 6.0, "Steel", 18)
    part.annulus(X * 12, X * 18, 7.0, 4.2, "Steel", 18)
    part.cylinder(X * 10.5, X * 15, 4.4, "Seal", 14, bevel=0)
    part.cylinder(X * 14.6, X * 16.4, 3.9, "Signal", 14, bevel=0.2)
    return part


def machine_gun():
    """The rotary gun: three barrels on a spindle, out of a short receiver and through two clamps."""
    part = Part(SCALE)
    seat(part, 7.5)
    part.cylinder(X * -16, X * -2, 7.5, "Frame", 18)
    part.annulus(X * -4, X * 2, 8.0, 5.4, "Steel", 18)
    part.cylinder(X * -6, X * 20, 1.5, "Seal", 8, bevel=0)
    for angle in (90, 210, 330):
        offset = around_bore(angle, 3.4)
        part.cylinder(offset - X * 6, offset + X * 24, 1.9, "Steel", 8, bevel=0.2)
    part.cylinder(X * 13.5, X * 16, 5.8, "Frame", 18)
    part.cylinder(X * 19.5, X * 21.5, 6.0, "Steel", 18)
    return part


def tube_mouths(name):
    """Where each tube opens, in the order the native launcher fires them."""
    return [Vector((TUBE_LIP, y / SCALE, z / SCALE)) for y, z in MOUTHS[name]]


def tube_lip(name):
    return TUBE_RADIUS[len(MOUTHS[name])]


def tubes(part, name):
    ring = tube_lip(name)
    for mouth in tube_mouths(name):
        part.cylinder(mouth - X * 6, mouth - X * 2.8, ring - 1.0, "Seal", 14, bevel=0)
        part.annulus(mouth - X * 5, mouth, ring, ring - 1.4, "Steel", 14)


def lrm20(name):
    """The launcher: twenty tubes in a cartridge that slides into a chassis bay, on the trunk that feeds it.
    The trunk stays out of sight inside the housing wherever the cartridge is fitted. The cartridge is the
    same either side of the mech; its staggered rows lean the way that side's native launcher does."""
    part = Part(SCALE)
    part.section_loft("x", [(-40, 0, 0, 30, 18, 5), (-13, 0, 0, 30, 18, 5)], "Frame")
    part.section_loft("x", [(-13, 0, 0, 43.9, 27.9, 6), (-12.4, 0, 0, 44.5, 28.5, 6),
                            (-10.1, 0, 0, 44.5, 28.5, 6), (-9.5, 0, 0, 43.9, 27.9, 6)], "Frame")
    tubes(part, name)
    for side in (1, -1):
        part.block((-9.3, side * 43.3, 0), (0.5, 0.7, 14), "Amber", 0.3)
    return part


def wrap(mouths, margin, sides=16):
    """The convex outline that stands `margin` clear of every mouth's axis, counter-clockwise in (y, z)."""
    ring = sorted({(round(m.y + margin * math.cos(math.tau * i / sides), 4), round(m.z + margin * math.sin(math.tau * i / sides), 4))
                   for m in mouths for i in range(sides)})

    def half(points):
        hull = []
        for p in points:
            while len(hull) >= 2 and ((hull[-1][0] - hull[-2][0]) * (p[1] - hull[-2][1])
                                      - (hull[-1][1] - hull[-2][1]) * (p[0] - hull[-2][0])) <= 1e-9:
                hull.pop()
            hull.append(p)
        return hull[:-1]
    return half(ring) + half(ring[::-1])


def cassette(name):
    """A compact launcher for a torso face: its tubes in an armoured box drawn close around them, which stands
    off the housing under a blast visor, on the trunk that feeds it."""
    mouths = tube_mouths(name)
    outline = wrap(mouths, tube_lip(name) + CASSETTE_WALL)
    centre = sum((Vector((0, y, z)) for y, z in outline), Vector()) / len(outline)

    def section(x, inset=0.0, toward=centre):
        # The outline drawn in by `inset`, about the middle of the box or of the trunk within it.
        points = []
        for y, z in outline:
            spoke = Vector((0, y, z)) - toward
            points.append(Vector((x, 0, 0)) + toward + spoke * max(0.0, 1 - inset / spoke.length))
        return points
    part = Part(SCALE)
    part.loft([section(-42, 9), section(-20, 9)], "Frame")
    part.loft([section(-20, 0.6), section(-19.4), section(-10.1), section(-9.5, 0.6)], "Armor")
    part.loft([section(-9.5, 2), section(-8.6, 2)], "Frame")
    tubes(part, name)
    # The visor over the top row, and a marker at the box's widest point either side.
    top = max(z for _, z in outline)
    brow = [y for y, z in outline if z > top - 0.05]
    part.block((-11.5, (min(brow) + max(brow)) / 2, top + 1.2), (5, max(3.0, (max(brow) - min(brow)) / 2), 1.2), "Ceramic", 0.5)
    for y, z in (min(outline), max(outline)):
        part.block((-14.5, y + math.copysign(0.3, y - centre.y), z), (3.5, 0.6, 3.5), "Amber", 0.3)
    return part


def ams():
    """The point-defence mount: twin barrels in a shrouded turret with its tracking dome, on the mast that
    stands it clear of a dorsal seat."""
    part = Part(SCALE)
    part.cylinder((-8, 0, -61), (-8, 0, -57.5), 12.0, "Steel", 20)
    part.cylinder((-8, 0, -60), (-8, 0, -12), 6.0, "Frame", 16)
    part.cylinder((-8, 0, -14), (-8, 0, -8.5), 11.0, "Steel", 24)
    part.block((-8, 0, 0), (13, 9.5, 9), "Armor", 2.5)
    part.block((-8, 0, 9.6), (9, 6.5, 1.0), "Ceramic", 0.5)
    part.cylinder((-14, 0, 9), (-14, 0, 14.5), 5.0, "Ceramic", 16)
    part.cylinder((4.6, 6.4, 5.6), (5.8, 6.4, 5.6), 1.6, "Signal", 10, bevel=0.1)

    part.cylinder(X * 4, X * 6, 6.6, "Seal", 16, bevel=0)
    for z in (3.2, -3.2):
        part.cylinder((3, 0, z), (13, 0, z), 2.2, "Steel", 10, bevel=0.2)
    part.annulus(X * 8, X * 14, 7.0, 5.9, "Frame", 20)
    return part


# Each weapon's shape and how far ahead of the socket its front lip stands.
WEAPONS = {
    "SM_ERLargeLaser": (er_large_laser, 44.0),
    "SM_ERMediumLaser": (er_medium_laser, 26.0),
    "SM_MediumPulseLaser": (medium_pulse_laser, 18.0),
    "SM_MachineGun": (machine_gun, 24.0),
    **{name: (functools.partial(lrm20 if name in FULL_RACKS else cassette, name), TUBE_LIP) for name in RACKS},
    "SM_AMS": (ams, 14.0),
    "SM_GaussRifle": (gauss_rifle, HEAVY["SM_GaussRifle"][0]),
    "SM_AutoCannon": (autocannon, HEAVY["SM_AutoCannon"][0]),
}
STARTERS = ("SM_ERLargeLaser", "SM_ERMediumLaser", "SM_MediumPulseLaser", "SM_MachineGun")
MOUNT_ENVELOPE = 24.0   # No gun stands further than this from its bore to either side or above.
SIDE_FED = ("SM_AutoCannon",)


def fitting(name, part):
    """What the game needs to know about a weapon besides its surface, in exported centimetres."""
    sockets = {"Exit": Vector((WEAPONS[name][1], 0, 0)) * SCALE}
    if name in RACKS:
        sockets.update({f"Tube_{index:02d}": mouth * SCALE for index, mouth in enumerate(tube_mouths(name))})
    # One corner no mirrored or turned copy of the mesh would have, so an importer can tell its axes are right.
    probe = max(part.verts, key=lambda v: (round(v.x + 0.61 * v.y + 0.37 * v.z, 3), v.y, v.z))
    return {"sockets": {key: [round(c, 4) for c in value] for key, value in sockets.items()},
            "low": [round(min(v[i] for v in part.verts), 3) for i in range(3)],
            "high": [round(max(v[i] for v in part.verts), 3) for i in range(3)],
            "probe": [round(c, 3) for c in probe]}


def build():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mats = {name: make_material(name, *values) for name, values in PALETTE.items()}
    for name, (shape, _) in WEAPONS.items():
        part = shape()
        part.object(name, mats, 0)["Fitting"] = json.dumps(fitting(name, part), separators=(",", ":"))
    GLB.parent.mkdir(exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=str(GLB), export_format='GLB', export_yup=True, export_extras=True,
                              export_animations=False, export_cameras=False, export_lights=False)


def verify():
    """Read the export back the way Unreal will see it and check each weapon sits on its socket."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(GLB))
    for name in WEAPONS:
        obj = bpy.data.objects[name]
        # Blender's -Y is the chassis's +Y; the barrel runs along X either way.
        points = [blender_axes(obj.matrix_world @ v.co) * 100 for v in obj.data.vertices]
        low = Vector(min(p[i] for p in points) for i in range(3))
        high = Vector(max(p[i] for p in points) for i in range(3))
        data = json.loads(obj["Fitting"])
        sockets = {key: Vector(value) for key, value in data["sockets"].items()}
        assert (low - Vector(data["low"])).length < 0.02 and (high - Vector(data["high"])).length < 0.02, (name, low, high)
        assert min((p - Vector(data["probe"])).length for p in points) < 0.02, (name, "turned or mirrored on the way out")
        # The export agrees with its record. What follows is checked as drawn, in design units.
        points = [p / SCALE for p in points]
        low, high = low / SCALE, high / SCALE
        sockets = {key: value / SCALE for key, value in sockets.items()}
        assert name in SIDE_FED or name in RACKS or abs(low.y + high.y) < 0.5, (name, "not centred on its bore", low, high)
        mouths = [value for key, value in sockets.items() if key != "Exit"]
        if name in RACKS:
            reach = tube_lip(name)
            assert len(mouths) == len(tube_mouths(name)) and low.x < -12, (name, sorted(sockets))
            assert (sum(mouths, Vector()) / len(mouths) - sockets["Exit"]).length < 0.01, (name, "exit off its tubes")
        else:
            mouths, reach = [sockets["Exit"]], 14
            assert len(sockets) == 1 and low.x < -20, (name, low, sorted(sockets))
            assert max(abs(low.y), abs(high.y)) <= MOUNT_ENVELOPE and high.z <= MOUNT_ENVELOPE, (name, low, high)
        if name in HEAVY:
            exit_x, reaches = HEAVY[name]
            assert abs(sockets["Exit"].x - exit_x) < 0.01 and low.x <= exit_x - max(reaches) - SLEEVE_INSERT + 0.01, \
                (name, "sleeve too short for its deepest housing", low.x)
            assert max(abs(low.z), high.z) <= HEAVY_RADIUS + 0.01 and 2 * HEAVY_RADIUS + 2 <= STACK_PITCH, \
                (name, "too tall to stack on a side torso", low.z, high.z)
        if name in STARTERS:
            assert low.x <= -TRUNK + 0.01, (name, "no trunk to reach a housing", low.x)
            proud = max(math.hypot(p.y, p.z) for p in points if p.x > -16)
            assert proud <= SLIM_RADIUS + 0.01, (name, "too wide to stack on a forearm", proud)
        # Nothing stands ahead of the exit, and every shot leaves from the middle of a physical lip.
        assert abs(high.x - sockets["Exit"].x) < 0.02, (name, "its exit is not its front lip", high.x)
        for mouth in mouths:
            lip = [p for p in points if abs(p.x - mouth.x) < 0.02 and math.hypot(p.y - mouth.y, p.z - mouth.z) < reach + 0.3]
            assert len(lip) >= 6, (name, mouth, "no physical lip")
            assert (sum(lip, Vector()) / len(lip) - mouth).length < 0.3, (name, mouth, "lip off its axis")
        slots = {slot.material.name.split(".")[0] for slot in obj.material_slots}
        assert slots <= set(PALETTE), (name, slots)
        print(f"{name}: {len(obj.data.polygons):,} faces, exit {sockets['Exit'].x * SCALE:+.1f} cm from the socket, "
              f"{-low.x * SCALE:.1f} behind, {(high.y - low.y) * SCALE:.1f} cm wide, {(high.z - low.z) * SCALE:.1f} cm tall, "
              f"{len(sockets)} sockets, finishes {sorted(slots)}")


def studio(name):
    scene = bpy.context.scene
    objects = bpy.data.objects
    if scene.camera is None:
        scene.world = bpy.data.worlds.new("Workshop")
        scene.world.use_nodes = True
        background = scene.world.node_tree.nodes["Background"]
        background.inputs[0].default_value = (0.42, 0.48, 0.56, 1)
        background.inputs[1].default_value = 0.5
        for location, energy, color in (((4, -6, 5.5), 2600, (1.0, 0.9, 0.8)), ((-3.75, -3.75, 3), 1000, (0.75, 0.86, 1.0)),
                                        ((3, 5.5, 2.5), 1500, (0.8, 0.9, 1.0))):
            bpy.ops.object.light_add(type='AREA', location=location)
            light = bpy.context.object
            light.data.energy, light.data.size, light.data.color = energy, 4, color
            light.rotation_euler = (Vector((0.5, 0, 0)) - light.location).to_track_quat('-Z', 'Y').to_euler()
        bpy.ops.object.camera_add()
        scene.camera = bpy.context.object
    for other in WEAPONS:
        objects[other].hide_render = other != name
    camera = scene.camera
    camera.location = (3.1, -3.9, 1.55)
    camera.rotation_euler = (Vector((0.5, 0, -0.05)) - camera.location).to_track_quat('-Z', 'Y').to_euler()
    camera.data.lens = 62
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 24
    scene.cycles.use_denoising = True
    scene.view_settings.view_transform = 'AgX'
    scene.render.resolution_x, scene.render.resolution_y = 1100, 760
    scene.render.image_settings.file_format = 'PNG'
    scene.render.filepath = str(PREVIEW / (name + ".png"))
    bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview", action="store_true")
    options = parser.parse_args()
    build()
    verify()
    print("VERIFY PASSED")
    if options.preview:
        PREVIEW.mkdir(parents=True, exist_ok=True)
        for weapon in WEAPONS:
            studio(weapon)
