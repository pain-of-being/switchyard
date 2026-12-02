"""Translate Forest Colony's beach light probe, water volumes and placed stream/cloud materials."""

import json
from pathlib import PurePosixPath
import struct
import xml.etree.ElementTree as ET

import numpy as np
from PIL import Image

from scene import vector
import retail_environment as env
import forest_spray


def _material(library, name, submaterial=None):
    path = name.lower().removesuffix(".mtl") + ".mtl"
    root = ET.fromstring(library.raw(path))
    if submaterial is None:
        return root
    return root.findall("SubMaterials/Material")[submaterial]


def _normal(library, path, folder):
    key = library.texture(path)
    if not key:
        raise ValueError(f"Missing Forest water normal {path}")
    label = "T_Forest_" + PurePosixPath(key).stem + "_N"
    destination = folder / "Textures" / (label + ".png")
    if not destination.exists():
        with library.image(key) as image:
            xy = np.asarray(image.convert("RGB"), dtype=np.float32)[:, :, :2] / 127.5 - 1.0
        z = np.sqrt(np.maximum(0.0, 1.0 - np.sum(xy * xy, axis=2, keepdims=True)))
        rgb = np.clip(np.rint((np.concatenate((xy, z), axis=2) + 1.0) * 127.5), 0, 255)
        Image.fromarray(rgb.astype(np.uint8)).save(destination)
    return label


def _sky_bands(lighting, library):
    faces, disc = env.read_probe(library.raw(lighting["probe"]))
    directions, weights = env.unreal_longlat_directions(512, 256)
    pixels = env.lookup(faces, directions)
    up = np.maximum(directions[:, 2], 0.0) * weights
    sky_scale = np.dot(lighting["sky"], env.LUMA) / np.dot(np.average(pixels, axis=0, weights=up), env.LUMA)
    z = env.face_directions(faces.shape[1])[..., 2]
    red, green, blue = np.moveaxis(faces, -1, 0)
    # Exclude land, white clouds and sun from the clear-sky backing. The level has its own large cloud mesh.
    clear = (blue > 1.25 * red) & (blue > green) & ~disc
    elevation = np.degrees(np.arcsin(z))
    bands = []
    for lo, hi in ((0, 6), (6, 12), (12, 20), (20, 35), (35, 55), (55, 75), (75, 90)):
        sample = faces[clear & (elevation >= lo) & (elevation < hi)]
        if len(sample) >= 24:
            bands.append(dict(degrees=(lo + hi) * 0.5, rgb=(np.median(sample, axis=0) * sky_scale).tolist(),
                              texels=len(sample)))
    if len(bands) < 2:
        raise ValueError("Forest's beach probe has insufficient unobscured sky")
    return bands


def _scroll(texture):
    mod = texture.find("TexMod")
    if mod is None:
        return [0.0, 0.0]
    speed = []
    for axis in ("U", "V"):
        prefix = f"TexMod_{axis}Oscillator"
        mode = int(mod.get(prefix + "Type", "0"))
        if mode not in (0, 2):
            raise ValueError(f"Unexpected Forest river UV oscillator {mode}")
        # Cry's constant mode advances amplitude * (elapsed time * rate).
        speed.append(float(mod.get(prefix + "Rate", "0")) * float(mod.get(prefix + "Amplitude", "0"))
                     if mode == 2 else 0.0)
    return speed


def refresh_flow_parameters(records, flows, library):
    """Read the Illum DIRTLAYER inputs only for the placed streams that select that variant."""
    for key, flow in flows.items():
        if "detail" not in flow:
            continue
        record = records[key]
        material = _material(library, record["source_material"], record["submaterial"])
        params = material.find("PublicParams")
        flow["detail"].update(tint=vector(params.get("DirtTint")).tolist(),
                              strength=float(params.get("DirtStrength")),
                              alpha_influence=float(params.get("DirtMapAlphaInfluence")))


def _flow_geometry(folder, materials):
    """Index the exact local triangles; survey.scene.prototypes supplies every placed transform by mesh name."""
    result = []
    for path in sorted((folder / "Geometry").glob("Scenery_*.glb")):
        with path.open("rb") as stream:
            magic, version, _, size, kind = struct.unpack("<4sIII4s", stream.read(20))
            if (magic, version, kind) != (b"glTF", 2, b"JSON"):
                raise ValueError(f"Invalid Forest scene geometry in {path}")
            model = json.loads(stream.read(size))
        slots = [m["name"] for m in model["materials"]]
        for mesh in model["meshes"]:
            indices = [i for i, p in enumerate(mesh["primitives"]) if slots[p["material"]] in materials]
            if indices:
                result.append(dict(file=path.name, mesh=mesh["name"], primitives=indices))
    return result


