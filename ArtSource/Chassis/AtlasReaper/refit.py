"""Build a refit directly on the intact LOD0 castings and their original UVs."""

from pathlib import Path
import numpy as np
from PIL import Image
from geometry import Assembly, Face, Part
from donor import REGIONS, BASE, cryfile
import convert


PAINT = {
    "FactoryArmor": ("676c70", 0.42, 0.52),
    "DeathMask": ("d6cbb3", 0.27, 0.51),
    "WeaponArmor": ("53575b", 0.52, 0.47),
    "Canopy": ("fc3018", 0.24, 0.22, 1.8),
    "Garnet": ("682c31", 0.40, 0.52),
    "EdgeSteel": ("6e6e71", 0.65, 0.49),
    "Underplate": ("393c42", 0.48, 0.51),
    "Graphite": ("303237", 0.57, 0.49),
    "Gasket": ("232226", 0.12, 0.7),
}


def native_part(section, source, parts):
    part = Part(source.name, source.joint, REGIONS.index(section.removesuffix("_rear")))
    for mesh in source.model.drawn():
        p = (mesh["pos"] @ mesh["a"] + mesh["t"]) @ source.rotation.T + source.position
        # AS7-D CGAs store normals in chassis bind space already. Rotating them
        # with the mount a second time lights the limbs from the wrong direction.
        n = mesh["normal"].copy()
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1.0e-9)
        for first, count, mat in mesh["subsets"]:
            for tri in mesh["tri"].ravel()[first : first + count].reshape(-1, 3):
                pts = p[tri]
                if np.linalg.norm(np.cross(pts[1] - pts[0], pts[2] - pts[0])) < 1.0e-8:
                    continue
                finish = {0: "FactoryArmor", 2: "WeaponArmor", 3: "Canopy"}[mat]
                if (
                    section == "head"
                    and mat == 0
                    and pts[:, 1].mean() > 0.33
                    and pts[:, 2].mean() < 18.8
                ):
                    finish = "DeathMask"
                face = Face(pts, n[tri], finish)
                face.uv = mesh["uv"][tri]
                part.faces.append(face)
    if part.faces:
        parts.append(part)


def prepare_textures(game, dest):
    pak = cryfile.Pak(Path(game) / "mechs/atlas.pak")
    try:
        records = convert.read_materials(pak.read(BASE + "body/atlas_body.mtl"))
        index = convert.TextureIndex([pak])
        textures = {}
        dest.mkdir(parents=True, exist_ok=True)
        for slot, finish in [(0, "FactoryArmor"), (2, "WeaponArmor")]:
            maps = records[slot]["maps"]

            def decode(role):
                return convert.decode(index.find(maps[role]))[0]

            diffuse = decode("Diffuse")[""]
            size = diffuse.size
            mask = decode("SubSurface")[""].resize(size, Image.Resampling.BILINEAR)
            # Preserve wear, recesses and stamped markings in the factory substrate.
            # Process strips to keep a full 4K body atlas practical on a laptop.
            for label in [finish, "DeathMask"] if slot == 0 else [finish]:
                palette = (
                    [(0.73, 0.69, 0.60), (0.52, 0.49, 0.43), (0.33, 0.32, 0.30)]
                    if label == "DeathMask"
                    else [(0.39, 0.42, 0.43), (0.49, 0.20, 0.22), (0.50, 0.46, 0.37)]
                )
                canvas = Image.new("RGB", size)
                for y in range(0, size[1], 128):
                    rect = (0, y, size[0], min(y + 128, size[1]))
                    substrate = np.asarray(diffuse.crop(rect), np.float32) / 255
                    channels = np.asarray(mask.crop(rect), np.float32) / 255
                    coverage = channels.sum(-1, keepdims=True)
                    tint = (
                        channels
                        @ np.array(palette, np.float32)
                        / np.maximum(coverage, 0.001)
                    )
                    light = np.clip(
                        (substrate.mean(-1, keepdims=True) / 0.235) ** 0.67, 0.32, 1.65
                    )
                    coverage = np.clip(coverage, 0, 1)
                    if label == "DeathMask":
                        # Keep the engraved cavities dark across unpainted zones of the mask.
                        luma = substrate.mean(-1, keepdims=True)
                        chipped = np.clip((luma - 0.036) / 0.17, 0, 1)
                        bare = substrate * 0.9 + chipped * np.array(
                            [0.72, 0.68, 0.59], np.float32
                        ) * np.clip(light, 0.35, 1.23)
                    else:
                        bare = substrate * 1.14
                    painted = bare * (1 - coverage) + tint * light * coverage
                    canvas.paste(
                        Image.fromarray((painted.clip(0, 1) * 255).astype(np.uint8)),
                        rect[:2],
                    )
                canvas.save(dest / (label + "_C.png"), compress_level=2)
                textures[label] = {
                    "color": label + "_C.png",
                    "normal": finish + "_N.png",
                    "rough": finish + "_R.png",
                }
            decode("Bumpmap")[""].save(dest / (finish + "_N.png"), compress_level=2)
            spec = decode("Specular")
            gloss = spec["_alpha"] if "_alpha" in spec else spec[""].convert("L")
            gloss.point(lambda i: max(64, min(218, 211 - 0.51 * i))).save(
                dest / (finish + "_R.png"), compress_level=2
            )
    finally:
        pak.zip.close()
    textures.update(enamel(dest))
    return textures


