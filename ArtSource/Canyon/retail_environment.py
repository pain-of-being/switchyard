"""Export the morning sun, sky, fog and horizon of a local MWO Canyon Network level.

    python retail_environment.py "<client>/Game" [--output DIR] [--any-release]

Reads the level's own mission file and environment probe, and writes to Saved/ClassicCanyon2017/Environment:

    Environment.json        every source value, the Unreal settings derived from them, and how each was derived
    T_ClassicAmbient.hdr    the level's environment probe as a latitude-longitude map in Unreal's layout
    ClassicAmbient.png      the same map tone-mapped, for looking at
    Clouds.glb              the level's distance-cloud sheets
    Horizon.glb             the distant city, industry, cloud and planet set pieces, when SkyBoxes_ig.pak is present
    Materials.json, Textures/*.png   the textured-scenery contract for the two GLBs

Everything written is retail game content for the private local port. Scripts/ImportClassicEnvironment.py applies it.
"""
import argparse
import collections
import hashlib
import json
import math
import os
import re
import struct
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image

import retail_materials
import retail_scenery as base

ROOT = Path(__file__).resolve().parents[2]
CLASSIC_LEVEL_SHA1 = '1c545451afce03842de9dd9a3148ea6218c197ce'   # 19 October 2017, Steam manifest 1219386698088270022
HORIZON_PAK = 'SkyBoxes_ig.pak'
# The arena's sun stays at the project's own brightness. Every other brightness follows from the level's ratios.
SUN_INTENSITY = 2.8
# UE dynamic skylight gain, measured on the shaded western arch and two training mechs.
CANYON_SKYLIGHT_INTENSITY = 1.7
MAX_SIDE = 1024
LUMA = np.array([.2126, .7152, .0722])


# --- Mission file ----------------------------------------------------------------------------------------------

def numbers(text):
    return [float(v) for v in text.split(',')]


def read_mission(root):
    """The environment block, the time-of-day values as the level stores them, and the sky objects."""
    tod = root.find('TimeOfDay')
    hours = float(tod.get('Time'))
    values, drift = {}, {}
    for variable in tod:
        stored = variable.get('Value') if variable.get('Value') is not None else variable.get('Color')
        stored = numbers(stored)
        values[variable.get('Name')] = stored[0] if len(stored) == 1 else stored
        # Each variable also carries its curve over the day. The stored value should sit on it at the level's hour.
        spline = variable.find('Spline')
        keys = [k.split(':') for k in spline.get('Keys', '').split(',') if k] if spline is not None else []
        if len(keys) > 1:
            times = [float(k[0]) for k in keys]
            points = np.array([[float(v.strip('()')) for v in k[1:-1]] for k in keys])
            at = [np.interp(hours / 24., times, points[:, i]) for i in range(points.shape[1])]
            scale = max(1e-6, float(np.abs(points).max()))
            drift[variable.get('Name')] = float(np.abs(np.array(at) - np.array(stored)).max() / scale)
    environment = {child.tag: dict(child.attrib) for child in root.find('Environment')}
    clouds, probes = [], []
    for item in root.find('Objects'):
        if item.get('Type') == 'DistanceCloud':
            clouds.append(dict(name=item.get('Name'), material=item.get('Material'), position=numbers(item.get('Pos')),
                rotate=numbers(item.get('Rotate', '1,0,0,0')), half_size=numbers(item.get('Scale', '1,1,1'))))
        elif item.get('EntityClass') == 'EnvironmentLight':
            advanced = item.find('Properties/OptionsAdvanced')
            properties = item.find('Properties')
            probes.append(dict(name=item.get('Name'), position=numbers(item.get('Pos')),
                radius=float(properties.get('Radius', 0)), active=properties.get('bActive') == '1',
                cubemap=advanced.get('texture_deferred_cubemap', '') if advanced is not None else ''))
    return dict(hours=hours, mission_time=root.get('Time'), environment=environment, values=values,
        clouds=sorted(clouds, key=lambda c: c['name']), probes=probes), drift


# --- Sun -------------------------------------------------------------------------------------------------------

