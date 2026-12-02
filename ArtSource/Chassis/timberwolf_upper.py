"""Upper-body armour for Timber Wolf proportion study 01 (assets/concepts/timberwolf-study-01).

    upper_parts(make, sockets, pivot) -> list of the parts it filled

`make(object_name, bone_name, region_name, **fit)` returns a build_chassis.Part. `sockets` maps every Muzzle_*
name from TimberWolfArsenal.h to its rest position in chassis centimetres (+X forward, +Y mech right, +Z up,
origin on the ground between the feet), and every port a fit can use to its own under "Region/Port label"
(TimberWolfMounts.h). `pivot` is the torso's yaw joint in the same space.

The stations are the native ones, and everything here is drawn in the design space the study was drawn in:
a design point p stands at p * SCALE + OFFSET, which puts the design eye on the native eye and every station
on its design position at two and a half times the size. All numbers below are design units unless they say
native.

The chassis carries no weapons. A station is where a shot leaves, and a weapon stands back from it by its own
length (ArtSource/Weapons), so each housing is built back from its stations to a face that carries an empty
mount: moving a station moves its housing, and nothing on the chassis stands ahead of a face. The housings
around the stations are provisional readings of the concept sheet.

The native arms hang beside the hips and the native legs reach 9.4 m, so the hull that rode above the study's
short legs is cut off level at FLOOR, where it clears the pelvis and the thighs at any torso yaw.
"""
import math

from mathutils import Vector

X, Y, Z = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))

# MWO 1.4.343.0 TBR-Prime in chassis centimetres (Artifacts/MWO-Geometry-1.4.343.0/timber-wolf-prime-scale.json):
# the pilot's eye, the heights the bare shoulder plates, the antenna and a loaded rack housing reach, the
# greatest width, and the skeleton's cockpit, shoulder and elbow pivots (the arms' are mirrored across Y).
EYE = Vector((277.71, 0, 1229.17))
NATIVE = {"shoulder plates": 1437.87, "antenna": 1558.16, "rack housing": 1571.20, "width": 1184.63}
COCKPIT = Vector((285.71, 0, 1229.17))
SHOULDER_JOINT = Vector((-170.07, 493.75, 1125.17))
ELBOW_JOINT = Vector((-174.63, 493.75, 854.40))
FLOOR = 940.0

SCALE = 2.5
DESIGN_EYE = Vector((135, 0, 690.4))
OFFSET = EYE - DESIGN_EYE * SCALE
FIT = dict(scale=SCALE, offset=OFFSET)
HULL = dict(FIT, floor=FLOOR)


def native(point):
    return Vector(point) * SCALE + OFFSET


def design(point):
    return (Vector(point) - OFFSET) / SCALE


def height(z):
    """A native height above the soles in design units."""
    return (z - OFFSET.z) / SCALE


SHOULDER = design(SHOULDER_JOINT)
ELBOW = design(ELBOW_JOINT)
DECK = height(FLOOR)
HALF_WIDTH = NATIVE["width"] / 2 / SCALE
# The jump jets are four fifths of the hull's scale, slung off the back of the shoulder blocks.
JET = dict(scale=2.0, offset=Vector((-222, 0, 96)))
JET_NOZZLE = Vector((-99, 71, 425))
# The antenna stands on the dorsal deck between the shoulder blocks. Nothing else comes this close to it (cm).
MAST = Vector((-80, 0, 647.4))
ANTENNA = native(MAST)
ANTENNA_CLEARANCE = 30.0


def joints(sign):
    """The pivots of one side's upper-body joints in chassis centimetres."""
    def side(point):
        return Vector((point[0], sign * point[1], point[2]))
    return {"Side": native(side((-30, 87, 670))), "Pod": native(side((-70, 127, 729))),
            "UpperArm": side(SHOULDER_JOINT), "Forearm": side(ELBOW_JOINT),
            "Exhaust": side(JET_NOZZLE) * JET["scale"] + JET["offset"]}


