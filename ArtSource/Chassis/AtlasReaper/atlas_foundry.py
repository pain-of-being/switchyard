"""Iron furnace fittings and arcaded bronze armor for the two Atlas refits."""

from math import cos, pi, sin
import numpy as np

from geometry import unit


def eyelet(g, name, outline, inner, depths, main, edge):
    """Cast a through opening with bevels at both rims. Profiles share their winding."""
    outer = np.array(outline)
    inside = np.array(inner)
    center = (outer + inside) / 2
    rear, throat, lip = depths
    contours = [
        (rear, outer),
        (throat, outer),
        (lip, outer * 0.76 + center * 0.24),
        (lip, inside * 0.70 + center * 0.30),
        (throat, inside),
        (rear, inside),
    ]
    rings = [
        np.column_stack((xz[:, 0], np.full(len(xz), y), xz[:, 1])) for y, xz in contours
    ]
    part = g.new(name)
    # Front faces must remain open in shadow and from the three-quarter camera.
    for band, material in enumerate((main, edge, main, edge, "Graphite", "Underplate")):
        nxt = (band + 1) % len(rings)
        for j in range(len(outer)):
            k = (j + 1) % len(outer)
            pts = np.array(
                [rings[band][j], rings[band][k], rings[nxt][k], rings[nxt][j]]
            )
            direction = (outer[j] + outer[k] - inside[j] - inside[k]) * 0.5
            outward = np.array((direction[0], 0.0, direction[1]))
            if band >= 3:
                outward *= -1
            if band in (1, 2, 3):
                outward[1] = 1
            elif band == 5:
                outward[1] = -1
            part.poly(pts, outward, material)


def flange(g, x, z, width, height, inner_ratio, depths, name, main, end):
    angles = np.linspace(0, 2 * pi, 49)[:-1]
    rim = np.stack((np.cos(angles) * width, np.sin(angles) * height), axis=1)
    eyelet(g, name, (x, z) + rim, (x, z) + inner_ratio * rim, depths, main, end)


def firebox(g):
    from concepts import forging, mirror

    g.on("Torso", 0)
    for s in (-1, 1):
        for i in range(3):
            z = 13.64 + i * 0.59
            last = 2.35 + 0.20 * i if s > 0 else 1.65
            blade = [
                (0.66, 3.09, z, 0.11, 0.12),
                (0.92, 3.06, z + 0.08, 0.25, 0.17),
                (1.37, 2.88, z + 0.27, 0.32, 0.21),
                (last, 2.39, z + 0.57, 0.37, 0.23),
                (last + 0.19, 1.64, z + 0.62, 0.30, 0.22),
                (last + 0.10, 1.21, z + 0.54, 0.09, 0.12),
            ]
            forging(
                g,
                "Stepped refractory breast shield",
                mirror(blade, s),
                (0, 1, 0),
                "Mantle",
                "Underplate",
            )
    z = 14.53
    flange(
        g,
        0,
        z,
        1.18,
        1.04,
        0.76,
        (2.78, 3.69, 3.76),
        "Cast furnace cassette",
        "Mantle",
        "EdgeSteel",
    )
    flange(
        g,
        0,
        z,
        0.91,
        0.81,
        0.90,
        (3.49, 3.69, 3.72),
        "Copper fire seal",
        "Trim",
        "Graphite",
    )
    # A circular throat behind six separate shutters. Negative spaces between them expose the lining.
    g.cylinder("Hot chamber lining", (0, 3.32, z), (0, 3.43, z), 0.82, "Furnace", 40)
    g.cylinder("Firebrick spreader", (0, 3.46, z), (0, 3.72, z), 0.29, "Graphite", 8)
    flange(
        g,
        0,
        z,
        0.60,
        0.54,
        0.82,
        (3.50, 3.67, 3.69),
        "Shutter keeper ring",
        "Graphite",
        "EdgeSteel",
    )
    for i in range(6):
        theta = i * pi / 3 + pi / 6
        path = []
        for radius, angle, y, width in (
            (0.17, 0.14, 3.59, 0.052),
            (0.33, 0.05, 3.60, 0.087),
            (0.53, -0.08, 3.60, 0.116),
            (0.72, -0.16, 3.57, 0.142),
            (0.84, -0.20, 3.54, 0.149),
        ):
            path.append(
                (
                    radius * cos(theta + angle),
                    y,
                    z + 0.90 * radius * sin(theta + angle),
                    width * 1.80,
                    0.066,
                )
            )
        forging(g, "Swept furnace shutter", path, (0, 1, 0), "Graphite", "EdgeSteel")
    for s in (-1, 1):
        x = s * 1.07
        g.sections(
            "Door hinge saddle",
            "z",
            [
                (14.13, x, 3.38, 0.14, 0.22),
                (14.22, x, 3.48, 0.18, 0.22),
                (14.38, x, 3.48, 0.17, 0.22),
                (14.43, x, 3.40, 0.13, 0.15),
            ],
            "Graphite",
        )
        g.cylinder(
            "Captive hinge pin", (x, 3.44, 14.13), (x, 3.44, 14.93), 0.118, "Trim", 16
        )
        for i in range(4):
            angle = (i + 0.5) * pi / 4
            px, pz = s * 1.045 * sin(angle), z + 0.91 * cos(angle)
            g.cylinder(
                "Furnace door dog", (px, 3.68, pz), (px, 3.81, pz), 0.085, "Graphite", 6
            )


