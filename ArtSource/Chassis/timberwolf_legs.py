"""Rigid pelvis and reverse-kneed legs in the Timber Wolf bind pose.

The shapes are given in the design space they were drawn in, where the hip axis stands 366 high. One scale
takes that to the native pelvis, 834.69 cm above the soles, and the offset puts the pelvis joint on the native
origin, so the armour keeps its own proportions at the native height.

The hip, knee and ankle are the native skeleton's (MWO 1.4.343.0 Bip01 Thigh, Calf and Foot): the knee points
aft, and one long shank runs forward and down from it to the ankle. The hock is this rig's own joint part way
down that shank.
"""

from mathutils import Vector

X = Vector((1, 0, 0))
Y = Vector((0, 1, 0))
Z = Vector((0, 0, 1))

HIP_AXIS = Vector((-12, 0, 366))
SCALE = 834.69 / HIP_AXIS.z
OFFSET = Vector((-HIP_AXIS.x * SCALE, 0, 0))
FIT = dict(scale=SCALE, offset=OFFSET)


def native(point):
    return Vector(point) * SCALE + OFFSET


def design(point):
    return (Vector(point) - OFFSET) / SCALE


PELVIS = native(HIP_AXIS)
# The native scan targets on each knee (target06 and target07). The game aims at them, so they are inside the leg.
SCAN_TARGETS = {"L": Vector((-192.958, -250.34, 562.51)), "R": Vector((-193.73, 307.639, 548.28))}


def joints(side):
    """Native left and right pivots in centimetres. The auxiliary hock divides the long calf."""
    hip = Vector((0., side * 288.514, 834.686))
    knee = Vector((-227.175, -289.601 if side < 0 else 287.428, 570.684))
    ankle = Vector((60., -288.515 if side < 0 else 288.514, 140. if side < 0 else 140.001))
    return hip, knee, knee.lerp(ankle, .55), ankle