# One longitudinal surface from the dorsal deck to the nose. Each station is in chassis centimetres:
# forward X, half width at the window sill, belly Z, sill Z, roof Z. The measured head occupies
# only the forward windscreen. The aft glazing and the armor below the sill belong to the center torso.
HEAD_BOUNDS = ((253.87, -123.59, 1161.31), (460.37, 123.59, 1273.48))
CAB = (
    (-170, 128, 948, 1137, 1280), (-70, 168, 940, 1170, 1332),
    (25, 174, 940, 1187, 1344), (120, 163, 947, 1192, 1327),
    (194, 144, 971, 1188, 1304), (253.87, 123.59, 1002, 1182, 1272.5),
    (332, 116, 1046, 1171, 1261), (394, 100, 1090, 1164, 1246),
    (432, 71, 1121, 1161.31, 1227), (452, 44, 1141, 1163, 1205),
    (460.37, 22, 1154, 1166, 1185),
)
CAB_SIDES = 12
WINDSCREEN_START = next(i for i, station in enumerate(CAB) if station[0] == HEAD_BOUNDS[0][0])
# Upper sectors at each station run from the right sill over the crown to the left sill.
CAB_GLAZING = ((), (), (2, 3), (1, 2, 3, 4), range(6), range(6), range(6), range(6), (1, 2, 3, 4), ())

# Launcher bays take the full rack about each LRM station: a cartridge 44.5 by 28.5 either side of the
# station, whose lips stand RACK_LIP behind the rack's own origin and so on the station.
BAY_HALF_WIDTH, BAY_HALF_HEIGHT = 45.0, 29.0
RACK_LIP = 6.0
POD_HALF_WIDTH = 50.5
POD_TOP = height(NATIVE["rack housing"]) - 1.4   # Under the top plate, which reaches the native height.
POD_BELOW_GRID = 42.0
POD_LENGTH = 164.0
HOOD_SETBACK = 2.0      # The hood rim sits this far behind a rack's origin.
BAY_DEPTH = 11.0        # The launcher bay floor sits this far behind the hood rim.

# Mounts: how far a housing face sits behind the stations it serves, and the bezel radius it carries there.
# The shortest weapon reaches 35 cm back to its seat; a longer one buries the difference in the housing.
ARM_FACE, ARM_MOUNT = 34.6, 12.0
CHIN_FACE, CHIN_MOUNT = 15.4, 10.5
CHEEK_FACE, CHEEK_MOUNT = 34.6, 11.0
SIDE_FACE, SIDE_MOUNT = 45.0, 11.0
BAY_MOUNT = 7.0
# A torso cassette is 14 deep behind its lips and stands most of that off the face it fits. Its box is drawn
# close around the native mouths (ArtSource/Weapons): the fifteen-tube one reaches 36 above its station and
# 48 below, and the inner one 26 either side and 18 up and down.
INNER_FACE = 9.5
CASSETTE_15_UP, CASSETTE_15_DOWN = 36.0, 48.5
CASSETTE_INNER = (22.0, 16.0)
# The dorsal mount's own mast: its foot sits this far behind and below where its shots leave.
DORSAL_FOOT, DORSAL_DROP, DORSAL_SEAT = 22.0, 61.0, 14.5


def cab_ring(x, beam, belly, sill, roof):
    def curve(value):
        return math.copysign(abs(value) ** (2 / 2.6), value)

    ring = []
    for i in range(CAB_SIDES):
        angle = math.tau * i / CAB_SIDES
        side, rise = curve(math.cos(angle)), curve(math.sin(angle))
        z = sill + rise * (roof - sill if rise >= 0 else sill - belly)
        ring.append(Vector((x, beam * side, z)))
    return ring


def octagon(x, cy, cz, hy, hz, cut):
    return [Vector((x, cy + a, cz + b)) for a, b in (
        (hy, hz - cut), (hy - cut, hz), (-hy + cut, hz), (-hy, hz - cut),
        (-hy, -hz + cut), (-hy + cut, -hz), (hy - cut, -hz), (hy, -hz + cut))]


def launcher_hood(part, outer_back, outer_front, inner_front, inner_back):
    """Wrap the recognition band over the top bevel and front brow of the launcher."""
    loops = (outer_back, outer_front, inner_front, inner_back)
    count = len(outer_back)
    first = part.add([p for loop in loops for p in loop])
    for k in range(4):
        lo, hi = first + k * count, first + ((k + 1) % 4) * count
        for i in range(count):
            j = (i + 1) % count
            brow = k in (0, 1) and i in (0, 1, 2)
            part.face((lo + i, lo + j, hi + j, hi + i), "Amber" if brow else "Armor")