def enamel(dest):
    """Tileable scuffed enamel at the same five-metre UV scale as the new castings."""
    from PIL import ImageDraw

    size = 1024
    rng = np.random.default_rng(717)
    y, x = np.indices((size, size), dtype=np.float32)

    def grain(cells):
        grid = rng.random((cells, cells), dtype=np.float32)
        u, v = x * cells / size, y * cells / size
        i, j = u.astype(int), v.astype(int)
        u -= i
        v -= j
        u *= u * (3 - 2 * u)
        v *= v * (3 - 2 * v)
        return (1 - v) * ((1 - u) * grid[j, i] + u * grid[j, (i + 1) % cells]) + v * (
            (1 - u) * grid[(j + 1) % cells, i]
            + u * grid[(j + 1) % cells, (i + 1) % cells]
        )

    patina = 0.53 * grain(8) + 0.31 * grain(34) + 0.16 * grain(110)
    pores = rng.random((size, size), dtype=np.float32)
    scratches = Image.new("L", (size, size))
    draw = ImageDraw.Draw(scratches)
    for _ in range(950):
        u, v = rng.integers(0, size, 2)
        length = rng.uniform(2, 38)
        dx, dy = length * rng.uniform(0.50, 1), length * rng.uniform(-0.9, 0.25)
        for a in (0, -size, size):
            for b in (0, -size, size):
                draw.line(
                    (u + a, v + b, u + a + dx, v + b + dy),
                    fill=int(rng.integers(55, 185)),
                    width=1,
                )
    scuff = np.asarray(scratches, np.float32) / 255
    scuff *= np.clip((patina + pores * 0.4 - 0.37) * 2, 0, 1)
    height = 0.23 * pores + 0.34 * patina - scuff * 0.8
    nx = (np.roll(height, 1, axis=1) - np.roll(height, -1, axis=1)) * 0.29
    ny = (np.roll(height, 1, axis=0) - np.roll(height, -1, axis=0)) * 0.29
    normal = np.dstack((nx, ny, np.sqrt(1 - nx * nx - ny * ny)))
    Image.fromarray(((normal * 0.5 + 0.5) * 255).astype(np.uint8)).save(
        dest / "Enamel_N.png"
    )
    rough = np.clip(
        0.51 + 0.5 * (patina - 0.5) + 0.15 * (pores - 0.5) - 0.22 * scuff, 0.24, 0.84
    )
    Image.fromarray((rough * 255).astype(np.uint8)).save(dest / "Enamel_R.png")
    textures = {}
    for name, swatch in [
        ("Garnet", (0.31, 0.155, 0.173)),
        ("Underplate", (0.225, 0.233, 0.238)),
        ("EdgeSteel", (0.39, 0.39, 0.365)),
    ]:
        tone = 0.82 + 0.48 * (patina - 0.35) + 0.12 * (pores - 0.5)
        paint = tone[:, :, None] * np.array(swatch) * (1 - scuff[:, :, None]) + scuff[
            :, :, None
        ] * np.array([0.53, 0.49, 0.43])
        im = Image.fromarray((np.clip(paint, 0, 1) * 255).astype(np.uint8))
        im.save(dest / (name + "_C.png"))
        textures[name] = {
            "color": name + "_C.png",
            "normal": "Enamel_N.png",
            "rough": "Enamel_R.png",
        }
    return textures


