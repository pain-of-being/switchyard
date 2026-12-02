"""Download the small public-source raster and texture inputs for the map studies."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
import json
from math import asinh, cos, radians, tan
from pathlib import Path
from urllib.parse import urlencode
from urllib.request import Request, urlopen


SERVICE = "https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage"
MATERIALS = ("concrete", "rusty_metal_sheet", "rocky_terrain")


def fetch(url):
    request = Request(url, headers={"User-Agent": "Switchyard map study"})
    with urlopen(request, timeout=45) as source:
        return source.read()


def material(root, name):
    listing = json.loads(fetch("https://api.polyhaven.com/files/" + name))
    for kind in ("Diffuse", "nor_gl"):
        path = root / f"{name}_{kind}.jpg"
        if not path.is_file():
            data = fetch(listing[kind]["1k"]["jpg"]["url"])
            if not data.startswith(b"\xff\xd8"):
                raise ValueError(f"Expected JPEG for {name}/{kind}")
            path.write_bytes(data)


def terrain(root):
    path = root / "Toutle3DEP.tif"
    if path.is_file():
        return
    lon, lat = radians(-122.228), radians(46.257)
    east, north = 6378137 * lon, 6378137 * asinh(tan(lat))
    half = 650 / cos(lat)
    query = urlencode({
        "bbox": ",".join(map(str, (east - half, north - half, east + half, north + half))),
        "bboxSR": 3857, "imageSR": 3857, "size": "261,261", "format": "tiff",
        "pixelType": "F32", "interpolation": "RSP_BilinearInterpolation",
        "renderingRule": '{"rasterFunction":"None"}', "f": "image",
    })
    url = SERVICE + "?" + query
    data = fetch(url)
    if data[:4] not in (b"II*\x00", b"MM\x00*"):
        raise ValueError("National Map did not return a TIFF")
    path.write_bytes(data)
    (root / "TerrainSource.txt").write_text(url + "\n")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[3] / "Saved/CustomMapStudies")
    args = parser.parse_args()
    sources = args.output / "Sources"
    sources.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor() as pool:
        jobs = [pool.submit(material, sources, name) for name in MATERIALS]
        jobs.append(pool.submit(terrain, sources))
        for job in jobs:
            job.result()
    print(sources)
