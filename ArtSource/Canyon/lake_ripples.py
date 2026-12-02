"""Rebuild the shared Canyon water normal and height texture with NumPy and Pillow."""
from pathlib import Path

import numpy as np
from PIL import Image


def lake_ripples(size=1024):
    rng = np.random.default_rng(201710)
    kx, ky = np.meshgrid(np.fft.rfftfreq(size) * size, np.fft.fftfreq(size) * size)
    radius = np.hypot(kx, ky)

    def field(spectrum):
        noise = np.fft.rfft2(rng.standard_normal((size, size)))
        height = np.fft.irfft2(noise * spectrum, s=(size, size), axes=(0, 1))
        return (height - height.mean()) / height.std()

    def waves(cycles, bandwidth, heading):
        angle = np.deg2rad(heading)
        along_wind = (kx * np.cos(angle) + ky * np.sin(angle)) / np.maximum(radius, 1)
        band = np.exp(-0.5 * ((radius - cycles) / bandwidth) ** 2)
        return field(band * (0.05 + 0.95 * along_wind ** 12))

    # On the lake the primary sample spans 118 m. Long crests cross shorter wave trains whose
    # strength varies in wind patches. All fields are periodic at the texture edges.
    patches = np.tanh(field(np.exp(-0.5 * (radius / 3.5) ** 2)))
    height = (waves(31, 12, 25)
              + (0.42 + 0.21 * patches) * waves(65, 24, -3)
              + (0.25 - 0.13 * patches) * waves(108, 33, 46))
    height *= 0.86 + 0.23 * patches
    slopes = np.stack([(np.roll(height, 1, axis) - np.roll(height, -1, axis)) * 0.5
                       for axis in (1, 0)], axis=-1)
    slopes *= 0.30 / np.sqrt(np.mean(slopes ** 2))
    normal = np.dstack((slopes, np.ones_like(height)))
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    foam_height = 0.5 + height / (6 * height.std())
    rgba = np.dstack((normal * 0.5 + 0.5, foam_height))
    return Image.fromarray(np.rint(np.clip(rgba, 0, 1) * 255).astype(np.uint8))


if __name__ == "__main__":
    lake_ripples().save(Path(__file__).with_name("T_CanyonLakeRipples.png"))