def stack_shields(g):
    """Split open heat guards leave the actual flue visible through the vertical vents."""
    for side in (-1, 1):
        for x, y, z, height, radius in (
            (2.15, -2.61, 15.72, 4.52, 0.56),
            (3.47, -2.57, 15.39, 3.86, 0.39),
        ):
            axis = np.array((side * 0.14, -0.16, 1.0))
            forward = unit(np.cross((0.0, 1.0, 0.0), axis))
            right = unit(np.cross(axis, forward))
            base = np.array((side * x, y, z))
            for n in range(5):
                mid = 2 * pi * n / 5
                rings = []
                for h, swell, width in (
                    (0.49, 1.09, 0.34),
                    (0.55, 1.39, 0.44),
                    (0.80, 1.39, 0.46),
                    (0.91 + 0.03 * cos(mid), 1.31, 0.41),
                    (0.94 + 0.03 * cos(mid), 1.18, 0.34),
                ):
                    row = []
                    # Outside rolls over a crease into a recessed return on the inside of the guard.
                    for angle, scale in (
                        (-1, 0.93),
                        (-0.86, 1),
                        (-0.35, 1.055),
                        (0.35, 1.055),
                        (0.86, 1),
                        (1, 0.93),
                        (0.83, 0.86),
                        (0, 0.86),
                        (-0.83, 0.86),
                    ):
                        theta = mid + width * angle
                        radial = cos(theta) * forward + sin(theta) * right
                        row.append(
                            base + h * height * axis + radial * radius * swell * scale
                        )
                    rings.append(row)
                g.skin(
                    "Split exhaust heat jacket",
                    rings,
                    "Mantle",
                    smooth=True,
                    edge=lambda band, j: "EdgeSteel" if j in (0, 4) else "Mantle",
                )