def centroid(points):
    return sum(points, Vector()) / len(points)


def rib(part, a, b, outward, half_width, lift, half_height, material):
    """Raised bar from a to b standing `lift` off the surface along `outward`."""
    along = (b - a).normalized()
    normal = (outward - along * outward.dot(along)).normalized()
    part.block((a + b) / 2 + normal * lift, (half_width, half_height, (b - a).length / 2 + half_width * 0.5),
               material, 0.6, (normal.cross(along), normal, along))


def plate(part, centre, out, half_x, half_z, thickness, material, chamfer=2.6, corner=6.0):
    """Armour plate on a housing side: seated 0.5 cm into the face at `centre`, with clipped corners
    and edges chamfered in toward a smaller outer face."""
    def outline(offset, inset):
        hx, hz, cut = half_x - inset, half_z - inset, max(1.0, corner - inset * 0.4)
        return [centre + out * offset + X * a + Z * b for a, b in (
            (hx, hz - cut), (hx - cut, hz), (-hx + cut, hz), (-hx, hz - cut),
            (-hx, -hz + cut), (-hx + cut, -hz), (hx - cut, -hz), (hx, -hz + cut))]
    edge = min(chamfer, thickness * 0.75)
    part.loft([outline(-0.5, 0), outline(thickness - edge, 0), outline(thickness, edge)], material)


def mount(part, socket, face, radius):
    """An empty weapon station: a steel bezel standing off the housing face `face` cm behind the socket,
    around the dark well a weapon seats in and the lit contact it plugs onto."""
    part.annulus(socket - X * (face + 0.8), socket - X * (face - 1.6), radius, radius - 1.8, "Steel", 24)
    part.cylinder(socket - X * (face + 0.6), socket - X * (face - 0.4), radius - 1.7, "Seal", 20, bevel=0)
    part.cylinder(socket - X * (face - 0.2), socket - X * (face - 0.9), radius * 0.16, "Signal", 10, bevel=0.1)


def torso(make, sockets, pivot):
    core = make("Torso_Core", "Torso", "Hull", **HULL)
    # The aft body the cab grows out of.
    core.section_loft("x", [(-112, 0, 548, 58, 52, 18), (-92, 0, 556, 84, 76, 22), (-30, 0, 560, 94, 84, 24),
                            (25, 0, 558, 84, 78, 22), (50, 0, 552, 62, 62, 18)], "Armor")

    waist = make("Torso_Waist", "Torso", "Hull", **FIT)
    # The belly pan that closes the hull, and under it the race that turns on the pelvis ring about the yaw joint.
    axis = Vector((design(pivot).x, 0, DECK))
    waist.section_loft("x", [(-110, 0, DECK - 1.2, 72, 2.4, 1.2), (-76, 0, DECK - 1.2, 124, 2.4, 1.2),
                             (35, 0, DECK - 1.2, 124, 2.4, 1.2), (69, 0, DECK + 0.4, 78, 2.4, 1.2),
                             (89, 0, DECK + 4, 35, 2.4, 1.2)], "Frame")
    waist.cylinder(axis - Z * 6.5, axis + Z * 3, 56, "Steel", 32)
    waist.cylinder(axis - Z * 4.5, axis - Z * 1.5, 60, "Seal", 32)

    aft = make("Torso_AftArmor", "Torso", "Hull", **HULL)
    # Dorsal deck, tail plate and two shoulder-blade plates over the aft body.
    aft.block((-58, 0, 639.5), (30, 28, 6), "Ceramic", 2)
    aft.block((-58, 0, 646.2), (22, 18, 1.2), "Amber", 0.5)
    aft.block((-113.2, 0, 548), (1.6, 40, 34), "Ceramic", 0.8)
    for side in (-1, 1):
        lean = Vector((0, side * 0.42, 0.91)).normalized()
        aft.block((-60, side * 62, 632), (30, 20, 3), "Ceramic", 1.2, (X, lean.cross(X), lean))
        aft.block((-88, side * 74, 520), (16, 6, 30), "Armor", 3)

    # The antenna: a whip on a steel foot, up to the native height.
    antenna = make("Torso_Antenna", "Torso", "Hull", **FIT)
    antenna.cylinder(MAST - Z * 0.4, MAST + Z * 4, 2.2, "Steel", 12)
    antenna.cylinder(MAST + Z * 3.5, Vector((MAST.x, MAST.y, height(NATIVE["antenna"]))), 0.9, "Frame", 8, bevel=0.2)

    chin = make("Mount_CT", "Torso", "Hull", **FIT)
    muzzle = sockets["Muzzle_CT_MG"]
    # Nose station: a housing that rises out of the windscreen spine for the chin gun or laser.
    face = muzzle.x - CHIN_FACE
    chin.section_loft("x", [(face - 40, muzzle.y, muzzle.z - 6, 12, 14, 5), (face - 8, muzzle.y, muzzle.z, 14, 15, 5),
                            (face, muzzle.y, muzzle.z, 13, 14, 5)], "Armor")
    chin.block((face - 14, muzzle.y, muzzle.z + 15.6), (10, 8, 1.0), "Ceramic", 0.5)
    mount(chin, muzzle, CHIN_FACE, CHIN_MOUNT)
    return [core, waist, aft, antenna, chin]


