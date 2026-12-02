"""Three cosmetic AS7-D field refits. Coordinates are in the factory bind frame, metres."""

import numpy as np

from geometry import Assembly, unit


def bend_stations(stations):
    """Fair the spine between control sections; keep all authored thickness extrema."""
    rows = np.asarray(stations, dtype=float)
    xyz = rows[:, :3]
    lengths = np.linalg.norm(np.diff(xyz, axis=0), axis=1)
    tangents = np.gradient(xyz, np.r_[0.0, np.cumsum(lengths)], axis=0)
    samples = []
    for i, length in enumerate(lengths):
        steps = int(np.clip(np.ceil(length / 0.23), 1, 6))
        for u in np.arange(steps) / steps:
            row = (1 - u) * rows[i] + u * rows[i + 1]
            # Chord plus cubic Hermite correction avoids hard silhouette breaks on large bent plates.
            chord = xyz[i + 1] - xyz[i]
            row[:3] += (
                0.84
                * u
                * (1 - u)
                * (
                    (1 - u) * (length * tangents[i] - chord)
                    + u * (chord - length * tangents[i + 1])
                )
            )
            samples.append(row)
    return np.vstack([samples, rows[-1]])


def forging(g, name, stations, face, main, edge="EdgeSteel"):
    """Bent die-forged plate with a blunt spine and a narrow chamfer along each edge.

    Each station defines its centre, half-width and half-thickness. The section
    turns with the centreline so hooks and pointed arches keep their thickness.
    """
    stations = bend_stations(stations)
    xyz = stations[:, :3]
    rings = []
    section = [
        (-1, -0.38),
        (-0.84, -1),
        (0.84, -1),
        (1, -0.38),
        (1, 0.36),
        (0.82, 0.91),
        (0, 1.13),
        (-0.82, 0.91),
        (-1, 0.36),
    ]
    for i, (_, _, _, w, d) in enumerate(stations):
        tangent = unit(xyz[min(i + 1, len(xyz) - 1)] - xyz[max(0, i - 1)])
        across = unit(np.cross(tangent, face))
        normal = unit(np.cross(across, tangent))
        rings.append([xyz[i] + x * w * across + y * d * normal for x, y in section])
    g.skin(
        name,
        rings,
        main,
        smooth=True,
        edge=lambda band, j: edge if j in (3, 8) else main,
    )


def mirror(stations, side):
    return [(side * x, y, z, w, d) for x, y, z, w, d in stations]


def hood(g, gothic=False):
    # Three stepped vaults; the face opening stays hollow all the way to the eyes.
    g.on("Cockpit", 0)
    for s in (-1, 1):
        for k in range(3):
            y = 2.32 - k * 0.78
            z = 0.38 if gothic else 0.0
            arch = [
                (1.63, y - 0.32, 15.28, 0.29, 0.50),
                (1.85, y - 0.20, 16.44, 0.31, 0.52),
                (1.64, y + 0.01, 17.57, 0.33, 0.55),
                (1.05, y + 0.15, 18.39 + z, 0.34, 0.59),
                (0.42, y + 0.32, 18.82 + z, 0.32, 0.62),
                (0.02, y + 0.37, 19.02 + z, 0.20, 0.61),
            ]
            forging(
                g,
                "Vaulted cowl lamina",
                mirror(arch, s),
                (0, 1, 0),
                "Mantle",
                "Trim" if gothic else "Underplate",
            )
        lip = [
            (1.69, 2.67, 15.40, 0.085, 0.09),
            (1.88, 2.80, 16.46, 0.11, 0.10),
            (1.67, 2.98, 17.54, 0.115, 0.11),
            (1.07, 3.12, 18.39 + z, 0.10, 0.12),
            (0.40, 3.30, 18.81 + z, 0.095, 0.10),
            (0.02, 3.36, 18.99 + z, 0.08, 0.08),
        ]
        forging(g, "Cowl lip", mirror(lip, s), (0, 1, 0), "Trim")
        # Two brow leaves lean toward the centre, below the upper arch.
        forging(
            g,
            "Brow plate",
            mirror(
                [
                    (1.36, 1.93, 17.15, 0.21, 0.15),
                    (0.97, 2.22, 17.21, 0.17, 0.19),
                    (0.37, 2.42, 16.94, 0.095, 0.13),
                    (0.19, 2.49, 16.89, 0.035, 0.05),
                ],
                s,
            ),
            (0, 1, 0),
            "Mantle",
            "Trim",
        )