class Casting:
    """Project a plate footprint against this particular factory casting in bind pose."""

    def __init__(self, part, axis):
        self.axis = axis
        self.axes = [i for i in range(3) if i != axis]
        self.faces = np.array([f.points for f in part.faces])
        self.flat = self.faces[:, :, self.axes]
        self.edges = self.flat[:, 1:] - self.flat[:, :1]
        a, b = self.edges.transpose(1, 0, 2)
        self.det = a[:, 0] * b[:, 1] - a[:, 1] * b[:, 0]

    def point(self, u, v):
        a, b = self.edges.transpose(1, 0, 2)
        x, y = (np.array([u, v]) - self.flat[:, 0]).T
        det = np.where(abs(self.det) > 1.0e-8, self.det, np.nan)
        s = (x * b[:, 1] - y * b[:, 0]) / det
        t = (a[:, 0] * y - a[:, 1] * x) / det
        hits = (s >= 0) & (t >= 0) & (s + t <= 1)
        if hits.any():
            z = self.faces[hits, :, self.axis]
            depth = np.max(
                z[:, 0] + s[hits] * (z[:, 1] - z[:, 0]) + t[hits] * (z[:, 2] - z[:, 0])
            )
        else:
            idx = np.argmin(((self.flat - [u, v]) ** 2).sum(-1))
            depth = self.faces.reshape(-1, 3)[idx, self.axis]
        p = np.zeros(3)
        p[self.axes] = [u, v]
        p[self.axis] = depth
        return p