def prepare(mission, terrain, origin, library, folder, lighting, water_surface):
    """Enrich the map survey after the generic scene pass has resolved its actually placed material slots."""
    source, _ = env.read_mission(mission)
    values = source["values"]
    animation = source["environment"]["OceanAnimation"]
    ocean = lighting["ocean"]["Material"].lower()
    ocean_mat = _material(library, ocean)
    wave = ocean_mat.find("Textures/Texture[@Map='Bumpmap']")
    result = dict(wave_normal=_normal(library, wave.get("File"), folder), flows={}, wave_source=wave.get("File"))
    wind = vector(source["environment"]["EnvState"]["WindVector"])[[1, 0]]
    wind /= max(1e-8, np.linalg.norm(wind))
    fog_by_slot = {}
    for volume in water_surface["volumes"]:
        name, density = volume["material"], volume["fog_density"]
        if name in fog_by_slot and fog_by_slot[name] != density:
            raise ValueError(f"Forest water material {name} has inconsistent fog densities")
        fog_by_slot[name] = density
    for slot, spec in water_surface["materials"].items():
        m = _material(library, spec["material"])
        p = m.find("PublicParams").attrib
        is_ocean = spec["material"].removesuffix(".mtl") == ocean
        density = values["Ocean fog density"] if is_ocean else fog_by_slot[slot]
        body = np.array(spec["color"]) * (values["Ocean fog color multiplier"] if is_ocean else 1.0)
        # Match Beer extinction over one metre of the source fog. Unreal expects inverse centimetres.
        extinction = density * 0.01
        albedo = np.clip(body, 0.0, 1.0)
        spec["scattering_cm"] = (extinction * albedo).tolist()
        spec["absorption_cm"] = (extinction * (1.0 - albedo)).tolist()
        spec["roughness"] = (2.0 / (spec["shininess"] + 2.0)) ** 0.25
        spec["specular_ue"] = min(1.0, float(p["FresnelBias"]) * float(p["ReflectionScale"]) / 0.08)
        # UE surface tuning: metre-scale world tiling for the ocean's authored normal, with a shorter,
        # quieter repeat on the sheltered pools. The second octave retains the source detail ratio.
        wavelength = float(animation["WavesSize"]) * float(p["Tilling"]) if is_ocean else 2.5
        speed = 0.15 * float(animation["WindSpeed"]) if is_ocean else abs(float(p["WaterVolumeFlowSpeed"]))
        spec["wave"] = [wavelength, float(p["DetailTilling"]), float(p["NormalsScale"]) * 0.35,
                        float(p["DetailNormalsScale"])]
        spec["velocity"] = (wind * speed).tolist()
    sky = dict(bands=_sky_bands(lighting, library))
    for slot, spec in library.finishes.items():
        path = spec["source_material"].lower()
        stem = PurePosixPath(path).stem
        if "forestcolony_waterfall/" in path and stem.startswith("forestcolony_water_rapids"):
            m = _material(library, path, spec["submaterial"])
            diffuse = m.find("Textures/Texture[@Map='Diffuse']")
            bump = m.find("Textures/Texture[@Map='Bumpmap']")
            if diffuse is not None and bump is not None:
                flow = dict(normal=_normal(library, bump.get("File"), folder),
                    speed=_scroll(diffuse), roughness=(2.0 / (float(m.get("Shininess")) + 2.0)) ** 0.25)
                flow["specular"] = float(np.mean(vector(m.get("Specular", "0,0,0"))))
                detail = m.find("Textures/Texture[@Map='Custom']")
                if detail is not None and "%DIRTLAYER" in m.get("StringGenMask", ""):
                    mod = detail.find("TexMod")
                    flow["detail"] = dict(image=library.export_texture(library.texture(detail.get("File"))),
                        tile=[float(mod.get("TileU", 1)), float(mod.get("TileV", 1))], speed=_scroll(detail))
                result["flows"][slot] = flow
        elif stem == "forestcolony_skydome_a" and spec["shader"] == "distanceclouds":
            m = _material(library, path, spec["submaterial"])
            if not int(m.get("GenMask", "0"), 16) & 2:
                raise ValueError("Forest's native cloud sheet is no longer the SIMPLE shader variant")
            sky["cloud_slot"] = slot
            sky["cloud_opacity"] = float(m.find("PublicParams").get("Opacity"))
    if not result["flows"] or "cloud_slot" not in sky:
        raise ValueError("Forest's native river sheets or placed cloud dome did not resolve")
    refresh_flow_parameters(library.finishes, result["flows"], library)
    result["surface_geometry"] = dict(ocean_height_cry_m=terrain.sea, origin_cry_m=origin.tolist(),
        horizontal="Water.glb", flow_primitives=_flow_geometry(folder, result["flows"]))
    if not result["surface_geometry"]["flow_primitives"]:
        raise ValueError("No exported river sheet triangles match Forest's water materials")
    result["spray"] = forest_spray.prepare(mission, origin, library)
    water_surface["forest"] = result
    lighting["forest_sky"] = sky
