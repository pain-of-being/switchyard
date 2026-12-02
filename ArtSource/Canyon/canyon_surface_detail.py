"""Prepare aligned, linear material-detail tiles from the project's CC0 terrain scans."""
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageFilter

from retail_terrain import SIDE, UNITS, sectors

SCANS = Path(__file__).resolve().parents[1] / "Range" / "Scans"
SIZE = 1024
# The physical width of each Poly Haven capture, in metres.
SURFACES = {
    "Cliff": ("cliff_side", 1.8, ("desert_rockcliff_large_a",)),
    "Silt": ("mud_cracked_dry_riverbed_002", 2., ("desert_cracked_b",)),
    "Pebbles": ("dry_river_pebbles", 2., ("desert_beachrock_a", "desert_beachrock_b", "desert_river_erotion_a")),
    "Soil": ("red_laterite_soil_stones", 2., ("desert_dirt_a", "desert_dirt_b")),
}


def resized(path):
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB").resize((SIZE, SIZE), Image.Resampling.BOX), dtype=np.float32) / 255.


def pack_scan(source, output):
    colour = resized(source / "Diffuse.jpg")
    linear = np.where(colour <= .04045, colour / 12.92, ((colour + .055) / 1.055) ** 2.4)
    light = np.log2(np.maximum(linear @ np.array([.2126, .7152, .0722], dtype=np.float32), .001))
    # Remove the broad tint/exposure of the photograph. A periodic blur keeps the tile seamless.
    freq2 = np.fft.fftfreq(SIZE)[:, None] ** 2 + np.fft.rfftfreq(SIZE)[None, :] ** 2
    low_pass = np.exp(-2. * (np.pi * SIZE / 10.) ** 2 * freq2)
    grain = light - np.fft.irfft2(np.fft.rfft2(light) * low_pass, s=light.shape)
    normal = resized(source / "nor_dx.jpg") * 2. - 1.
    normal /= np.maximum(np.linalg.norm(normal, axis=2, keepdims=True), .001)
    rough = resized(source / "arm.jpg")[:, :, 1]
    # A single linear fetch supplies DX normal XY, roughness, and luminance detail in stops.
    rgba = np.dstack((normal[:, :, :2] * .5 + .5, rough, .5 + np.clip(grain, -1.5, 1.5) / 3.))
    Image.fromarray(np.rint(rgba * 255.).astype(np.uint8)).save(output)
    return round(float(rough.mean()), 6)


def sandstone_beds(output):
    """Author a wrapping 32 × 16 m sandstone exposure, with normals derived from its relief in metres."""
    u = np.arange(SIZE, dtype=np.float32)[None, :] / SIZE
    v = u.T
    tau = 2. * np.pi
    rng = np.random.default_rng(1917)

    def weather(cols, rows):
        # Smooth, periodic variation in the exposure and fracture of each bed.
        grid = rng.random((rows, cols), dtype=np.float32)
        x, y = u*cols, v*rows
        ix, iy = x.astype(int), y.astype(int)
        fx, fy = x-ix, y-iy
        fx, fy = fx*fx*(3.-2.*fx), fy*fy*(3.-2.*fy)
        a = (1.-fx)*grid[iy, ix] + fx*grid[iy, (ix+1) % cols]
        b = (1.-fx)*grid[(iy+1) % rows, ix] + fx*grid[(iy+1) % rows, (ix+1) % cols]
        return (1.-fy)*a + fy*b

    coarse, fine = weather(5, 7), weather(17, 19)
    strata = v + .014*np.sin(tau*u) + .007*np.sin(tau*(2.*u + v)) + .020*(coarse-.5) + .005*(fine-.5)
    relief = np.zeros((SIZE, SIZE), dtype=np.float32)
    mineral = np.zeros_like(relief)
    # Hard beds protrude above softer stone. Their thickness and exposure change along strike.
    for i, (centre, width, ledge) in enumerate(((.055,.035,.13), (.125,.014,.06), (.215,.065,.22),
            (.355,.028,.10), (.424,.012,.06), (.515,.073,.20), (.650,.019,.11), (.735,.040,.16),
            (.817,.013,.05), (.925,.038,.14))):
        exposure = np.clip(.65 + .34*np.sin(tau*(u + i*.37)) + .78*(coarse-.5) + .29*(fine-.5), .12, 1.1)
        depth = abs((strata - centre + .5) % 1. - .5) / (width*exposure)
        t = np.clip((1. - depth) / .44, 0., 1.)
        shelf = t*t*(3. - 2.*t) * np.clip(2.6*coarse + .9*fine - .66, 0., 1.)
        relief += ledge*exposure*shelf
        mineral += shelf * (.13 + .16*exposure)
    plane = 4.*u + .24*np.sin(tau*(v+u)) + .14*np.sin(tau*(3.*v-u))
    fractures = np.maximum(0., 1. - 12.*abs(np.sin(tau*plane)))**2
    fractures *= np.clip(.18 + .80*np.sin(tau*(v+2.*u)) + mineral, 0., 1.)
    relief -= .055*fractures
    du = (np.roll(relief,-1,1) - np.roll(relief,1,1)) * (SIZE / 64.)
    dv = (np.roll(relief,-1,0) - np.roll(relief,1,0)) * (SIZE / 32.)
    length = np.sqrt(1. + du*du + dv*dv)
    tone = mineral - mineral.mean() - .48*fractures
    rough = np.clip(.90 - .15*mineral + .045*fractures, 0., 1.)
    rgba = np.stack((.5-.5*du/length, .5-.5*dv/length, rough, .5+tone/3.), axis=2)
    Image.fromarray(np.rint(rgba * 255.).astype(np.uint8)).save(output)