def cab(make):
    fairing = make("Cab_Fairing", "CabFairing", "Hull")
    rear_glass = make("Cab_AftGlazing", "CabFairing", "Hull")
    head = make("Head_Shell", "Cockpit", "Cockpit")
    windscreen = make("Head_Canopy", "Cockpit", "Cockpit")
    rings = [cab_ring(*station) for station in CAB]
    half = CAB_SIDES // 2

    # The three solids share their edges. There is no second body or support beam behind the glass.
    fairing.loft(rings[:WINDSCREEN_START + 1], "Frame")
    front = rings[WINDSCREEN_START:]
    fairing.loft([r[half:] + [r[0]] for r in front], "Frame")
    head.loft([r[:half + 1] for r in front], "Seal")

    for segment, (a, b) in enumerate(zip(rings, rings[1:])):
        middle = (centroid(a) + centroid(b)) / 2
        glazing = CAB_GLAZING[segment]
        glass_part = windscreen if segment >= WINDSCREEN_START else rear_glass
        for sector in range(CAB_SIDES):
            end = (sector + 1) % CAB_SIDES
            quad = [a[sector], a[end], b[end], b[sector]]
            outward = centroid(quad) - middle
            front_window = segment >= WINDSCREEN_START and sector < half
            if sector in glazing:
                glass_part.panel(quad, "Glass", 1.25, 0.15, 0.85, outward)
            else:
                part = head if front_window else fairing
                # The light cheek rail runs directly below the window. A darker keel turns under the nose.
                rail = sector in (half, CAB_SIDES - 1) and segment >= 2
                brow = segment == 1 and sector in (2, 3)
                part.panel(quad, "Ceramic" if rail or brow else "Armor", 2.1, 0.15, 1.3, outward)

        if glazing:
            crown = half // 2
            rib(glass_part, a[crown], b[crown], Z, 1.65, 0.8, 0.75, "Frame")
        # The two main bows follow the surface. Finer pane joints use the recessed gasket beneath the glass.
        if segment in (3, 6):
            for sector in glazing:
                rib(glass_part, b[sector], b[sector + 1], (b[sector] + b[sector + 1]) / 2 - centroid(b),
                    1.65, 0.8, 0.75, "Frame")
    return [fairing, rear_glass, head, windscreen]