def rotation(axis, angle):
    c, s = math.cos(angle), math.sin(angle)
    return np.array({'x': [[1, 0, 0], [0, c, -s], [0, s, c]], 'y': [[c, 0, s], [0, 1, 0], [-s, 0, c]],
        'z': [[c, -s, 0], [s, c, 0], [0, 0, 1]]}[axis])


def sun_direction(hours, sun_rotation, longitude):
    """Unit vector toward the sun in MWO axes, as the engine turns the hour and the level's two angles into it.

    The sun rides a great circle: it rises opposite the heading sun_rotation and the circle leans 90 - longitude
    degrees from upright. Checked against the sun's own image in the level's environment probe."""
    turn = (hours + 12.) / 24. * 2. * math.pi
    matrix = rotation('z', turn) @ rotation('x', .5 * math.pi - math.radians(longitude)) @ rotation('y', -math.radians(sun_rotation))
    x, y, z = np.array([0., 1., 0.]) @ matrix
    return np.array([x, -z, y])


def to_unreal(direction):
    """An MWO direction in Unreal axes: the port swaps X and Y."""
    return np.array([direction[1], direction[0], direction[2]])


# --- Environment probe -----------------------------------------------------------------------------------------

def read_probe(data):
    """The six faces of an uncompressed BGRA cube map, linear and relative: colour times its stored range byte.

    The colour bytes are taken as linear light. Read that way the probe's lit ground and clear sky have the colour
    ratios the level's own sun and sky values predict; read as display-encoded they come out far too saturated."""
    magic, size, flags, height, width = struct.unpack_from('<4s4I', data, 0)
    mips = max(1, struct.unpack_from('<I', data, 28)[0])
    bits, red, green, blue, alpha = struct.unpack_from('<5I', data, 88)
    caps2 = struct.unpack_from('<I', data, 112)[0]
    if (magic, bits, red, green, blue, alpha) != (b'DDS ', 32, 0xff0000, 0xff00, 0xff, 0xff000000) or caps2 & 0xfc00 != 0xfc00:
        raise ValueError('The environment probe is not an uncompressed six-face cube map')
    face_bytes = sum(max(1, width >> m) * max(1, height >> m) * 4 for m in range(mips))
    faces, sun = [], []
    for face in range(6):
        pixels = np.frombuffer(data, np.uint8, width * height * 4, 128 + face * face_bytes).reshape(height, width, 4)
        faces.append(pixels[:, :, [2, 1, 0]] / 255. * (pixels[:, :, 3:4] / 255.))
        sun.append(pixels[:, :, 3] == 255)
    return np.array(faces), np.array(sun)


def face_directions(size):
    """MWO direction of every texel of every face. The probe is looked up with the world direction itself."""
    t = (np.arange(size) + .5) / size * 2. - 1.
    sc, tc = np.meshgrid(t, t)
    one = np.ones_like(sc)
    faces = [(one, -tc, -sc), (-one, -tc, sc), (sc, one, tc), (sc, -one, -tc), (sc, -tc, one), (-sc, -tc, -one)]
    out = np.array([np.stack(f, axis=-1) for f in faces])
    return out / np.linalg.norm(out, axis=-1, keepdims=True)


def lookup(faces, directions):
    """Samples the cube with MWO directions (N, 3), nearest texel."""
    size = faces.shape[1]
    x, y, z = directions[:, 0], directions[:, 1], directions[:, 2]
    ax, ay, az = np.abs(x), np.abs(y), np.abs(z)
    out = np.zeros((len(directions), faces.shape[-1]))
    major = np.where((ax >= ay) & (ax >= az), 0, np.where(ay >= az, 1, 2))
    for face, (pick, sc, tc, ma) in enumerate((
            ((major == 0) & (x > 0), -z, -y, ax), ((major == 0) & (x <= 0), z, -y, ax),
            ((major == 1) & (y > 0), x, z, ay), ((major == 1) & (y <= 0), x, -z, ay),
            ((major == 2) & (z > 0), x, -y, az), ((major == 2) & (z <= 0), -x, -y, az))):
        col = np.clip(((sc[pick] / ma[pick] + 1.) * .5 * size).astype(int), 0, size - 1)
        row = np.clip(((tc[pick] / ma[pick] + 1.) * .5 * size).astype(int), 0, size - 1)
        out[pick] = faces[face, row, col]
    return out


