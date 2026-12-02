"""Build the wreck's paint and packed tangent normal XY / roughness / metal maps."""

import json
from contextlib import ExitStack
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from PIL import Image

from forest_cliffs import donor_image, donor_material
from forest_ground import curl_agreement, write_if_changed
from scene import Library


def field(rng, size, cells):
    noise = Image.fromarray(rng.integers(0, 256, cells, dtype=np.uint8))
    return (
        np.asarray(noise.resize(size, Image.Resampling.BICUBIC), dtype=np.float32) / 255
    )


def paint_hull(image):
    # The two continuous blue strakes occupy these bands of the original UV atlas.
    size = (2048, 2048)
    # Alpha stores gloss rather than coverage. Resample it separately to avoid
    # premultiplying blue steel by near-zero gloss along the keel.
    color = image.convert("RGB").resize(size, Image.Resampling.LANCZOS)
    gloss = image.getchannel("A").resize(size, Image.Resampling.LANCZOS)
    pixels = np.dstack((color, gloss)).astype(np.float32) / 255
    rgb = pixels[:, :, :3].copy()
    y, x = np.indices(rgb.shape[:2], dtype=np.float32)
    u, v = x / size[0], y / size[1]
    band = np.maximum(
        np.minimum(v - 0.193, 0.366 - v), np.minimum(v - 0.656, 0.991 - v)
    )
    mask = np.clip(band * 290, 0, 1) * np.clip((rgb[:, :, 2] - rgb[:, :, 0]) * 24, 0, 1)
    rng = np.random.default_rng(719)
    mottling = field(rng, size, (60, 100))
    pits = field(rng, size, (800, 800))
    streaks = field(rng, size, (24, 360))
    row = np.floor(v * 20)
    along = (u * 8 + (row % 2) * 0.5) % 1
    down = (v * 20) % 1
    edge = np.minimum(
        np.minimum(along, 1 - along) * 256, np.minimum(down, 1 - down) * 102.4
    )
    groove = np.exp(-((edge / 1.4) ** 2))
    weld = np.exp(-(((edge - 2.2) / 1.25) ** 2))
    corrosion = np.clip((1 - edge / 11 + 0.9 * mottling + 0.65 * pits - 1.12) * 2, 0, 1)
    runoff = np.exp(-down * 4) * np.clip((streaks - 0.64) * 4, 0, 1)
    oxide = np.clip(corrosion + runoff * 0.38, 0, 1)
    paint = rgb * 1.45 + np.array([0.061, 0.071, 0.075], dtype=np.float32)
    # A remnant of the shipyard stripe gives the long side a readable scale
    # from across the channel. It chips through on the same seams as the paint.
    stripe_distance = np.minimum(abs(v - 0.229), abs(v - 0.708))
    stripe = np.clip((0.005 - stripe_distance) * 1600, 0, 1)
    surviving = np.clip((mottling + 0.42 * pits - 0.34) * 2.4, 0, 1)
    stripe *= surviving
    marking = np.array([0.61, 0.57, 0.45], dtype=np.float32)
    paint = paint * (1 - stripe[:, :, None]) + marking * stripe[:, :, None]
    paint *= (1 + 0.36 * (mottling - 0.5) - 0.28 * groove)[:, :, None]
    rust = np.array([0.38, 0.205, 0.105], dtype=np.float32) * (
        0.64 + 0.53 * pits[:, :, None]
    )
    weathered = paint * (1 - oxide[:, :, None]) + rust * oxide[:, :, None]
    pixels[:, :, :3] = rgb + mask[:, :, None] * (weathered - rgb)
    height = mask * (-1.05 * groove + 0.7 * weld + 0.8 * corrosion * (pits - 0.45))
    dy, dx = np.gradient(height)
    return pixels, np.stack((-dx, -dy), axis=2), mask * oxide