def side_torso(make, sockets, side):
    name = "L" if side < 0 else "R"
    region = "LeftTorso" if side < 0 else "RightTorso"
    shoulder = Vector((SHOULDER.x, side * SHOULDER.y, SHOULDER.z))

    cheek = make(f"Side_{name}", f"Side_{name}", region, **HULL)
    # Cheek block flanking the cab, stepped front plates, the pod pylon, and the trunnion that reaches out
    # to the shoulder drum.
    cheek.section_loft("x", [(-84, side * 98, 552, 22, 42, 12), (-62, side * 101, 556, 27, 52, 14),
                             (40, side * 101, 554, 27, 50, 14), (68, side * 95, 548, 22, 40, 12),
                             (82, side * 90, 544, 14, 26, 8)], "Armor")
    cheek.block((-12, side * 128.8, 556), (44, 1.4, 34), "Ceramic", 0.6)
    cheek.block((30, side * 104, 606.5), (30, 18, 2.2), "Ceramic", 1.0)
    cheek.block((62, side * 99, 520), (14, 20, 12), "Armor", 3)
    cheek.block((84.5, side * 90, 544), (1.6, 9, 17), "Frame", 0.6)
    cheek.block((shoulder.x, side * 124, shoulder.z - 2), (26, 7, 22), "Frame", 3)
    cheek.cylinder((shoulder.x, side * 120, shoulder.z), (shoulder.x, side * (SHOULDER.y - 24), shoulder.z), 19, "Steel", 24)
    cheek.block((-12, side * 120, 612), (36, 12, 9), "Frame", 3)
    cheek.block((-52, side * 118, 600), (10, 10, 16), "Frame", 3)
    return [cheek, shoulder_block(make, sockets, side), cheek_adapter(make, sockets, side), launcher_pod(make, sockets, side)]


def shoulder_block(make, sockets, side):
    """The upper side torso behind the cab: an outer block whose face takes the side guns and a torso rack, and
    a taller inner block set back for the inner rack, with the dorsal seat on its roof. The outer block stays
    under the fire of the high shoulder pod, and steps down inboard to stay under the inner rack's."""
    name = "L" if side < 0 else "R"
    region = "LeftTorso" if side < 0 else "RightTorso"
    low_gun, high_gun, rack15, rack6, inner = (sockets[f"{region}/{label}"] for label in (
        "Side torso", "Upper side torso", "Torso rack, 15 tubes", "Torso rack, 6 tubes", "Inner torso rack"))
    block = make(f"Shoulder_{name}", f"Side_{name}", region, **FIT)
    face = low_gun.x - SIDE_FACE
    block.section_loft("x", [(-108, side * 87, 668, 22, 56, 12), (-84, side * 87, 670, 29, 68, 14),
                             (face - 24, side * 87, 670, 29, 70, 12), (face, side * 87, 670, 28, 69, 10)], "Armor")
    block.section_loft("x", [(-100, side * 50, 664, 9, 50, 5), (face - 24, side * 50, 669, 10, 59, 6),
                             (face, side * 50, 669, 9, 58, 5)], "Armor")
    step = inner.x - INNER_FACE
    roof = inner.z + 17.8
    block.section_loft("x", [(-116, side * 37, roof - 66, 18, 56, 10), (-104, side * 37, roof - 61, 23, 61, 12),
                             (step - 20, side * 37, roof - 61, 23, 61, 12), (step, side * 37, roof - 61, 21, 59, 10)], "Armor")
    block.block((face - 60, side * 87, 740.8), (40, 20, 1.2), "Ceramic", 0.5)
    block.block((step - 62, side * 37, roof + 0.8), (40, 14, 1.1), "Ceramic", 0.5)
    plate(block, Vector((face - 40, side * 116, 690)), Y * side, 26, 40, 3.6, "Armor")
    plate(block, Vector((face - 102, side * 116, 698)), Y * side, 28, 32, 3.0, "Ceramic")
    # The shoulder plate on the outer block's roof, up to the native height. A carrier fits down over it.
    crest = height(NATIVE["shoulder plates"]) - 16.5
    block.section_loft("x", [(-146, side * 113, crest - 5.4, 19, 8, 5), (-128, side * 117, crest, 25, 16.5, 9),
                             (-30, side * 117, crest, 25, 16.5, 9), (-14, side * 113, crest - 5.4, 19, 8, 5)], "Armor")
    block.block((-79, side * 117, crest + 16.2), (34, 13, 0.3), "Ceramic", 0.2)

    for gun in (low_gun, high_gun):
        mount(block, gun, SIDE_FACE, SIDE_MOUNT)
    # Rack seats: a dark panel under each cassette and the contact it plugs onto. The outer face seats either
    # torso rack above its lower gun, and a fifteen-tube cassette covers the upper gun's mount. Its top row
    # stands above the roof, on a riser that stays inboard of the high shoulder pod's fire.
    riser = rack15.z + CASSETTE_15_UP + 1.5
    block.block((face - 15, side * 73, (riser + 733) / 2), (15, 11, (riser - 733) / 2), "Armor", 3)
    top, bottom = riser - 3, max(rack15.z - CASSETTE_15_DOWN, high_gun.z + SIDE_MOUNT + 1.5)
    block.block((face + 0.2, side * 73, (top + bottom) / 2), (0.6, 10, (top - bottom) / 2), "Seal", 0.3)
    block.block((face + 0.2, side * 82, (733 + bottom) / 2), (0.6, 22, (733 - bottom) / 2), "Seal", 0.3)
    block.block((step + 0.2, inner.y, inner.z), (0.6, CASSETTE_INNER[0], CASSETTE_INNER[1]), "Seal", 0.3)
    for seat, x in ((rack15, face), (inner, step)):
        block.cylinder(Vector((x + 0.6, seat.y, seat.z)), Vector((x + 1.5, seat.y, seat.z)), 2.4, "Signal", 12, bevel=0.1)

    dorsal = sockets.get(f"{region}/Dorsal mount")
    if dorsal:
        # The dorsal mount stands on its own mast, so the roof carries only the ring its foot bolts to.
        foot = Vector((dorsal.x - DORSAL_FOOT, dorsal.y, roof))
        assert abs(dorsal.z - DORSAL_DROP - roof) < 1.5, "the dorsal mast no longer reaches the roof"
        block.annulus(foot - Z * 0.8, foot + Z * 1.4, DORSAL_SEAT, DORSAL_SEAT - 1.8, "Steel", 24)
        block.cylinder(foot - Z * 0.6, foot + Z * 0.4, DORSAL_SEAT - 1.7, "Seal", 20, bevel=0)
        block.cylinder(foot + Z * 0.2, foot + Z * 0.9, 2.3, "Signal", 10, bevel=0.1)
    return block