def unreal_longlat_directions(width, height):
    """MWO direction of every pixel of a latitude-longitude map laid out as Unreal reads one.

    Unreal looks a direction up at u = (1 + atan2(X, -Y) / pi) / 2, v = acos(Z) / pi in its own axes."""
    u = (np.arange(width) + .5) / width
    v = (np.arange(height) + .5) / height
    phi, theta = np.meshgrid((2. * u - 1.) * math.pi, v * math.pi)
    unreal = np.stack([np.sin(theta) * np.sin(phi), -np.sin(theta) * np.cos(phi), np.cos(theta)], axis=-1)
    return unreal[:, :, [1, 0, 2]].reshape(-1, 3), np.sin(theta).reshape(-1)


def write_hdr(path, image):
    """A Radiance RGBE picture, run-length scanlines with literal runs only."""
    height, width = image.shape[:2]
    peak = image.max(axis=-1)
    exponent = np.where(peak > 1e-32, np.floor(np.log2(np.maximum(peak, 1e-32))) + 1, 0)
    scale = np.where(peak > 1e-32, 256. / 2. ** exponent, 0.)
    rgbe = np.concatenate([np.clip(image * scale[..., None], 0, 255), np.where(peak > 1e-32, exponent + 128, 0)[..., None]],
        axis=-1).astype(np.uint8)
    with open(path, 'wb') as f:
        f.write(b'#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %d +X %d\n' % (height, width))
        for row in rgbe:
            f.write(bytes([2, 2, width >> 8, width & 255]))
            for channel in range(4):
                line = row[:, channel].tobytes()
                for start in range(0, width, 128):
                    piece = line[start:start + 128]
                    f.write(bytes([len(piece)]) + piece)


# --- Fog -------------------------------------------------------------------------------------------------------

def height_fog(values, exposure, probe, view_distance):
    """Match horizontal extinction at the native probe over a measured ramp distance."""
    low = min(max(values['Fog layer density (bottom)'], 1e-5), 1.)
    high = min(max(values['Fog layer density (top)'], 1e-5), 1.)
    bottom, top = values['Fog height (bottom)'], values['Fog height (top)']
    top = max(top, bottom + 1.)
    slope = (math.log(high) - math.log(low)) / (top - bottom)
    extinction = .01 * values['Volumetric fog: Global density'] * low
    ramp_start = values['Volumetric fog: Ramp start']
    ramp_end = values['Volumetric fog: Ramp end']
    influence = min(1., max(0., values['Volumetric fog: Ramp influence']))
    height = float(probe['position'][2]) if probe else bottom
    # With no measurable attenuation at the near endpoint, match the far endpoint instead.
    match_near = ramp_start > 0. and influence < 1.
    distance = ramp_start if match_near else max(ramp_end, 1.)
    optical_depth = extinction * math.exp(slope * (height - bottom)) * distance
    # The donor VolumetricFog shader multiplies opacity by lerp(1-influence, 1, u*(2-u)).
    # u is zero at ramp_start and one at ramp_end.
    weight = 1. - influence if match_near else 1.
    opacity = -math.expm1(-optical_depth) * weight
    fraction = -math.log1p(-opacity) / optical_depth if optical_depth > 0. and weight < 1. else 1.
    # UE HeightFogCommon integrates a horizontal ray with ln(2), then uses exp2 for transmission.
    # Component density is divided by 1000; one metre of ray is 100 Unreal centimetres.
    density = 10. * extinction * fraction / math.log(2.) ** 2
    colour = np.array(values['Fog color']) * values['Fog color multiplier']
    radial = np.array(values['Fog color (radial)']) * values['Fog color (radial) multiplier']
    return dict(density=density, height_falloff=-slope * 10. / math.log(2.),
        height_mwo=bottom, height_unreal_cm=(bottom - float(base.ORIGIN[2])) * 100.,
        max_opacity=min(1., values['Volumetric fog: Final density clamp']),
        inscattering=(colour * exposure).tolist(), directional_inscattering=(radial * exposure).tolist(),
        start_distance_cm=0., cutoff_distance_cm=max(0., view_distance) * 100.,
        source_ramp_metres=[ramp_start, ramp_end], source_ramp_influence=float(influence),
        opacity_match=dict(distance_metres=distance, height_mwo=height, opacity=opacity))


