"""Fetch a bounded Dogpatch / Potrero crop from DataSF and the USGS National Map."""

from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor
from datetime import date
from pathlib import Path
import json
import sys
from urllib.parse import urlencode
from urllib.request import Request, urlopen

from pyproj import Transformer

ROOT = Path(__file__).resolve().parents[3]
OUTPUT = ROOT / "Saved/Pier70"
# Longitude, latitude of the local origin in Dogpatch.
CENTER = (-122.3929, 37.7603)
HALF_EXTENT = (840., 640.)  # east, north, in metres
STEP = 4.
CRS = "EPSG:32610"
DEM = "https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage"
SURFACES = ("asphalt_03", "concrete", "corrugated_iron_03", "painted_plaster_wall",
            "red_brick_03", "weathered_plank_siding")


def transform():
    return Transformer.from_crs("EPSG:4326", CRS, always_xy=True)


def download(url):
    request = Request(url, headers={"User-Agent": "Switchyard Pier 70 map prototype"})
    with urlopen(request, timeout=75) as source:
        return source.read()


def vectors(resource, column, columns, west, south, east, north, extra=""):
    query = {
        "$select": columns,
        "$where": f"within_box({column},{north},{west},{south},{east})" + extra,
        "$limit": 25000,
        "$order": ":id",
    }
    url = f"https://data.sf.gov/resource/{resource}.json?" + urlencode(query)
    records = json.loads(download(url))
    if not isinstance(records, list) or not records or len(records) >= query["$limit"]:
        raise ValueError(f"DataSF returned an empty or truncated crop for {resource}")
    return records, url


def fetch(output):
    root = output / "Sources"
    root.mkdir(parents=True, exist_ok=True)
    e, n = transform().transform(*CENTER)
    ex, ny = HALF_EXTENT
    # Include half a cell around the outermost vertices. The pixel centers will land on the grid.
    raster_bounds = (e-ex-STEP/2,n-ny-STEP/2,e+ex+STEP/2,n+ny+STEP/2)
    width, height = (round(2 * p / STEP) + 1 for p in HALF_EXTENT)
    dem_url = DEM + "?" + urlencode({
        "bbox": ",".join(map(str, raster_bounds)), "bboxSR": 32610, "imageSR": 32610,
        "size": f"{width},{height}", "format": "tiff", "pixelType": "F32",
        "interpolation": "RSP_BilinearInterpolation", "renderingRule": '{"rasterFunction":"None"}',
        "f": "image",
    })
    inverse = Transformer.from_crs(CRS, "EPSG:4326", always_xy=True)
    west, south, east, north = inverse.transform_bounds(e-ex-90,n-ny-90,e+ex+90,n+ny+90)
    with ThreadPoolExecutor() as pool:
        dem = pool.submit(download, dem_url)
        buildings = pool.submit(vectors, "ynuv-fyni", "shape", "shape,hgt_median_m,gnd_min_m",
                                west,south,east,north)
        streets = pool.submit(vectors, "3psu-pn9h", "line", "line,street,classcode",
                              west,south,east,north, " AND active = true")
        tiff = dem.result()
        bs, building_url = buildings.result()
        ss, street_url = streets.result()
    if tiff[:4] not in (b"II*\x00", b"MM\x00*"):
        raise ValueError("National Map did not return a TIFF")
    (root / "Terrain.tif").write_bytes(tiff)
    (root / "Buildings.json").write_text(json.dumps(bs, separators=(",", ":"))+"\n")
    (root / "Streets.json").write_text(json.dumps(ss, separators=(",", ":"))+"\n")
    (root / "Sources.json").write_text(json.dumps({
        "retrieved": str(date.today()), "projected_crs": CRS, "local_origin_en_m": [e,n],
        "half_extent_en_m": list(HALF_EXTENT), "sample_spacing_m": STEP, "raster_size": [width,height],
        "terrain": dem_url, "buildings": building_url, "streets": street_url,
    }, indent=2)+"\n")
    print(f"Fetched {width}×{height} elevations, {len(bs)} DataSF footprints, {len(ss)} DataSF street segments.")


def fetch_surfaces(output):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from Custom.fetch import material

    destination = output / "Sources"
    destination.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor() as pool:
        list(pool.map(lambda name: material(destination, name), SURFACES))
    print(f"Prepared {len(SURFACES)} Poly Haven surface scans at {destination}.")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    parser.add_argument("--surfaces-only", action="store_true", help="Keep the downloaded map survey and fetch textures.")
    args = parser.parse_args()
    if not args.surfaces_only:
        fetch(args.output)
    fetch_surfaces(args.output)