def cheek_adapter(make, sockets, side):
    """The cockpit cheek station: a pod that rises out of the cab's shoulder beside the windscreen."""
    name = "L" if side < 0 else "R"
    region = "LeftTorso" if side < 0 else "RightTorso"
    station = sockets[f"{region}/Cockpit cheek"]
    # The station's socket rides the side torso joint, so its housing is bound there too.
    adapter = make(f"Mount_{name}T_Cheek", f"Side_{name}", region, **FIT)
    face = station.x - CHEEK_FACE
    adapter.section_loft("x", [(face - 48, station.y, station.z - 16, 11, 18, 5), (face - 24, station.y, station.z - 10, 13, 22, 6),
                               (face, station.y, station.z - 8, 13, 22, 6)], "Armor")
    adapter.block((face - 20, station.y, station.z + 14.6), (16, 9, 1.0), "Ceramic", 0.5)
    mount(adapter, station, CHEEK_FACE, CHEEK_MOUNT)
    return adapter


def launcher_pod(make, sockets, side):
    """The high shoulder pod. Its bay takes the full rack, or the three high lasers on mounts in its floor,
    the outermost of which stands beside where the rack would be."""
    name = "L" if side < 0 else "R"
    region = "LeftTorso" if side < 0 else "RightTorso"
    lasers = [sockets[f"{region}/High shoulder, {place}"] for place in ("inner", "middle", "outer")]
    # A rack's lips are on the station, so the rack itself and the hood built around it start ahead of it.
    lrm = sockets[f"Muzzle_{name}T_LRM20"] + X * RACK_LIP
    rim = lrm.x - HOOD_SETBACK
    top, bottom = POD_TOP, lrm.z - POD_BELOW_GRID
    cz, hz = (top + bottom) / 2, (top - bottom) / 2
    opening_y, opening_z = BAY_HALF_WIDTH, BAY_HALF_HEIGHT
    # Across the mech the housing and its bay run from the rack's inboard edge out past the last laser.
    inboard = abs(lrm.y) - opening_y
    outboard = max(abs(lrm.y) + opening_y, max(abs(laser.y) for laser in lasers) + BAY_MOUNT + 5.3)
    bay_y, bay_hy = side * (inboard + outboard) / 2, (outboard - inboard) / 2
    cy, hy = side * (inboard + outboard - 1.8) / 2, (outboard - inboard) / 2 + POD_HALF_WIDTH - opening_y - 0.9

    pod = make(f"Pod_{name}", f"Pod_{name}", region, **FIT)
    # Chamfered housing; the hood is one frame around the launcher bay.
    pod.loft([octagon(x, cy, z, hw, hh, cut) for x, z, hw, hh, cut in (
        (rim - POD_LENGTH, cz - 6, hy - 16, hz - 18, 12), (rim - POD_LENGTH + 22, cz, hy - 2, hz - 2, 13),
        (rim - 40, cz, hy, hz, 12), (rim - 12, cz, hy, hz, 12))], "Armor")
    launcher_hood(pod, octagon(rim - 16, cy, cz, hy, hz, 12), octagon(rim, cy, cz, hy - 1.5, hz - 1.5, 12),
           octagon(rim, bay_y, lrm.z, bay_hy, opening_z, 5), octagon(rim - 16, bay_y, lrm.z, bay_hy, opening_z, 5))
    # The bay: a dark floor, the two rails a rack rides and a mount for each laser.
    floor = rim - BAY_DEPTH
    pod.block((floor - 0.6, bay_y, lrm.z), (0.6, bay_hy - 0.4, opening_z - 0.4), "Seal", 0.3)
    for rail in (-1, 1):
        pod.block((floor + 0.6, lrm.y, lrm.z + rail * 20), (0.6, opening_y - 6, 1.6), "Frame", 0.3)
    for laser in lasers:
        mount(pod, laser, laser.x - floor, BAY_MOUNT)
    pod.block((rim - 52, cy + side * 6, top + 0.3), (32, hy - 19, 1.1), "Ceramic", 0.5)
    pod.block((rim - 112, cy - side * 8, top - 1.0), (24, hy - 23, 1.1), "Ceramic", 0.5)
    pod.block((rim - POD_LENGTH - 3, cy, cz - 6), (5, 24, hz - 22), "Frame", 2)
    # The shelf that carries the housing on the shoulder block's outer wall, and comes away with it.
    pod.block((rim - 74, side * (inboard + 38.5), bottom - 6), (38, 12, 8), "Frame", 3)
    # Both sides: a dark recessed backing shows as relief seams between large staggered plates.
    k = hz / 58
    for face in (1, -1):
        out = Y * side * face
        wall = Vector((rim, cy, cz)) + out * hy
        pod.block(wall + X * -80 + out * -0.3, (60, 0.9, hz - 14), "Frame", 0.4)
        plate(pod, wall + X * -41 + Z * 16 * k, out, 21, 28 * k, 4.4, "Armor")
        plate(pod, wall + X * -101.5 + Z * 25 * k - out * 0.8, out, 36.5, 19 * k, 3.0, "Ceramic")
        plate(pod, wall + X * -94.5 + Z * -20.5 * k - out * 0.8, out, 29.5, 23.5 * k, 3.6, "Armor")
        plate(pod, wall + X * -41 + Z * -29.5 * k, out, 21, 14.5 * k, 2.6, "Amber")
        # Vent recess in the corner the lower rear plate leaves open.
        for slat in range(4):
            pod.block(wall + X * -132.5 + Z * (-36 + slat * 10) * k + out * -0.9, (4.5, 1.0, 2.4 * k), "Seal", 0.4)
    return pod