# --- Clouds and horizon ----------------------------------------------------------------------------------------

def quaternion_matrix(w, x, y, z):
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


class Slots:
    """Material slots for the GLBs and their Materials.json records, one per source texture and tint."""

    def __init__(self, library, output):
        self.library, self.output = library, output
        self.records, self.by_key, self.taken = {}, {}, collections.Counter()

    def slot(self, entry, origin, group):
        diffuse = self.library.texture(entry['maps'].get('Diffuse', '')) if entry['maps'].get('Diffuse') else None
        if diffuse is None:
            return None
        key = (diffuse, tuple(entry['tint']), tuple(entry['tile']), entry['alpha_test'], entry['opacity'], entry['shader'])
        if key not in self.by_key:
            stem = 'CE_' + re.sub(r'[^A-Za-z0-9]+', '_', re.sub(r'_(dif|diff|sdf)$', '', os.path.basename(diffuse)[:-4])).strip('_')
            self.taken[stem] += 1
            name = stem if self.taken[stem] == 1 else '%s_v%d' % (stem, self.taken[stem])
            self.by_key[key] = name
            self.records[name] = dict(diffuse=None, source_texture=diffuse, tint=list(key[1]), tile=list(key[2]),
                alpha_test=key[3], opacity=key[4], shader=key[5], surface=entry['surface'], features=entry['features'],
                parameters=entry.get('parameters', {}), triangles=0, sources=[], groups=[],
                other_maps={k: v for k, v in entry['maps'].items() if k != 'Diffuse'})
        record = self.records[self.by_key[key]]
        if origin not in record['sources']:
            record['sources'].append(origin)
        if group not in record['groups']:
            record['groups'].append(group)
        return self.by_key[key]

    def write_textures(self):
        (self.output / 'Textures').mkdir(parents=True, exist_ok=True)
        for record in self.records.values():
            image = self.library.image(record['source_texture'])
            image.load()
            record['source_size'] = list(image.size)
            # Sky cards and cutouts carry their shape in alpha. Elsewhere the alpha of these maps is gloss.
            alpha = record['alpha_test'] > 0. or record['opacity'] < 1. or record['shader'].lower() == 'distanceclouds'
            image = image.convert('RGBA' if alpha else 'RGB')
            if record['shader'].lower() == 'distanceclouds' and image.getchannel('A').getextrema() == (255, 255):
                # Two sheets use an RGB-only density map. Clear sky is black in that map.
                density = np.asarray(image.convert('L'), dtype=np.float32) / 255.
                density = np.where(density <= .04045, density / 12.92, ((density + .055) / 1.055) ** 2.4)
                y, x = np.ogrid[:image.height, :image.width]
                edge = np.minimum(np.minimum(x, image.width - 1 - x), np.minimum(y, image.height - 1 - y))
                feather = np.clip(edge / max(1., min(image.size) * .02), 0., 1.)
                image.putalpha(Image.fromarray(np.rint(255. * density * feather).astype(np.uint8)))
            if max(image.size) > MAX_SIDE:
                scale = MAX_SIDE / max(image.size)
                image = image.resize((max(1, round(image.size[0] * scale)), max(1, round(image.size[1] * scale))), Image.LANCZOS)
            record['diffuse'] = 'Textures/%s.png' % os.path.basename(record['source_texture'])[:-4]
            record['size'] = list(image.size)
            image.save(self.output / record['diffuse'])


def material_parameters(library, path):
    """The shader parameters of a material file, which the shared reader leaves out."""
    key = path.lower().replace('\\', '/')
    key = key if key.endswith('.mtl') else key + '.mtl'
    if key not in library.files:
        return []
    root = ET.fromstring(library.files[key][0].read(library.files[key][1]).decode('utf8', 'replace'))
    subs = root.find('SubMaterials')
    out = []
    for material in (subs if subs is not None else [root]):
        public = material.find('PublicParams')
        out.append({k: float(v) for k, v in public.attrib.items() if re.fullmatch(r'-?[\d.]+(e-?\d+)?', v)} if public is not None else {})
    return out