def ribs(g, count, thickness, finish):
    g.on("Torso", 0)
    for s in (-1, 1):
        for i in range(count):
            z = 13.64 + (0.49 if count <= 4 else 0.37) * i
            length = 1 + (0.06 * i)
            profile = [
                (0.18, 2.88, z - 0.045, 0.085, 0.10),
                (0.54, 2.99, z + 0.015, 0.16, 0.14),
                (1.12, 2.90, z + 0.25, 0.19, 0.17),
                (1.72 * length, 2.56, z + 0.53, 0.22, 0.19),
                (2.28 * length, 1.90, z + 0.79, 0.24, 0.20),
                (2.53 * length, 1.19, z + 0.87, 0.14, 0.13),
            ]
            forging(
                g,
                "Overlapping costal plate",
                mirror(
                    [
                        (
                            x if s > 0 else min(x, 1.45) + 0.29 * max(x - 1.45, 0),
                            y,
                            v,
                            w * thickness,
                            d * thickness,
                        )
                        for x, y, v, w, d in profile
                    ],
                    s,
                ),
                (0, 1, 0),
                finish,
                "Trim",
            )
    forging(
        g,
        "Central sternum casting",
        [
            (0, 2.94, 13.47, 0.09, 0.12),
            (0, 3.03, 13.83, 0.24, 0.21),
            (0, 2.98, 14.63, 0.23, 0.25),
            (0, 2.73, 15.26, 0.15, 0.18),
        ],
        (0, 1, 0),
        "Mantle",
    )


def hands_and_legs(g, style):
    for s, side in ((-1, "L"), (1, "R")):
        g.on("Forearm_" + side, 2 if s < 0 else 3)
        for k in range(4):
            x = 5.25 + 0.38 * k
            advance = 0.12 if k in (1, 2) else -0.05
            # Each finger sits on the native fist; the two knuckles turn into a hooked tip.
            finger = [
                (x, 1.80, 13.66, 0.16, 0.14),
                (x, 2.46, 13.69, 0.18, 0.16),
                (x, 2.94 + advance, 13.54, 0.17, 0.17),
                (x, 3.24 + advance, 13.22, 0.15, 0.17),
                (x, 3.32 + advance, 12.94, 0.12, 0.11),
                (x, 3.24 + advance, 12.76, 0.048, 0.048),
            ]
            forging(
                g,
                "Finger under-glove",
                mirror(finger, s),
                (1, 0, 0),
                "Gasket",
                "Gasket",
            )
            for j, (start, stop) in enumerate(((0, 2), (2, 3), (3, 5))):
                # A visible articulation gap separates the three overlapping knuckle shells.
                segment = np.array(finger[start : stop + 1], dtype=float)
                delta = segment[-1, :3] - segment[0, :3]
                segment[0, :3] += delta * 0.09
                segment[-1, :3] -= delta * 0.08
                segment[:, 1] += 0.075 * j
                segment[:, 2] += 0.135 / (j + 1)
                segment[:, 3:] *= 1.15
                forging(
                    g,
                    "Finger armor segment",
                    mirror(segment, s),
                    (1, 0, 0),
                    "Trim" if style == "Harbinger" and j == 0 else "Mantle",
                    "EdgeSteel",
                )
        g.on("Shin_" + side, 4 if s < 0 else 5)
        greave = [
            (3.51, 1.44, 5.72, 0.23, 0.15),
            (3.46, 1.63, 5.36, 0.62, 0.28),
            (3.47, 1.85, 4.82, 0.65, 0.33),
            (3.55, 1.73, 4.20, 0.49, 0.28),
            (3.62, 1.49, 3.35, 0.28, 0.19),
            (3.68, 1.24, 2.65, 0.065, 0.065),
        ]
        forging(g, "Long greave keel", mirror(greave, s), (0, 1, 0), "Mantle", "Trim")


