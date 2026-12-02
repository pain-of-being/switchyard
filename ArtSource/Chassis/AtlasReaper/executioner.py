"""Formed plate and attachment hardware for the Atlas Deathbringer, in donor space."""

import math
import numpy as np


def sallet(g):
    """Overlapping transverse steel sheets folded over a hollow face opening."""
    g.on("Cockpit", 0)
    for lo, hi, lift in [
        (-139, -60, 0),
        (-63, -21, 0.065),
        (-24, 24, 0.13),
        (21, 63, 0.065),
        (60, 139, 0),
    ]:
        rings = []
        for theta in np.radians(np.linspace(lo, hi, 13)):
            x = math.sin(theta)
            z = math.cos(theta)
            t = abs(theta) / math.radians(139)
            # Peaked visor at front; lower edge trails aft like a sabre guard.
            lip = 2.58 + 0.50 * math.exp(-abs(theta) * 2.4) - 0.36 * t
            rings.append(
                [
                    (x * (width + lift), y, 16.30 + z * (height + lift) + sweep)
                    for y, width, height, sweep in [
                        (lip - 0.03, 1.65, 1.84, 0.07),
                        (lip - 0.105, 1.72, 1.91, 0.09),
                        (lip - 0.31, 1.77, 1.96, 0.085),
                        (1.73, 1.79, 1.95, 0.105),
                        (0.90, 1.75, 1.88, 0.19),
                        (0.16, 1.65, 1.67, 0.24),
                        (-0.49, 1.41, 1.42, 0.23),
                        (-0.65, 1.34, 1.34, 0.22),
                        (-0.57, 1.29, 1.27, 0.21),
                        (0.89, 1.60, 1.72, 0.17),
                        (lip - 0.17, 1.55, 1.71, 0.06),
                        (lip - 0.04, 1.56, 1.74, 0.06),
                    ]
                ]
            )
        g.skin(
            "Rolled sallet panel",
            rings,
            "Mantle",
            True,
            lambda band, j: (
                "EdgeSteel" if j == 0 else "Underplate" if 7 <= j <= 10 else "Mantle"
            ),
        )


def pauldrons(g, s):
    from concepts import forging, mirror

    g.on("Torso", 0)
    # A fixed shoulder carriage carries the upper blade. Three lames close the
    # front of the carriage, graduating down toward the stock arm joint.
    for i in range(3):
        dx, dz = i * 0.14, i * 0.47
        profile = [
            (3.33 + dx, -0.13, 17.62 - dz, 0.24, 0.16),
            (3.82 + dx, 0.23, 17.91 - dz, 0.47, 0.22),
            (4.69 + dx, 0.48, 18.12 - dz, 0.53, 0.28),
            (5.62 + dx, 0.44, 18.13 - dz, 0.50, 0.30),
            (6.39 + dx, 0.11, 17.92 - dz, 0.45, 0.25),
            (6.93 + dx, -0.24, 17.44 - dz, 0.32, 0.18),
            (7.08 + dx, -0.52, 16.99 - dz, 0.08, 0.09),
        ]
        # Field-replaced lame has a single patch of oxide primer.
        finish = "Garnet" if i == 1 and s > 0 else "Mantle"
        forging(
            g,
            "Pauldron sliding lame",
            mirror(profile, s),
            (0, 1, 0),
            finish,
            "Underplate",
        )
    # Clevis forks join the swept blade's underside to the shoulder casting.
    for offset in (-0.22, 0.22):
        forging(
            g,
            "Blade saddle cheek",
            mirror(
                [
                    (4.02, -0.21 + offset, 17.70, 0.21, 0.16),
                    (4.38, -0.47 + offset, 17.98, 0.26, 0.15),
                    (4.87, -0.78 + offset, 18.30, 0.24, 0.14),
                    (5.34, -0.94 + offset, 18.47, 0.14, 0.12),
                ],
                s,
            ),
            (0, 1, 0),
            "Underplate",
            "EdgeSteel",
        )
    g.cylinder(
        "Blade carriage through pin",
        (s * 4.66, -0.96, 18.19),
        (s * 4.66, -0.23, 18.19),
        0.165,
        "Graphite",
        24,
    )
    for x, z in ((4.11, 17.70), (6.35, 17.89)):
        g.cylinder(
            "Pauldron pivot boss",
            (s * x, 0.46, z),
            (s * x, 0.70, z),
            0.185,
            "Graphite",
            24,
        )
        g.cylinder(
            "Recessed hex keeper",
            (s * x, 0.67, z),
            (s * x, 0.745, z),
            0.108,
            "EdgeSteel",
            6,
            0.50,
        )
    # Rear fan terminates in three short overlapping armor panels. A rigid
    # stepped silhouette keeps the mantle readable as armor during a torso turn.
    for i in range(3):
        x = 2.65 + i * 1.01
        profile = [
            (x, -2.0, 17.22 + 0.31 * i, 0.34, 0.22),
            (x + 0.34, -2.66, 16.98 + 0.31 * i, 0.66, 0.27),
            (x + 0.64, -3.05, 16.03 + 0.26 * i, 0.78, 0.30),
            (x + 0.70, -3.48, 14.84 + 0.22 * i, 0.66, 0.26),
            (x + 0.77, -3.65, 13.78 + 0.39 * i, 0.51, 0.24),
            (x + 0.94, -3.76, 12.99 + 0.55 * i, 0.23, 0.13),
            (x + 1.03, -3.75, 12.61 + 0.67 * i, 0.045, 0.07),
        ]
        forging(
            g,
            "Mantle rear splint",
            mirror(profile, s),
            (0, -1, 0),
            "Mantle",
            "Underplate",
        )