def arm(make, sockets, side):
    name = "L" if side < 0 else "R"
    region = "LeftArm" if side < 0 else "RightArm"
    shoulder = Vector((SHOULDER.x, side * SHOULDER.y, SHOULDER.z))
    elbow = Vector((ELBOW.x, side * ELBOW.y, ELBOW.z))
    large = sockets[f"Muzzle_{name}A_ERLarge"]
    medium = sockets[f"Muzzle_{name}A_ERMedium"]
    out = Y * side

    upper = make(f"UpperArm_{name}", f"UpperArm_{name}", region, **FIT)
    # Shoulder drum on the trunnion, armoured strut to the elbow, and the elbow hub that shows either side.
    upper.cylinder(shoulder - out * 26, shoulder + out * 30, 23, "Steel", 28)
    upper.annulus(shoulder + out * 28, shoulder + out * 32, 24.5, 10, "Frame", 28)
    upper.cylinder(shoulder + out * 29, shoulder + out * 33.5, 8, "Steel", 14)
    upper.bar(shoulder, elbow, 11, 16, "Frame", 3)
    upper.taper(shoulder, elbow, [(0.14, 17, 22, 6), (0.5, 21, 26, 7), (0.88, 17, 22, 6)], "Armor")
    along = (elbow - shoulder).normalized()
    upper.block(shoulder.lerp(elbow, 0.5) + out * 26.6, (15, 1.3, 26), "Ceramic", 0.6, (along.cross(Y), Y, along))
    upper.cylinder(elbow - out * 31, elbow + out * 35, 26, "Steel", 28)
    upper.annulus(elbow + out * 33, elbow + out * 37.5, 27.5, 12, "Frame", 28)
    # The elbow cap is the widest point of the chassis.
    upper.cylinder(elbow + out * 34, elbow + out * (HALF_WIDTH - ELBOW.y), 9, "Steel", 14)

    cz = (large.z + medium.z) / 2
    hz = (large.z - medium.z) / 2 + ARM_MOUNT + 5
    y = large.y
    face = large.x - ARM_FACE
    forearm = make(f"Forearm_{name}", f"Forearm_{name}", region, **FIT)
    # Gun housing carried forward off the outer end of the elbow, with both stations on its muzzle block.
    forearm.loft([octagon(x, y, z, hw, hh, cut) for x, z, hw, hh, cut in (
        (elbow.x + 10, cz - 20, 15, 20, 6), (elbow.x + 44, cz - 6, 24, hz - 2, 9),
        (face - 34, cz, 27, hz + 2, 10), (face - 8, cz, 25, hz, 9))], "Armor")
    forearm.block((face - 9, y, cz), (9, 23, hz - 1), "Frame", 3)
    forearm.block((face - 70, y, cz + hz + 2.9), (27, 16, 1.4), "Ceramic", 0.6)
    # Housing sides: relief backing, a forward plate with three vent slots and a staggered rear plate.
    for side_face in (1, -1):
        away = out * side_face
        wall = Vector((face, y, cz)) + away * 26.0
        forearm.block(wall + X * -76, (46, 0.9, hz - 9), "Frame", 0.4)
        plate(forearm, wall + X * -54 + Z * 3, away, 21, hz - 10, 4.0, "Armor")
        plate(forearm, wall + X * -101 + Z * -3, away, 20.5, hz - 11, 3.0, "Ceramic")
        for slot in (-9, 0, 9):
            forearm.block(wall + X * (-54 + slot) + Z * 5 + away * 4.1, (2.4, 0.7, hz - 21), "Seal", 0.4)

    for station in (large, medium):
        mount(forearm, station, ARM_FACE, ARM_MOUNT)
    return [upper, forearm]