def lower_parts(make, pivot):
    """`pivot` is the torso's yaw joint in chassis centimetres. The carriage ends in the ring it turns on."""
    yaw = (pivot.x - OFFSET.x) / SCALE
    pelvis = make("Pelvis carriage", "Pelvis", "Hull", **FIT)
    pelvis.section_loft(
        "z",
        [(320, -5, 0, 46, 49, 18), (336, -10, 0, 60, 66, 18), (370, -17, 0, 59, 74, 18), (395, yaw, 0, 45, 66, 15)],
        "Frame",
    )
    pelvis.cylinder((-12, -104, 363), (-12, 104, 363), 32, "Steel", 32)
    pelvis.cylinder((yaw, 0, 379), (yaw, 0, 410), 51, "Seal", 32)
    pelvis.section_loft("x", [(24, 0, 352, 44, 28, 10), (46, 0, 352, 42, 30, 10), (63, 0, 347, 34, 20, 7)], "Armor")
    pelvis.section_loft(
        "z",
        [(300, 16, 0, 23, 26, 7), (312, 22, 0, 29, 31, 9), (341, 21, 0, 31, 33, 9), (357, 16, 0, 28, 29, 8)],
        "Armor",
    )
    for sign in (-1, 1):
        pelvis.section_loft(
            "z",
            [
                (323, -9, sign * 72, 28, 16, 7),
                (333, -8, sign * 76, 33, 19, 8),
                (371, -12, sign * 80, 35, 20, 8),
                (383, -15, sign * 79, 26, 19, 7),
            ],
            "Armor",
        )
    for side, suffix, label in [(-1, "L", "LeftLeg"), (1, "R", "RightLeg")]:
        hip, knee, hock, ankle = (design(joint) for joint in joints(side))
        out = Y * side

        def ahead(a, b):
            """The front of the limb from a to b: square to it, in the plane it swings in."""
            return (b - a).normalized().cross(Y)

        def hinge(part, at, r, w):
            part.cylinder(at - out * w, at + out * w, r, "Frame", 32)
            part.cylinder(at + out * (w - 1), at + out * (w + 3.5), r * 0.84, "Steel", 28)
            part.cylinder(at + out * (w + 3), at + out * (w + 5), r * 0.55, "Seal", 24)
            part.cylinder(at + out * (w + 4.5), at + out * (w + 6), r * 0.32, "Steel", 16)
            bolts = [at + out * (w + 3.5) + u * r * 0.68 for u in (X, -X, Z, -Z)]
            part.bolts(bolts, out, 1.8, 0.7)

        def plate(part, a, b, stations, front_cut, front_paint):
            along = (b - a).normalized()
            lateral = (Y - along * Y.dot(along)).normalized()
            forward = along.cross(lateral).normalized()
            # The exposed side of the two central stations carries a separate angular plate.
            t1, hd1, hw1, cut1 = stations[1]
            t2, hd2, hw2, cut2 = stations[2]
            a1 = a.lerp(b, t1) + out * (hw1 + 0.4)
            a2 = a.lerp(b, t2) + out * (hw2 + 0.4)
            outer = [
                a1 + forward * (hd1 - cut1),
                a1 - forward * (hd1 - cut1),
                a2 - forward * (hd2 - cut2),
                a2 + forward * (hd2 - cut2),
            ]
            part.panel(outer, "Frame", 1.3, 0.15, 2.2, out)
            part.panel(outer, "Armor", 3.4, 1.9, 2.8, out)
            # A raised bevelled pilaster follows the shank, with a dark rail visible behind it.
            part.taper(a, b, stations, "Armor")
            p = a.lerp(b, 0.49)
            part.block(
                p + forward * front_cut,
                (2.5, stations[1][2] * 0.73, (b - a).length * 0.24),
                front_paint,
                2.2,
                (forward, lateral, along),
            )

        thigh = make("Thigh " + suffix, "Thigh_" + suffix, label, **FIT)
        hinge(thigh, hip, 29, 30)
        thigh.bar(hip, knee, 15, 26, "Frame", 3)
        plate(
            thigh,
            hip,
            knee,
            [(0.10, 28, 38, 9), (0.27, 40, 41, 13), (0.65, 44, 42, 14), (0.88, 37, 35, 12), (0.99, 25, 26, 9)],
            42,
            "Ceramic",
        )
        thigh.stripes(knee + Vector((-17, side * 30, 1)), X, Z, out, 24, 5)
        front = ahead(hip, knee)
        thigh.piston(hip - front * 26 - out * 14, knee - front * 29 - out * 14, 8, 4)
        shin = make("Shin " + suffix, "Shin_" + suffix, label, **FIT)
        hinge(shin, knee, 24, 29)
        shin.bar(knee, hock, 17, 23, "Frame", 3)
        # The knee stands aft of the hip, and bare twin actuators run down the front of the shank from it.
        shin.taper(knee, hock, [(0.11, 18, 24, 7), (0.32, 21, 27, 8), (0.72, 21, 22, 8), (0.91, 16, 21, 6)], "Frame")
        shin.taper(knee, hock, [(0.47, 21, 26, 7), (0.58, 26, 30, 9), (0.80, 26, 29, 8), (0.93, 19, 22, 7)], "Armor")
        front = ahead(knee, ankle)
        for off in (-14, 14):
            shin.piston(knee.lerp(hock, 0.08) + front * 22 + Y * off, hock + front * 12 + Y * off, 6.3, 3.8)
        hock_link = make("Hock link " + suffix, "Hock_" + suffix, label, **FIT)
        hinge(hock_link, hock, 23.5, 26)
        hock_link.bar(hock, ankle, 15, 21, "Frame", 3)
        plate(
            hock_link,
            hock,
            ankle,
            [(0.09, 23, 27, 8), (0.26, 30, 35, 10), (0.69, 35, 37, 11), (0.87, 28, 31, 8), (0.99, 17, 21, 6)],
            33,
            "Amber" if side < 0 else "Ceramic",
        )
        hock_link.piston(hock - front * 19, ankle - front * 22, 6, 3.5)
        foot = make("Foot " + suffix, "Foot_" + suffix, label, **FIT)
        hinge(foot, ankle, 15, 24)
        x, y = ankle.x, ankle.y
        # The foot was drawn under an ankle 48 high. Its housing rises with the native ankle; its sole stays down.
        lift = ankle.z - 48
        foot.section_loft(
            "z",
            [(7, x - 5, y, 40, 35, 10), (16, x - 2, y, 44, 38, 10), (32 + lift / 2, x - 5, y, 36, 32, 9),
             (45 + lift, x, y, 23, 24, 7)],
            "Frame",
        )
        for toe, reach, width in [(-1, 80, 17), (0, 96, 19), (1, 80, 17)]:
            a = y + toe * 31
            foot.section_loft(
                "x",
                [
                    (x + 6, a, 19, width, 14, 5),
                    (x + 25, a + toe * 5, 27, width + 2, 22, 7),
                    (x + reach - 13, a + toe * 12, 17, width, 13, 4),
                    (x + reach, a + toe * 13, 10, width - 3, 7, 3),
                ],
                "Ceramic" if toe == 0 else "Armor",
            )
            foot.block((x + (reach + 12) / 2, a + toe * 9, 3), ((reach - 12) / 2, width - 1, 3), "Seal", 1.5)
        foot.section_loft(
            "z",
            [
                (28, x - 10, y, 31, 25, 8),
                (38 + lift / 2, x - 8, y, 34, 27, 8),
                (54 + lift, x - 11, y, 24, 22, 6),
                (58 + lift, x - 12, y, 19, 18, 5),
            ],
            "Armor",
        )
        foot.section_loft(
            "x", [(x - 67, y, 10, 18, 7, 4), (x - 53, y, 18, 23, 13, 6), (x - 23, y, 19, 24, 14, 6)], "Armor"
        )
        foot.block((x - 45, y, 3), (22, 19, 3), "Seal", 1.4)