def harness(g, s):
    from concepts import forging, mirror

    g.on("Torso", 0)
    # Broad segmented pectorals reduce the exposed bright ribs to wear lands,
    # and leave a deep dark channel around the spine and the native weapon doors.
    for i in range(3):
        z = 13.84 + 0.52 * i
        profile = [
            (0.22, 3.05, z - 0.12, 0.10, 0.12),
            (0.59, 3.12, z - 0.02, 0.23, 0.17),
            (1.08, 3.06, z + 0.17, 0.28, 0.22),
            (1.45, 2.95, z + 0.44, 0.30, 0.20),
            (1.74 if s < 0 else 2.14, 2.61, z + 0.69, 0.26, 0.18),
            (1.80 if s < 0 else 2.54, 2.08, z + 0.88, 0.11, 0.12),
        ]
        forging(
            g,
            "Plastron sliding breastplate",
            mirror(profile, s),
            (0, 1, 0),
            "Mantle",
            "Underplate",
        )
    g.on("Cockpit", 0)
    g.cylinder(
        "Sallet pivot collar",
        (s * 1.36, 1.75, 16.05),
        (s * 1.76, 1.75, 16.05),
        0.24,
        "Graphite",
        24,
    )
    g.cylinder(
        "Sallet hinge spindle",
        (s * 1.72, 1.75, 16.05),
        (s * 1.81, 1.75, 16.05),
        0.13,
        "EdgeSteel",
        12,
        0.51,
    )
    cheek = [
        (1.56, 1.75, 16.45, 0.15, 0.14),
        (1.61, 2.11, 16.09, 0.26, 0.17),
        (1.43, 2.31, 15.72, 0.22, 0.14),
        (1.05, 2.56, 15.43, 0.13, 0.12),
        (0.86, 2.64, 15.35, 0.047, 0.07),
    ]
    forging(g, "Hinged cheek guard", mirror(cheek, s), (0, 1, 0), "Mantle", "Trim")
    g.on("Forearm_L" if s < 0 else "Forearm_R", 2 if s < 0 else 3)
    for i in range(3):
        y = -1.63 + i * 0.70
        forging(
            g,
            "Lapped gauntlet cuff",
            mirror(
                [
                    (4.99, y - 0.14, 13.35, 0.10, 0.08),
                    (5.26, y, 14.07, 0.32, 0.14),
                    (5.78, y + 0.10, 14.40, 0.37, 0.17),
                    (6.42, y + 0.12, 14.39, 0.38, 0.17),
                    (6.81, y + 0.10, 14.08, 0.32, 0.17),
                    (6.98, y - 0.04, 13.72, 0.13, 0.10),
                ],
                s,
            ),
            (0, 1, 0),
            "Mantle",
            "Underplate",
        )


def executioner(g):
    sallet(g)
    for s in (-1, 1):
        pauldrons(g, s)
        harness(g, s)