def export_clouds(mission, library, slots, output):
    """Each distance cloud is a level sheet: a rectangle of the stored half size, turned about the vertical."""
    meshes, placed, skipped = {}, [], []
    for index, cloud in enumerate(mission['clouds']):
        entries = library.material(cloud['material'])
        if not entries:
            skipped.append(dict(cloud, reason='material file not found'))
            continue
        entry = dict(entries[0], parameters=(material_parameters(library, cloud['material']) or [{}])[0])
        slot = slots.slot(entry, cloud['material'], 'Clouds')
        if slot is None:
            skipped.append(dict(cloud, reason='texture %s not found' % entry['maps'].get('Diffuse')))
            continue
        turn = quaternion_matrix(*cloud['rotate'])
        sx, sy = cloud['half_size'][0], cloud['half_size'][1]
        corners = np.array([[-sx, -sy, 0.], [sx, -sy, 0.], [sx, sy, 0.], [-sx, sy, 0.]]) @ turn.T + np.array(cloud['position'])
        name = 'SM_CE_Cloud_%02d' % index
        meshes[name] = {slot: dict(pos=base.to_gltf(corners), tri=np.array([[0, 1, 2], [0, 2, 3]]),
            nrm=np.tile([0., 1., 0.], (4, 1)), uv=np.array([[0., 1.], [1., 1.], [1., 0.], [0., 0.]], np.float32))}
        slots.records[slot]['triangles'] += 2
        placed.append(dict(mesh=name, slot=slot, name=cloud['name'], material=cloud['material'],
            position_mwo=cloud['position'], half_size=[sx, sy], corners_gltf=np.round(base.to_gltf(corners), 3).tolist()))
    return meshes, placed, skipped


def export_horizon(level, game, library, slots):
    """The sky set pieces the level places as ordinary brushes: distant city, industry, cloud bank and planet."""
    dat = level.read('terrain/terrain.dat')
    box = struct.pack('<6f', 0, 0, 0, *([float(struct.unpack_from('<i', dat, 8)[0] * struct.unpack_from('<i', dat, 12)[0])] * 3))
    tree = [m.start() - 4 for m in re.finditer(re.escape(box), dat) if struct.unpack_from('<h', dat, m.start() - 4)[0] == 4]
    if len(tree) != 1:
        raise ValueError('Cannot find the object tree in terrain.dat')
    wanted = [p for p in base.read_placements(dat, tree[0]) if 'skyboxes/' in p['model'].lower()]
    shadows = [p for p in wanted if 'terrainshadow' in p['model'].lower()]
    wanted = [p for p in wanted if 'terrainshadow' not in p['model'].lower()]
    report = dict(placements=len(wanted), shadow_sheets_left_out=len(shadows),
        models=dict(collections.Counter(p['model'] for p in wanted)), archive=HORIZON_PAK,
        archive_present=(game / HORIZON_PAK).is_file(), placed=[], missing_models={}, untextured={})
    if not report['archive_present']:
        return {}, report
    archive = zipfile.ZipFile(game / HORIZON_PAK)
    files = {name.lower().replace('\\', '/'): name for name in archive.namelist()}
    for low, name in files.items():
        if low.endswith(('.mtl', '.dds')):
            library.files.setdefault(low, (archive, name))
    models, meshes, serial = {}, {}, collections.Counter()
    for place in sorted(wanted, key=lambda p: p['offset']):
        key = place['model'].lower()
        if key not in files:
            report['missing_models'][place['model']] = report['missing_models'].get(place['model'], 0) + 1
            continue
        if key not in models:
            models[key] = retail_materials.read_model(archive.read(files[key]))
        default, parts = models[key]
        default = default.replace('\\', '/')
        chosen = place['material'] or (default if '/' in default else os.path.dirname(place['model']) + '/' + default)
        entries = library.material(chosen)
        parameters = material_parameters(library, chosen)
        stem = re.sub(r'[^A-Za-z0-9]+', '_', os.path.basename(key)[:-4])
        name = 'SM_CE_Horizon_%s_%02d' % (stem, serial[stem])
        serial[stem] += 1
        turn, shift = place['matrix'][:, :3], place['matrix'][:, 3]
        flip = np.linalg.det(turn) < 0.
        inverse = np.linalg.inv(turn)
        mesh, triangles = {}, 0
        for mat, (label, pos, nrm, uv, tri) in parts.items():
            entry = None
            if entries:
                entry = entries[mat] if mat < len(entries) else entries[0] if len(entries) == 1 else None
            if entry is not None and parameters:
                entry = dict(entry, parameters=parameters[mat] if mat < len(parameters) else parameters[0])
            slot = slots.slot(entry, '%s#%d' % (chosen, mat), 'Horizon') if entry else None
            if slot is None:
                # No texture is ever guessed: a part whose source map is absent is left out and reported.
                report['untextured']['%s#%d %s' % (chosen, mat, label)] = len(tri)
                continue
            normals = nrm @ inverse
            length = np.linalg.norm(normals, axis=1, keepdims=True)
            normals = np.where(length > 1e-9, normals / np.maximum(length, 1e-9), [0., 0., 1.])
            soup = mesh.setdefault(slot, base.Soup())
            soup.add(base.to_gltf(pos @ turn.T + shift), tri[:, ::-1] if flip else tri,
                np.stack([normals[:, 1], normals[:, 2], normals[:, 0]], axis=1), uv)
            slots.records[slot]['triangles'] += len(tri)
            triangles += len(tri)
        if mesh:
            meshes[name] = {slot: soup.part() for slot, soup in mesh.items()}
            report['placed'].append(dict(mesh=name, model=place['model'], material=chosen, triangles=triangles,
                position_mwo=np.round(shift, 2).tolist(), scale=round(float(np.linalg.norm(turn[:, 0])), 3)))
    return meshes, report