def ground_masks(terrain, family_by_layer, destination):
    leaves, _ = sectors(terrain)
    grid = np.zeros((SIDE * UNITS, SIDE * UNITS), dtype=np.uint8)
    for (east, north), (_, layers) in leaves.items():
        step = UNITS // layers.shape[0]
        grid[north*UNITS:(north+1)*UNITS, east*UNITS:(east+1)*UNITS] = (
            layers.T.repeat(step, axis=0).repeat(step, axis=1))
    # The lower four bits delimit scan families; the upper four delimit original layer IDs.
    # The shader can feather both independently within a cell, including isolated 2 m patches.
    edges = np.zeros_like(grid)
    families = family_by_layer[grid]
    for shift, field in ((0, families), (4, grid)):
        padded = np.pad(field, 1, mode="edge")
        for bit, neighbour in enumerate((padded[1:-1,:-2], padded[1:-1,2:],
                                         padded[2:,1:-1], padded[:-2,1:-1])):  # west, east, north, south
            edges |= (field != neighbour).astype(np.uint8) << (shift+bit)
    # Both maps follow the north-up colour atlas. At a material boundary, the soft field describes
    # what the neighbouring ground contributes to the deposit. The remaining weight is fine soil.
    Image.fromarray(edges[::-1]).save(destination / "T_CanyonDetailCoverage.png")
    ids = {name: i for i, name in enumerate(SURFACES, 1)}
    def soft(mask):
        field = Image.fromarray(mask[::-1].astype(np.uint8) * 255)
        return field.filter(ImageFilter.GaussianBlur(.70)).resize((SIZE, SIZE), Image.Resampling.BOX)
    gravel = soft((families == ids["Pebbles"]) | (families == ids["Cliff"]))
    clay = ImageChops.darker(soft(families == ids["Silt"]), ImageChops.invert(gravel))
    Image.merge("RGB", (gravel, clay, Image.new("L", gravel.size))).save(destination / "T_CanyonDeposits.png")


def prepare(destination, terrain, layers, level_hash):
    destination.mkdir(parents=True, exist_ok=True)
    manifest = {"level_sha256": level_hash, "layers": {}, "surfaces": {}}
    families = np.zeros(256, dtype=np.uint8)
    sandstone_beds(destination / "T_CanyonSandstoneBeds.png")
    for family, (label, (source, span, materials)) in enumerate(SURFACES.items(), 1):
        filename = f"T_Canyon{label}Detail.png"
        rough = pack_scan(SCANS / source, destination / filename)
        manifest["surfaces"][label] = {"file": filename, "span_m": span, "mean_roughness": rough}
        for name, layer in layers.items():
            if layer["material"].rsplit("/", 1)[-1] in materials:
                families[int(name.removeprefix("Layer"))] = family
                manifest["layers"][name] = label
    ground_masks(terrain, families, destination)
    (destination / "Surfaces.json").write_text(json.dumps(manifest, indent=2) + "\n")