def arcade(g):
    from concepts import forging, mirror

    # Winged shoulder casting. Light passes beneath the raised roof and between the front piers.
    for s in (-1, 1):
        for y, broad in ((-0.95, 1.0), (-1.92, 0.92)):
            roof = [
                (2.53, y, 17.23, 0.29, 0.26),
                (3.11, y, 18.20, 0.50, 0.33),
                (3.87, y, 18.82, 0.67, 0.42),
                (4.68, y, 19.18, 0.75, 0.42),
                (5.56, y, 19.06, 0.75, 0.36),
                (6.38, y, 18.64, 0.60, 0.28),
                (6.96, y, 18.13, 0.36, 0.21),
                (7.33, y, 17.72, 0.085, 0.075),
            ]
            forging(
                g,
                "Lapped cathedral roof casting",
                mirror([(x, yy, z, w * broad, d) for x, yy, z, w, d in roof], s),
                (0, 0, 1),
                "Mantle",
                "Underplate",
            )
        for j, (cx, base, rise, broad) in enumerate(
            (
                (3.48, 16.65, 1.42, 0.46),
                (4.74, 16.53, 2.63, 0.78),
                (6.04, 16.59, 1.95, 0.52),
            )
        ):
            # Horizontal imposts and sloped springers make each bay a real open structure.
            pts = [
                (-1, 0),
                (-1, 0.54),
                (-0.91, 0.69),
                (-0.65, 0.83),
                (0, 1),
                (0.65, 0.83),
                (0.91, 0.69),
                (1, 0.54),
                (1, 0),
            ]
            outer = [(s * (cx + x * broad), base + u * rise) for x, u in pts]
            inner = [
                (s * (cx + x * broad * 0.65), base + 0.19 + u * (rise - 0.56))
                for x, u in pts
            ]
            eyelet(
                g,
                "Open lancet armor frame",
                outer,
                inner,
                (-0.91, 0.22, 0.31),
                "Mantle",
                "Trim",
            )
            inset_o = [
                (s * (cx + x * broad * 0.72), base + 0.17 + u * (rise - 0.52))
                for x, u in pts
            ]
            inset_i = [
                (s * (cx + x * broad * 0.55), base + 0.31 + u * (rise - 0.78))
                for x, u in pts
            ]
            eyelet(
                g,
                "Inset bronze window reveal",
                inset_o,
                inset_i,
                (-0.50, -0.12, -0.08),
                "Trim",
                "EdgeSteel",
            )
            for k in range(3 if j == 1 else 2):
                # Individual tilted radiator vanes read as slots in the dark shell.
                z = base + 0.47 + k * 0.28
                g.sections(
                    "Bronze radiator louver",
                    "z",
                    [
                        (z, s * cx, -0.21, broad * 0.53, 0.13),
                        (z + 0.056, s * cx, -0.18, broad * 0.54, 0.16),
                        (z + 0.145, s * cx, -0.34, broad * 0.52, 0.11),
                    ],
                    "Graphite",
                )
            if j == 1:
                forging(
                    g,
                    "Bronze window mullion",
                    [
                        (s * cx, -0.07, base + 0.15, 0.067, 0.059),
                        (s * cx, -0.06, base + 1.44, 0.068, 0.057),
                        (s * cx, -0.12, base + 2.14, 0.046, 0.046),
                    ],
                    (0, 1, 0),
                    "Trim",
                    "Trim",
                )
            shoe = s * cx
            g.sections(
                "Stepped arcade foundation",
                "z",
                [
                    (base - 0.16, shoe, -0.50, broad, 0.54),
                    (base - 0.09, shoe, -0.38, broad * 1.14, 0.66),
                    (base + 0.05, shoe, -0.36, broad * 1.14, 0.69),
                    (base + 0.12, shoe, -0.40, broad, 0.59),
                ],
                "Underplate",
            )
        # Downturned outside eave protects the upper-arm coupler without following the arm joint.
        eave = [
            (5.26, -1.53, 18.84, 0.48, 0.28),
            (6.10, -1.63, 18.45, 0.58, 0.36),
            (6.84, -1.69, 17.78, 0.51, 0.34),
            (7.08, -1.70, 17.04, 0.36, 0.29),
            (6.97, -1.69, 16.40, 0.14, 0.12),
        ]
        forging(
            g, "Downturned outer fauld", mirror(eave, s), (0, 1, 0), "Mantle", "Trim"
        )
        # A narrow raised keel and a single bronze cap give the roof a distinctive crown.
        crown = [
            (3.03, -1.30, 18.12, 0.07, 0.12),
            (3.90, -1.35, 18.98, 0.11, 0.15),
            (4.72, -1.36, 19.43, 0.15, 0.17),
            (5.54, -1.35, 19.27, 0.12, 0.14),
            (6.39, -1.38, 18.81, 0.08, 0.11),
        ]
        forging(g, "Chased ridge cap", mirror(crown, s), (0, 0, 1), "Trim", "Trim")