def prepare(game, folder):
    game, folder = Path(game), Path(folder)
    materials = json.loads((folder / "Survey.json").read_text())["scene"]["materials"]
    slots = {}
    with ExitStack() as stack:
        lib = Library(
            game,
            stack.enter_context(ZipFile(game / "Levels/forestcolony/level.pak")),
            folder,
            stack,
        )
        for key, mat in materials.items():
            if "/forestcolony_ship_broken/" not in mat["source_material"]:
                continue
            donor = donor_material(lib, mat["source_material"], mat["submaterial"])
            name = donor["name"].lower()
            # Signage and projecting decal cards retain their dedicated art and coverage.
            if name in ("signage", "decals", "decal", "alphas", "ropes"):
                continue
            files = donor["maps"]
            diffuse = donor_image(lib, files["Diffuse"])
            image = mat["image"]
            hull = "ship_broken_sdf" in image.lower()
            if hull:
                pixels, xy, oxide = paint_hull(diffuse)
                image = "T_FW_HullPaint"
                write_if_changed(
                    folder / "Textures" / (image + ".png"),
                    (pixels.clip(0, 1) * 255).round().astype(np.uint8),
                )
            else:
                pixels = np.asarray(diffuse, dtype=np.float32) / 255
                xy = np.zeros((*pixels.shape[:2], 2), dtype=np.float32)
                red, green, blue = pixels[:, :, :3].transpose(2, 0, 1)
                oxide = np.clip((red - green) * 8, 0, 1) * np.clip(
                    (green - blue) * 12, 0, 1
                )
            if "container" in name:
                # Lift worn paint out of the legacy baked shadow while retaining ribs,
                # stencils, scratches and deep recesses in the donor atlas.
                palettes = {
                    "red": (0.53, 0.18, 0.12),
                    "yellow": (0.58, 0.43, 0.17),
                    "green": (0.23, 0.41, 0.33),
                }
                base = pixels[:, :, :3]
                shade = base.mean(axis=2)
                variation = np.sqrt(shade.clip(0, 1))
                pigment = palettes.get(name.split("_")[-1], (0.40, 0.34, 0.24))
                chroma = np.ptp(base, axis=2)
                coverage = np.clip(chroma * 11 + 0.18, 0, 1)
                finish = base * 1.45 + variation[:, :, None] * (
                    0.18 + coverage[:, :, None] * np.array(pigment)
                )
                image = "T_FW_Paint_" + image[2:]
                write_if_changed(
                    folder / "Textures" / (image + ".png"),
                    (np.dstack((finish, pixels[:, :, 3])).clip(0, 1) * 255)
                    .round()
                    .astype(np.uint8),
                )
            if "Bumpmap" in files:
                normal = donor_image(lib, files["Bumpmap"]).resize(
                    (xy.shape[1], xy.shape[0])
                )
                xy = np.asarray(normal, dtype=np.float32)[:, :, :2] / 127.5 - 1
                if curl_agreement(xy) < -0.1:
                    xy[:, :, 1] *= -1
            gloss = pixels[:, :, 3]
            if name.startswith("ship_inside") and "Specular" in files:
                spec = donor_image(lib, files["Specular"])
                gloss = np.asarray(spec.convert("L"), dtype=np.float32) / 255
            roughness = np.clip(0.77 - 0.49 * gloss + 0.17 * oxide, 0.29, 0.95)
            metal = np.clip(0.13 + 0.42 * gloss - 0.40 * oxide, 0.02, 0.66)
            if name == "window":
                roughness = np.clip(0.46 - 0.27 * gloss, 0.2, 0.46)
                metal *= 0.12
            packed = np.dstack((xy * 0.5 + 0.5, roughness, metal))
            surface = "T_FW_" + mat["image"].split("_", 1)[1]
            write_if_changed(
                folder / "Textures" / (surface + ".png"),
                (packed.clip(0, 1) * 255).round().astype(np.uint8),
            )
            slots[key] = dict(image=image, surface=surface)
    if not slots:
        raise ValueError("No Forest Colony wreck material slots in the survey")
    (folder / "ForestWreck.json").write_text(
        json.dumps({"slots": slots}, indent=2) + "\n"
    )
    print(f"Prepared {len(slots)} wreck slots")


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    prepare(args.game, args.folder)