def jets(make):
    """Twin jump jets behind the shoulder blocks, nozzles down at the level of the belly."""
    parts = []
    for sign, suffix in ((-1, "L"), (1, "R")):
        jet = make("Jump jet " + suffix, "Torso", "Hull", **JET)
        x, y, z = JET_NOZZLE.x, sign * JET_NOZZLE.y, JET_NOZZLE.z
        jet.section_loft("z", [(z + 4, x + 2, y, 19, 24, 7), (z + 27, x - 7, y, 27, 29, 9), (z + 81, x + 1, y, 33, 31, 10),
                               (z + 122, x + 13, y, 30, 29, 9), (z + 144, x + 20, y, 20, 21, 6)], "Frame")
        jet.section_loft("z", [(z + 33, x - 12, y, 23, 25, 7), (z + 51, x - 13, y, 28, 31, 9),
                               (z + 95, x - 5, y, 32, 32, 9), (z + 119, x + 3, y, 27, 28, 8)], "Armor")
        jet.annulus((x, y, z + 31), (x, y, z + 2), 22, 15, "Steel", 24)
        jet.annulus((x, y, z + 8), (x, y, z), 20, 14, "Seal", 24)
        parts.append(jet)
    return parts


def upper_parts(make, sockets, pivot):
    """Fill the torso, cab, head, side torsos, launcher pods, arms and jump jets; returns the parts in build order."""
    sockets = {key: design(value) for key, value in sockets.items()}
    parts = torso(make, sockets, pivot) + cab(make) + jets(make)
    for side in (-1, 1):
        parts += side_torso(make, sockets, side)
        parts += arm(make, sockets, side)
    return parts