def deathbringer(g):
    from executioner import executioner

    executioner(g)
    ribs(g, 4, 0.92, "Underplate")
    for s in (-1, 1):
        g.on("Torso", 0)
        extend = 0.55 if s > 0 else 0.0
        # A convex, unbroken outer edge; the inside of each sweep ends in a falling hook.
        hook = [
            (2.86, -0.31, 17.22, 0.55, 0.28),
            (3.65, -0.43, 17.85, 0.72, 0.39),
            (4.60, -0.72, 18.52, 0.78, 0.45),
            (5.64, -1.05, 18.89, 0.64, 0.37),
            (6.63, -1.53, 18.87, 0.49, 0.27),
            (7.36, -2.15, 18.39, 0.34, 0.18),
            (7.71 + extend, -2.73, 17.65, 0.20, 0.12),
            (7.75 + extend, -3.10, 16.84, 0.035, 0.038),
        ]
        forging(
            g, "Pauldron scythe casting", mirror(hook, s), (0, 1, 0), "Mantle", "Trim"
        )
        rear = [
            (3.55, -2.11, 17.24, 0.37, 0.30),
            (4.62, -2.47, 17.85, 0.52, 0.36),
            (5.70, -2.91, 18.19, 0.42, 0.24),
            (6.65, -3.48, 18.02, 0.28, 0.15),
            (7.12, -3.75, 17.49, 0.055, 0.05),
        ]
        forging(
            g,
            "Trailing pauldron leaf",
            mirror(rear, s),
            (0, 1, 0),
            "Mantle",
            "Underplate",
        )
        g.on("Thigh_L" if s < 0 else "Thigh_R", 4 if s < 0 else 5)
        for i in range(2):
            x = 2.87 + 0.73 * i
            forging(
                g,
                "Overlapping executioner tasset",
                mirror(
                    [
                        (x, 1.30, 9.80, 0.34, 0.20),
                        (x + 0.06, 1.58, 9.38, 0.52, 0.22),
                        (x + 0.23, 1.72, 8.44, 0.55, 0.18),
                        (x + 0.33, 1.62, 7.59, 0.43, 0.15),
                        (x + 0.45, 1.42, 6.66 + 0.31 * i, 0.17, 0.09),
                        (x + 0.49, 1.29, 6.39 + 0.35 * i, 0.04, 0.045),
                    ],
                    s,
                ),
                (0, 1, 0),
                "Mantle",
                "Underplate",
            )
    g.on("Torso", 0)
    for i in range(6):
        z = 11.8 + i * 0.78
        g.sections(
            "Articulated dorsal vertebra",
            "z",
            [
                (z, 0, -2.86, 0.36, 0.42),
                (z + 0.14, 0, -3.12, 0.68, 0.48),
                (z + 0.40, 0, -3.15, 0.71, 0.47),
                (z + 0.56, 0, -2.90, 0.49, 0.36),
            ],
            "Mantle",
            0.44,
        )


def exhaust(g, s, x, y, z, height, radius):
    axis = np.array([s * 0.14, -0.16, 1.0])
    base = np.array([s * x, y, z])
    top = base + height * axis
    g.cylinder("Armored flue", base, top, radius, "Mantle", 32, 0.78)
    for t in (0.26, 0.64, 0.91):
        q = base + t * height * axis
        g.cylinder(
            "Forged flue band", q, q + 0.13 * axis, radius * 1.10, "Trim", 32, 0.83
        )
    g.cylinder(
        "Recessed hot flue core",
        top - 0.35 * axis,
        top - 0.31 * axis,
        radius * 0.63,
        "Furnace",
        24,
    )


def hellforged(g):
    from atlas_foundry import firebox, stack_shields

    firebox(g)
    stack_shields(g)
    for s in (-1, 1):
        g.on("Torso", 0)
        exhaust(g, s, 2.15, -2.61, 15.72, 4.52, 0.56)
        exhaust(g, s, 3.47, -2.57, 15.39, 3.86, 0.39)
        for k in range(2):
            x = 4.55 + 0.9 * k
            forging(
                g,
                "Overlapping foundry shoulder shell",
                mirror(
                    [
                        (x, -2.48, 17.04, 0.54, 0.25),
                        (x + 0.09, -1.74, 17.79 + 0.22 * k, 0.71, 0.37),
                        (x + 0.17, -0.83, 18.08 + 0.19 * k, 0.77, 0.39),
                        (x + 0.26, 0.09, 17.91 + 0.14 * k, 0.75, 0.38),
                        (x + 0.37, 0.55, 17.20, 0.62, 0.29),
                        (x + 0.43, 0.66, 16.64, 0.38, 0.19),
                    ],
                    s,
                ),
                (1, 0, 0),
                "Mantle",
                "Underplate",
            )
        # Swept horn guards are bolted onto the shoulders; no head-mounted horns.
        horn = [
            (4.09, -0.87, 17.0, 0.60, 0.49),
            (4.64, -1.03, 17.77, 0.74, 0.57),
            (5.44, -1.11, 18.32, 0.59, 0.51),
            (6.11, -1.31, 18.91, 0.41, 0.35),
            (6.38, -1.48, 19.63, 0.25, 0.22),
            (6.32, -1.70, 20.22, 0.14, 0.13),
            (6.08, -1.87, 20.62, 0.04, 0.045),
        ]
        forging(g, "Heat shield horn", mirror(horn, s), (0, 1, 0), "Mantle", "Trim")
        for i in range(3):
            x = 4.40 + i * 0.43
            forging(
                g,
                "Pauldron cooling fin",
                mirror(
                    [
                        (x, -2.20, 17.29, 0.21, 0.12),
                        (x + 0.39, -2.31, 17.95 + i * 0.14, 0.27, 0.16),
                        (x + 0.60, -2.46, 18.28 + i * 0.15, 0.055, 0.08),
                    ],
                    s,
                ),
                (0, 1, 0),
                "Trim",
            )
        for k in range(3):
            z = 13.96 + 0.45 * k
            forging(
                g,
                "Hot seam behind rib",
                mirror(
                    [
                        (0.72, 2.78, z, 0.045, 0.06),
                        (1.25, 2.65, z + 0.23, 0.063, 0.07),
                        (1.87, 2.41, z + 0.50, 0.042, 0.05),
                    ],
                    s,
                ),
                (0, 1, 0),
                "Furnace",
                "Furnace",
            )

        g.on("Shin_L" if s < 0 else "Shin_R", 4 if s < 0 else 5)
        for k in range(3):
            z = 3.57 + 0.48 * k
            forging(
                g,
                "Kiln door greave radiator",
                mirror(
                    [
                        (2.92, 1.48, z + 0.18, 0.12, 0.13),
                        (3.16, 1.87, z, 0.16, 0.16),
                        (3.60, 1.97, z - 0.10, 0.17, 0.18),
                        (4.13, 1.67, z + 0.08, 0.16, 0.15),
                        (4.33, 1.22, z + 0.19, 0.07, 0.12),
                    ],
                    s,
                ),
                (0, 1, 0),
                "Mantle",
                "Underplate",
            )


