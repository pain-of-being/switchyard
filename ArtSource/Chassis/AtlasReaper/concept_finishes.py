"""Manufactured finishes and unit stencils for the three AS7-D cosmetic refits."""

import numpy as np
from PIL import Image, ImageDraw, ImageFilter


# Swatches are display sRGB. Metallic and roughness are linear shader inputs.
# Body paint is mostly dielectric; the trim exposes steel, gunmetal or cast bronze.
PALETTES = {
    "Deathbringer": {
        "FactoryArmor": ("383e44", 0.16, 0.60),
        "Mantle": ("373e4b", 0.21, 0.48),
        "Trim": ("686c70", 0.76, 0.34),
        "DeathMask": ("e1d9c5", 0.12, 0.51),
        "Garnet": ("6f3534", 0.14, 0.52),
        "Canopy": ("ff2917", 0.10, 0.20, 2.3),
    },
    "Hellforged": {
        "FactoryArmor": ("493c37", 0.27, 0.64),
        "Mantle": ("58463c", 0.59, 0.49),
        "Trim": ("8e7060", 0.72, 0.38),
        "DeathMask": ("aa9b8a", 0.48, 0.49),
        "Canopy": ("ff781f", 0.13, 0.18, 2.3),
    },
    "Harbinger": {
        "FactoryArmor": ("354044", 0.13, 0.54),
        "Mantle": ("334344", 0.17, 0.43),
        "Trim": ("a08055", 0.79, 0.32),
        "DeathMask": ("d2c6ac", 0.26, 0.45),
        "Canopy": ("ef962e", 0.10, 0.19, 1.9),
    },
}


def rgb(code):
    return np.frombuffer(bytes.fromhex(code), dtype=np.uint8).astype(np.float32) / 255