# --- Export ----------------------------------------------------------------------------------------------------

def export(game, output, any_release=False):
    level_path = game / 'Levels' / 'canyonnetwork' / 'level.pak'
    digest = hashlib.sha1(level_path.read_bytes()).hexdigest()
    if digest != CLASSIC_LEVEL_SHA1 and not any_release:
        raise ValueError('The selected level is not the 19 October 2017 release (use --any-release to convert it anyway)')
    output.mkdir(parents=True, exist_ok=True)
    level = zipfile.ZipFile(level_path)
    mission, drift = read_mission(ET.fromstring(level.read('mission_mission0.xml')))
    values, lighting = mission['values'], mission['environment']['Lighting']
    limits, checks = [], {}
    checks['stored_values_off_their_curves'] = round(max(drift.values()), 6)

    # Sun.
    to_sun = sun_direction(mission['hours'], float(lighting['SunRotation']), float(lighting['Longitude']))
    sun_linear = np.array(values['Sun color']) * values['Sun color multiplier']
    exposure = SUN_INTENSITY / (math.pi * float(sun_linear.max()))
    travel = -to_unreal(to_sun)
    sun = dict(to_sun_mwo=to_sun.tolist(), to_sun_unreal=to_unreal(to_sun).tolist(),
        elevation_degrees=math.degrees(math.asin(to_sun[2])), source_colour=values['Sun color'],
        source_multiplier=values['Sun color multiplier'], light_colour=(sun_linear / sun_linear.max()).tolist(),
        intensity=SUN_INTENSITY, rotator=dict(pitch=math.degrees(math.asin(travel[2])),
            yaw=math.degrees(math.atan2(travel[1], travel[0])), roll=0.))

    # Ambient light and sky colours from the level's own probe.
    library = retail_materials.Library(game)
    sky_linear = np.array(values['Sky color']) * values['Sky color multiplier']
    ambient, sky = None, None
    probe = next((p for p in mission['probes'] if p['active'] and p['cubemap']), None)
    texture = library.texture(probe['cubemap']) if probe else None
    if texture is None:
        limits.append('No environment probe texture was found, so no ambient map or sky colours were written.')
    else:
        faces, disc = read_probe(library.files[texture][0].read(library.files[texture][1]))
        directions = face_directions(faces.shape[1])
        if disc.any():
            # Other bodies in the sky saturate too. The sun is the largest saturated patch.
            lit = directions[disc]
            near = lit @ lit.T > math.cos(math.radians(3.))
            seen = lit[near[near.sum(axis=1).argmax()]].mean(axis=0)
            seen /= np.linalg.norm(seen)
            checks['sun_in_probe_mwo'] = seen.tolist()
            checks['sun_formula_off_probe_degrees'] = round(math.degrees(math.acos(float(np.clip(seen @ to_sun, -1, 1)))), 2)
            checks['probe_texel_degrees'] = round(math.degrees(2. / faces.shape[1]), 2)
        # The directional light carries the sun, so its disc is taken out of the ambient map.
        ceiling = np.percentile(faces[~disc].max(axis=-1), 99.9)
        faces = np.where(disc[..., None], faces / np.maximum(faces.max(axis=-1, keepdims=True), 1e-9) * ceiling, faces)
        width, height = 512, 256
        pixels, weight = unreal_longlat_directions(width, height)
        image = lookup(faces, pixels)
        # Anchor: light falling on level ground from above matches the level's sky colour in the same units as the sun.
        upward = np.maximum(pixels[:, 2], 0.) * weight
        mean = (image * upward[:, None]).sum(axis=0) / upward.sum()
        scale = exposure * float(sky_linear @ LUMA) / float(mean @ LUMA)
        image = (image * scale).reshape(height, width, 3)
        write_hdr(output / 'T_ClassicAmbient.hdr', image)
        Image.fromarray((np.clip(image / (1. + image), 0, 1) ** (1 / 2.2) * 255).astype(np.uint8)).save(output / 'ClassicAmbient.png')
        down = lookup(faces, np.array([[0., 0., -1.]]))[0] * scale
        ambient = dict(file='T_ClassicAmbient.hdr', source_texture=texture, probe=probe, intensity=CANYON_SKYLIGHT_INTENSITY,
            units_per_probe_unit=scale, mean_upward=(mean * scale).tolist(), ground_below_probe=down.tolist())
        # Clear sky is where the probe is blue. Its colour by height above the horizon, away from the sun.
        flat, vectors = (faces * scale).reshape(-1, 3), directions.reshape(-1, 3)
        clear = (flat[:, 2] > flat[:, 0] * 1.25) & (flat[:, 2] > flat[:, 1]) & (vectors[:, 2] > 0.) & (vectors @ to_sun < .9)
        elevation = np.degrees(np.arcsin(vectors[:, 2]))
        bands = []
        for low, high in ((0, 6), (6, 12), (12, 20), (20, 35), (35, 55), (55, 75), (75, 90)):
            pick = clear & (elevation >= low) & (elevation < high)
            if pick.sum() >= 24:
                bands.append(dict(elevation=[low, high], colour=flat[pick].mean(axis=0).tolist(), texels=int(pick.sum())))
        if len(bands) >= 2:
            sky = dict(bands=bands, horizon=bands[0]['colour'], zenith=bands[-1]['colour'],
                sun_disc=(sun_linear / sun_linear.max()).tolist(), source_material=mission['environment']['SkyBox'].get('Material'))
        else:
            limits.append('Too little clear sky is visible in the probe to measure its colours.')

    # Clouds and horizon set pieces.
    slots = Slots(library, output)
    clouds, cloud_list, cloud_skips = export_clouds(mission, library, slots, output)
    horizon, horizon_report = export_horizon(level, game, library, slots)
    slots.write_textures()
    order = sorted(slots.records)
    materials = {name: dict(pbrMetallicRoughness=dict(baseColorFactor=slots.records[name]['tint'][:3] + [1.],
        metallicFactor=0., roughnessFactor=1.)) for name in order}
    files, reach = {}, {}
    for name, meshes in (('Clouds.glb', clouds), ('Horizon.glb', horizon)):
        path = output / name
        if meshes:
            base.write_glb(path, meshes, materials)
            files[name] = {mesh: sorted(parts) for mesh, parts in sorted(meshes.items())}
            for mesh, parts in meshes.items():
                # How far the piece reaches from the map origin, so the sky dome can be kept outside it.
                reach[mesh] = round(max(float(np.linalg.norm(part['pos'], axis=1).max()) for part in parts.values()), 1)
        elif path.exists():
            path.unlink()
    json.dump(dict(about='Keyed by GLB material slot, as in TexturedScenery. Slots whose shader is DistanceClouds are sky '
        'cards: their map is cloud density with its shape in alpha, lit by the sun and sky colours times the two '
        'multipliers under parameters.', slots={name: slots.records[name] for name in order}, files=files),
        open(output / 'Materials.json', 'w'), indent=1)

    fog = height_fog(values, exposure, probe, float(mission['environment'].get('Fog', {}).get('ViewDistance', 0.)))
    moon = mission['environment'].get('Moon', {})
    if not horizon_report['archive_present']:
        limits.append('%s is not in the Game folder, so the %d distant city, industry, cloud and planet brushes were not '
            'converted. Add that archive from the same release and run again.' % (HORIZON_PAK, horizon_report['placements']))
    limits += [
        'Colours are used as the level stores them and treated as linear light.',
        'One brightness anchor is the project\'s: the sun stays at intensity %.1f. Sky, ambient and fog brightness follow from '
        'the level\'s own ratios to its sun.' % SUN_INTENSITY,
        'The ambient map is scaled to the level\'s Sky color. The UE movable skylight uses a %.2fx gain calibrated on the '
        'western bridge. The retail probe brightness multiplier is unknown.' % CANYON_SKYLIGHT_INTENSITY,
        'Native height fog matches the donor opacity at %.0f m and elevation %.0f m. Far ridges receive less fog than '
        'the full distance ramp. Beyond the source view distance the authored skyline retains its own haze.'
        % (fog['opacity_match']['distance_metres'], fog['opacity_match']['height_mwo']),
        'Only the lower fog colour is applied. The level blends to a second colour with height.',
        'The sky is the engine\'s computed daylight sky, not a texture. Its colours here are measured from the probe.',
        'Cloud sheets are positioned exactly; the orientation of their map on the sheet and their lighting are not source-exact.',
    ]
    document = dict(
        source=dict(level_sha1=digest, classic_2017=digest == CLASSIC_LEVEL_SHA1, mission_time=mission['mission_time'],
            hours=mission['hours'], environment=mission['environment'], time_of_day=values, moon=moon),
        sun=sun, sky=sky, ambient=ambient, fog=fog,
        sky_light=dict(source_colour=values['Sky color'], source_multiplier=values['Sky color multiplier'],
            ground_colour=values['Ambient ground color'], ground_multiplier=values['Ambient ground color multiplier']),
        clouds=dict(placed=cloud_list, skipped=cloud_skips), horizon=horizon_report, files=files,
        mesh_reach_metres=reach, reach_metres=max(reach.values(), default=0.),
        exposure=dict(unreal_per_source_unit=exposure, sun_intensity=SUN_INTENSITY),
        axes='MWO x, y, z-up in metres. Unreal X = MWO y, Y = MWO x, Z = MWO z; positions are (MWO - (2048, 2048, 180)) * 100.',
        checks=checks, limits=limits)
    json.dump(document, open(output / 'Environment.json', 'w'), indent=1)
    return document


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('game', type=Path, help='MWO Game folder holding Levels/canyonnetwork/level.pak and the shared archives')
    parser.add_argument('--output', type=Path, default=ROOT / 'Saved' / 'ClassicCanyon2017' / 'Environment')
    parser.add_argument('--any-release', action='store_true', help='convert a level other than the October 2017 one')
    args = parser.parse_args()
    document = export(args.game, args.output, args.any_release)
    sun, fog = document['sun'], document['fog']
    print('Sun %.2f deg up, pitch %.2f yaw %.2f, colour %s' % (sun['elevation_degrees'], sun['rotator']['pitch'],
        sun['rotator']['yaw'], np.round(sun['light_colour'], 3).tolist()))
    print('Fog density %.5f falloff %.5f at Z %.0f cm, colour %s' % (fog['density'], fog['height_falloff'],
        fog['height_unreal_cm'], np.round(fog['inscattering'], 4).tolist()))
    print('Checks %s' % json.dumps(document['checks']))
    print('Clouds %d, horizon pieces %d of %d, files %s' % (len(document['clouds']['placed']),
        len(document['horizon']['placed']), document['horizon']['placements'], sorted(document['files'])))
    print('Wrote %s' % args.output)


if __name__ == '__main__':
    main()