def harbinger(g):
    from atlas_foundry import arcade

    g.on("Torso", 0)
    arcade(g)
    hood(g, True)
    ribs(g, 5, 0.82, "Trim")
    for s in (-1, 1):
        g.on("Torso", 0)
        buttress = [
            (5.72, -2.11, 18.90, 0.19, 0.22),
            (6.13, -2.39, 18.01, 0.26, 0.29),
            (6.55, -2.61, 17.57, 0.30, 0.28),
            (6.94, -2.74, 17.30, 0.33, 0.25),
            (7.01, -2.87, 16.72, 0.15, 0.16),
        ]
        forging(g, "Flying buttress", mirror(buttress, s), (0, 1, 0), "Trim")
    g.on("Torso", 0)
    g.on("Pelvis", 0)
    g.sections(
        "Reliquary pendant shield",
        "z",
        [
            (6.95, 0, 1.93, 0.09, 0.14),
            (7.55, 0, 2.10, 0.55, 0.22),
            (8.83, 0, 2.24, 0.93, 0.28),
            (9.42, 0, 2.12, 0.88, 0.28),
            (9.78, 0, 1.79, 0.61, 0.28),
        ],
        "Mantle",
        0.41,
    )
    for s in (-1, 1):
        forging(
            g,
            "Pendant chased border",
            mirror(
                [
                    (0.08, 2.10, 7.16, 0.07, 0.07),
                    (0.54, 2.37, 7.83, 0.075, 0.075),
                    (0.83, 2.48, 8.88, 0.09, 0.085),
                    (0.71, 2.39, 9.41, 0.075, 0.08),
                    (0.28, 2.16, 9.62, 0.05, 0.06),
                ],
                s,
            ),
            (0, 1, 0),
            "Trim",
            "Trim",
        )
        g.on("Shin_L" if s < 0 else "Shin_R", 4 if s < 0 else 5)
        for j in (-1, 0, 1):
            x = 3.52 + 0.28 * j
            forging(
                g,
                "Fluted sabaton ridge",
                mirror(
                    [
                        (x, 1.46, 3.0 + abs(j) * 0.28, 0.048, 0.07),
                        (x, 1.74, 3.85, 0.077, 0.086),
                        (x, 1.93, 4.72, 0.090, 0.11),
                        (x, 1.85, 5.22, 0.065, 0.085),
                    ],
                    s,
                ),
                (0, 1, 0),
                "Trim",
                "Trim",
            )
        g.on("Pelvis", 0)
    g.on("Torso", 0)
    for i in range(4):
        z = 12.33 + i * 1.02
        g.sections(
            "Apse spinal shield",
            "z",
            [
                (z, 0, -3.10, 0.13, 0.22),
                (z + 0.42, 0, -3.35, 0.64, 0.39),
                (z + 0.85, 0, -3.09, 0.58, 0.30),
            ],
            "Trim",
            0.4,
        )


DESIGNS = {
    "Deathbringer": deathbringer,
    "Hellforged": hellforged,
    "Harbinger": harbinger,
}


def armor(name):
    g = Assembly()
    DESIGNS[name](g)
    hands_and_legs(g, name)
    return g.parts