def smooth(lo, hi, value):
    t = np.clip((value - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2 * t)


def mix(a, b, amount):
    return a + (b - a) * amount[..., None]


def pixels(data):
    return Image.fromarray((np.clip(data, 0, 1) * 255).round().astype(np.uint8))


def tile_noise(size, columns, rows, rng):
    """Periodic interpolation keeps the five-metre projection continuous at UV wraps."""
    grid = rng.random((rows, columns), dtype=np.float32)
    u = np.arange(size, dtype=np.float32) * columns / size
    v = np.arange(size, dtype=np.float32) * rows / size
    x = u.astype(np.int32)
    y = v.astype(np.int32)[:, None]
    fx = smooth(0, 1, u - x)
    fy = smooth(0, 1, v - y[:, 0])[:, None]
    x1 = (x + 1) % columns
    y1 = (y + 1) % rows
    return (1 - fy) * ((1 - fx) * grid[y, x] + fx * grid[y, x1]) + fy * (
        (1 - fx) * grid[y1, x] + fx * grid[y1, x1]
    )


def forged_plate(name, slot, dest, source, maps):
    """A chip exposes smoother steel; oxide and deposits affect color and roughness together."""
    finish, _, rough = PALETTES[name][slot]
    size = 1024
    rng = np.random.default_rng(
        {"Deathbringer": 507, "Hellforged": 827, "Harbinger": 193}[name]
        + (slot == "Trim")
    )
    cloud = 0.68 * tile_noise(size, 5, 7, rng) + 0.32 * tile_noise(size, 19, 24, rng)
    scale = tile_noise(size, 74, 64, rng)
    # Rolled metal has a direction; cast and vitreous finishes show shorter strokes.
    brushed = tile_noise(size, 18 if slot == "Trim" else 50, 370, rng) - 0.5
    grit = (
        np.asarray(Image.open(source / maps["rough"]).convert("L"), dtype=np.float32)
        / 255
    )
    metal = (
        np.asarray(Image.open(source / maps["color"]).convert("RGB"), dtype=np.float32)
        / 255
    )
    gray = metal @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
    chip = smooth(0.232, 0.329, gray) * (0.35 + 0.65 * scale)
    relief = 0.24 * brushed + 0.093 * scale - 0.13 * chip
    normal = (
        np.asarray(Image.open(source / maps["normal"]).convert("RGB"), dtype=np.float32)
        / 127.5
        - 1
    )
    # DirectX Y in the exported atlas; the Blender packer converts to OpenGL.
    normal[..., 0] += np.roll(relief, 1, axis=1) - np.roll(relief, -1, axis=1)
    normal[..., 1] += np.roll(relief, 1, axis=0) - np.roll(relief, -1, axis=0)
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    wash = smooth(0.42, 0.73, cloud + 0.18 * (scale - 0.5))
    tint = rgb(finish) * (0.80 + 0.38 * cloud + 0.065 * brushed)[..., None]
    if name == "Hellforged":
        # Furnace scale moves from red-brown to blue-black near sheltered hot metal.
        tint = mix(tint, rgb("30343a"), wash * (0.68 if slot == "Mantle" else 0.48))
    elif name == "Harbinger" and slot == "Trim":
        tint = mix(tint, rgb("425e54"), 0.82 * wash)
    else:
        tint = mix(
            tint, rgb("252e37" if name == "Deathbringer" else "333333"), wash * 0.23
        )
    wear = rgb("a5a19a" if slot == "Trim" else "898b88")
    color = mix(tint, wear, chip * (0.45 if slot == "Trim" else 0.64))
    roughness = (
        rough + 0.37 * (grit - 0.5) + 0.15 * wash + 0.055 * brushed - 0.19 * chip
    )
    result = {}
    for role, suffix, data in [
        ("color", "C", color),
        ("normal", "N", normal * 0.5 + 0.5),
        ("rough", "R", roughness),
    ]:
        filename = f"{name}_{slot}_{suffix}.png"
        pixels(data).save(dest / filename, compress_level=2)
        result[role] = filename
    return result


def stencils(name):
    """Locations are measured on the installed AS7-D clavicle and thigh UV islands."""
    size = 256
    crest = Image.new("L", (size, size))
    draw = ImageDraw.Draw(crest)
    if name == "Deathbringer":
        for x in (56, 101, 146):
            draw.polygon(
                [(x, 46), (x + 25, 42), (x + 12, 164), (x - 17, 213)], fill=255
            )
    elif name == "Hellforged":
        for y in (44, 94):
            draw.polygon(
                [
                    (28, y),
                    (128, y + 43),
                    (228, y),
                    (228, y + 26),
                    (128, y + 69),
                    (28, y + 26),
                ],
                fill=255,
            )
        draw.polygon(
            [(102, 167), (128, 180), (154, 167), (154, 205), (128, 218), (102, 205)],
            fill=255,
        )
    else:
        draw.polygon(
            [
                (34, 199),
                (37, 130),
                (128, 31),
                (219, 130),
                (222, 199),
                (195, 199),
                (192, 141),
                (128, 70),
                (64, 141),
                (61, 199),
            ],
            fill=255,
        )
        draw.polygon([(109, 151), (128, 117), (147, 151), (128, 193)], fill=255)
    register = Image.new("L", (256, 128))
    draw = ImageDraw.Draw(register)
    # Mirrored factory UVs on the opposite side. The tally plate is readable from both.
    draw.line([(30, 23), (226, 23)], fill=235, width=7)
    draw.line([(30, 103), (226, 103)], fill=235, width=7)
    for x in range(42, 223, 24):
        draw.rectangle((x, 36, x + 8, 84 if x % 48 == 42 else 64), fill=230)
    return [
        (crest, (0.730, 0.109, 0.741, 0.124)),
        (register, (0.418, 0.782, 0.436, 0.790)),
    ]


def native_body(name, source, dest, maps):
    im = Image.open(source / maps["color"]).convert("RGB")
    out = Image.new("RGB", im.size)
    base = rgb(PALETTES[name]["FactoryArmor"][0])
    # Keep factory fasteners and panel borders in their exact source UVs.
    for y in range(0, im.height, 128):
        r = (0, y, im.width, min(y + 128, im.height))
        color = np.asarray(im.crop(r), dtype=np.float32) / 255
        luma = color @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
        paint = color * (0.29 + 0.71 * base / rgb("636b6e"))
        out.paste(pixels(mix(paint, color, smooth(0.30, 0.67, luma))), r[:2])
    rough = Image.open(source / maps["rough"]).convert("L")
    # Finish response of broad panels respects the old scratches and cast recesses.
    target = PALETTES[name]["FactoryArmor"][2]
    rough = rough.point(
        lambda i: round(255 * np.clip(target + 0.91 * (i / 255 - 0.70), 0.23, 0.9))
    )
    ink = rgb(
        {"Deathbringer": "b4aaa0", "Hellforged": "c79467", "Harbinger": "bbaa7d"}[name]
    )
    for stencil, bounds in stencils(name):
        rect = tuple(round(v * im.width) for v in bounds)
        area = np.asarray(out.crop(rect), dtype=np.float32) / 255
        mask = (
            np.asarray(
                stencil.resize(
                    (rect[2] - rect[0], rect[3] - rect[1]), Image.Resampling.LANCZOS
                ),
                dtype=np.float32,
            )
            / 255
        )
        luminance = area.mean(axis=2)
        opacity = mask * (0.46 + 0.39 * smooth(0.022, 0.18, luminance))
        out.paste(pixels(mix(area, ink, opacity)), rect[:2])
        prior = np.asarray(rough.crop(rect), dtype=np.float32) / 255
        rough.paste(pixels(prior + opacity * (0.59 - prior)), rect[:2])
    result = {
        **maps,
        "color": f"{name}_FactoryArmor_C.png",
        "rough": f"{name}_FactoryArmor_R.png",
    }
    out.save(dest / result["color"], compress_level=2)
    rough.save(dest / result["rough"], compress_level=2)
    return result


def executioner_inserts(parts, image_size):
    """Paint the separate machined eye housings, intake louvers and jaw mechanisms.

    The donor splits these pieces at their UV seams. Follow the dome surface first
    so the cheekbone and nose retain a continuous ivory shell around the hardware.
    """
    from collections import defaultdict, deque

    faces = [
        face for part in parts for face in part.faces if face.finish == "DeathMask"
    ]
    edges = defaultdict(list)
    limits = []
    for index, face in enumerate(faces):
        corners = np.rint(np.column_stack((face.points, face.uv)) * 2000).astype(int)
        keys = [tuple(corner) for corner in corners]
        perimeter = [tuple(sorted((keys[j - 1], keys[j]))) for j in range(3)]
        limits.append(perimeter)
        for edge in perimeter:
            edges[edge].append(index)

    # A point on the brow dome, well forward of the antenna and rear housings.
    dome = max(
        range(len(faces)),
        key=lambda i: (
            faces[i].points.mean(0)[2] if faces[i].points.mean(0)[1] > 1.1 else 0
        ),
    )
    shell = {dome}
    queue = deque([dome])
    while queue:
        for edge in limits[queue.popleft()]:
            for other in edges[edge]:
                if other not in shell:
                    shell.add(other)
                    queue.append(other)

    mask = Image.new("L", image_size)
    draw = ImageDraw.Draw(mask)
    for index, face in enumerate(faces):
        if index not in shell and face.points[:, 2].mean() < 17.0:
            draw.polygon([tuple(uv * image_size) for uv in face.uv], fill=255)
    # Carry each insert's paint through the UV margin for filtered closeups.
    return mask.filter(ImageFilter.MaxFilter(5))


def death_mask(name, parts, source, dest, maps):
    """Keep engraved cavities, lift the enamel across the actual face's UV islands."""
    im = Image.open(source / maps["color"]).convert("RGB")
    # The skull samples a small part of the 4K atlas. Bake only occupied tiles,
    # including a generous mip apron, so unrelated body detail costs no disk space.
    grid = 64
    tiles = Image.new("L", (grid, grid))
    brush = ImageDraw.Draw(tiles)
    for part in parts:
        for face in part.faces:
            if face.finish == "DeathMask":
                brush.polygon([tuple(uv * grid) for uv in face.uv], fill=255)
    tiles = np.asarray(tiles.filter(ImageFilter.MaxFilter(3)))
    tint = rgb(PALETTES[name]["DeathMask"][0])
    enamel_threshold = {"Deathbringer": 0.19, "Hellforged": 0.43, "Harbinger": 0.29}[
        name
    ]
    out = Image.new("RGB", im.size, tuple((tint * 110).astype(int)))
    graphite = executioner_inserts(parts, im.size) if name == "Deathbringer" else None
    for row, col in zip(*np.nonzero(tiles)):
        rect = (
            col * im.width // grid,
            row * im.height // grid,
            (col + 1) * im.width // grid,
            (row + 1) * im.height // grid,
        )
        c = np.asarray(im.crop(rect), dtype=np.float32) / 255
        luminance = c @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
        coat = smooth(0.015, enamel_threshold, luminance)
        finish = tint * (0.68 + 0.32 * np.minimum(luminance, 1))[..., None]
        color = mix(c * 0.84, finish, coat)
        if graphite is not None:
            coverage = np.asarray(graphite.crop(rect), dtype=np.float32) / 255
            # Blued steel keeps the donor's fine cast wear and stamped cavities.
            metal = (
                c * 0.31 + rgb("1a2126") * (0.27 + 0.54 * np.sqrt(luminance))[..., None]
            )
            color = mix(color * 0.94, metal, coverage)
        out.paste(pixels(color), rect[:2])
    filename = f"{name}_DeathMask_C.png"
    out.save(dest / filename, compress_level=2)
    return {**maps, "color": filename}