def refit_castings(parts):
    original = {p.name: p for p in parts}
    g = Assembly()

    def plate(source, axis, name, outline, rise, color, fasteners=True, rake=0.0):
        p = original["as7_" + source]
        casting = Casting(p, axis)
        g.on(p.bone, p.region)
        # Fit a gently cambered casting over the donor. Sampling the raw hull at
        # each corner would turn panel gaps and vents into spikes in the new plate.
        outline = np.array(outline)
        center2 = outline.mean(0)
        samples = np.concatenate(
            [
                center2[None, :],
                center2 + 0.62 * (outline - center2),
                (outline + np.roll(outline, 1, axis=0)) * 0.5,
            ]
        )
        heights = np.array([casting.point(*uv)[axis] for uv in samples])
        basis = np.column_stack((samples - center2, np.ones(len(samples))))
        slopes = np.linalg.lstsq(basis, heights, rcond=None)[0][:2]
        slopes = np.clip(slopes, -0.65, 0.65)
        offset = np.percentile(heights - (samples - center2) @ slopes, 70)
        # Round just the tips in plan, preserving the swept heel and dropped nose.
        rounded = []
        for i, corner in enumerate(outline):
            a = corner + 0.13 * (outline[i - 1] - corner)
            b = corner + 0.13 * (outline[(i + 1) % len(outline)] - corner)
            for t in (0, 0.33, 0.67, 1):
                rounded.append((1 - t) ** 2 * a + 2 * (1 - t) * t * corner + t * t * b)
        footprint = np.array(rounded)
        direction = np.eye(3)[axis]
        extent = max(0.15, np.ptp(footprint[:, 0]))

        def rim(scale, level):
            delta = (footprint - center2) * scale
            ring = np.zeros((len(delta), 3))
            ring[:, casting.axes] = center2 + delta
            ring[:, axis] = (
                offset + delta @ slopes + level + rake * rise * delta[:, 0] / extent
            )
            return ring

        rings = [
            rim(0.95, -0.20),
            rim(1.0, 0.08 * rise),
            rim(0.99, 0.67 * rise),
            rim(0.97, 0.76 * rise),
            rim(0.89, rise),
            rim(0.85, rise + 0.012),
        ]
        part = g.new(name)
        crown = rings[-1].mean(0) + 0.045 * direction
        for i in range(len(footprint)):
            j = (i + 1) % len(footprint)
            radial = rings[-1][i] + rings[-1][j] - 2 * crown
            radial[axis] = 0
            for k, finish in enumerate(
                ("Underplate", color, "EdgeSteel", color, color)
            ):
                part.poly(
                    [rings[k][i], rings[k][j], rings[k + 1][j], rings[k + 1][i]],
                    radial + (0.1 + 0.15 * k) * direction,
                    finish,
                )
            part.poly([rings[-1][i], rings[-1][j], crown], direction, color)
        if fasteners:
            for i in (1, len(footprint) // 2):
                seat = 0.8 * rings[-1][i] + 0.2 * crown
                g.cylinder(
                    name + " recessed captive bolt",
                    seat - 0.016 * direction,
                    seat + 0.025 * direction,
                    0.052,
                    "Graphite",
                    12,
                    0.51,
                )

    for sign, side in ((-1, "left"), (1, "right")):

        def mirror(outline):
            return [(sign * x, y) for x, y in outline]

        for i in range(3):
            # Stepped oxblood mantles rise outwards and sweep back over the shoulder.
            x = 3.42 + 0.92 * i
            plate(
                side + "_arm_clavicle",
                2,
                "Mantle casting " + str(i + 1),
                mirror(
                    [
                        (x - 0.38, -1.87),
                        (x - 0.52, -0.92),
                        (x - 0.30, -0.26),
                        (x + 0.08, -0.19),
                        (x + 0.76, -0.87),
                        (x + 0.97, -2.54),
                        (x + 0.42, -2.27),
                    ]
                ),
                0.34 + i * 0.18,
                "Garnet",
                rake=sign * 0.85,
            )
        plate(
            "centre_torso",
            1,
            "Forward gorget wing",
            mirror(
                [
                    (1.36, 16.49),
                    (1.81, 16.32),
                    (2.00, 15.92),
                    (1.80, 15.45),
                    (1.47, 15.22),
                    (1.29, 15.55),
                ]
            ),
            0.17,
            "Underplate",
        )
        plate(
            "head_cockpit",
            1,
            "Angled supraorbital guard",
            mirror(
                [
                    (0.08, 16.86),
                    (0.19, 17.04),
                    (0.93, 17.24),
                    (1.17, 17.13),
                    (1.09, 16.96),
                    (0.40, 16.82),
                    (0.18, 16.78),
                ]
            ),
            0.14,
            "Underplate",
            False,
        )
        plate(
            "head_cockpit",
            1,
            "Mandible blade",
            mirror(
                [
                    (0.58, 15.75),
                    (0.98, 16.03),
                    (1.17, 16.06),
                    (1.04, 15.53),
                    (0.60, 15.08),
                    (0.46, 15.13),
                ]
            ),
            0.12,
            "EdgeSteel",
            False,
        )
        plate(
            side + "_leg_calf",
            1,
            "Patellar spearhead",
            mirror(
                [
                    (2.65, 5.40),
                    (2.93, 5.85),
                    (3.54, 6.03),
                    (4.08, 5.62),
                    (4.05, 5.12),
                    (3.39, 4.44),
                    (2.83, 4.95),
                ]
            ),
            0.27,
            "Garnet",
        )
        for i in range(2):
            z = 4.35 - i * 0.62
            plate(
                side + "_leg_calf",
                1,
                "Greave chevron",
                mirror(
                    [
                        (2.83, z + 0.08),
                        (3.45, z - 0.12),
                        (4.09, z + 0.13),
                        (3.96, z - 0.21),
                        (3.40, z - 0.50),
                        (2.88, z - 0.23),
                    ]
                ),
                0.15,
                "Underplate",
                False,
            )
        for i in range(3):
            y = 0.15 + i * 0.68
            plate(
                side + "_arm_forearm",
                2,
                "Gauntlet scale",
                mirror(
                    [
                        (5.15, y - 0.24),
                        (5.45, y - 0.32),
                        (6.56, y - 0.33),
                        (6.82, y - 0.05),
                        (6.48, y + 0.35),
                        (5.41, y + 0.21),
                    ]
                ),
                0.22,
                "Garnet" if i == 0 else "Underplate",
            )
    return g.parts


def seat_missile_caps(parts, joints):
    """Give the three proud factory missile caps 3 cm clearance at their physical exit."""
    rack = next(p for p in parts if p.name == "as7_left_torso_missile10_mh1")
    for number in (4, 5, 6):
        j = joints[f"AS7_LT_LRM20_Tube{number:02d}"]
        origin = np.asarray(j["cm"])[[1, 0, 2]] * 0.01
        axis = np.asarray(j["helper_rotation"])[:, 1]
        for face in rack.faces:
            delta = face.points - origin
            depth = delta @ axis
            radius = np.linalg.norm(delta - depth[:, None] * axis, axis=1)
            weight = np.clip((0.24 - radius) / 0.05, 0, 1) * np.clip(
                (0.13 - abs(depth)) / 0.05, 0, 1
            )
            face.points = face.points - 0.035 * weight[:, None] * axis
