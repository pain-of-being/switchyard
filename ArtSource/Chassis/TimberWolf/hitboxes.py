"""Export the donor's body proxies and attached armor collision with exact per-face armor labels, not render triangles."""
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'Scripts'))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Cataphract3D'))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'DragonSlayer'))
from DragonSlayerHitboxes import REGIONS, extract as extract_native
import cryfile
from donor import attachment_proxies

BASE = 'objects/mechs/timberwolf/'
# Both supported donors (October 2017 and the newer client) carry the same attached collision.
ATTACHED_PIECES, ATTACHED_TRIANGLES = 18, 1480


def attached(game, joint_for):
    """Collision carried by the TBR-Prime body attachments, on the same joints as their visible pieces.

    Removable covers stay on their cover joints, so a fitted weapon hides their collision with the cover."""
    pak = cryfile.Pak(game / 'mechs/timberwolf.pak')
    try:
        def xml(member): return ET.fromstring(pak.read(BASE + member))
        materials = [m.get('SurfaceType').removeprefix('mat_mech_') for m in xml('body/timberwolf.mtl').find('SubMaterials')]
        cdf = {a.get('AName'): a for a in xml('timberwolf.cdf').iter('Attachment')}
        pieces, count, triangles = [], 0, 0
        for component in xml('tbr-prime.mdf').find('ComponentList'):
            for entry in component.iter('Attachment'):
                name = entry.get('AName')
                if not name: continue
                att = cdf[name]
                rotation = cryfile.quaternion_matrix(*(float(v) for v in att.get('Rotation').split(',')))
                position = np.array([float(v) for v in att.get('Position').split(',')])
                proxies = list(attachment_proxies(cryfile.Model(pak.read(att.get('Binding')))))
                if not proxies: continue
                count += 1
                bone = joint_for(name)
                for pos, tri, ids in proxies:
                    world = pos @ rotation.T + position
                    if not np.isfinite(world).all() or tri.max() >= len(world):
                        raise ValueError(f'Invalid attached collision on {name}')
                    triangles += len(tri)
                    for ident in np.unique(ids):
                        surface = materials[ident]
                        unique, indices = np.unique(tri[ids == ident].ravel(), return_inverse=True)
                        pieces.append(dict(source_joint=att.get('BoneName'), source=name, bone=bone,
                                           region=REGIONS.index(surface.removesuffix('_rear')), surface=surface,
                                           rear=surface.endswith('_rear'),
                                           vertices=(world[unique][:, [1, 0, 2]] * 100).round(4).tolist(),
                                           indices=indices.tolist()))
        return pieces, count, triangles
    finally:
        pak.zip.close()


def extract(game, joint_for):
    data = extract_native(game, 'timberwolf')
    if data['proxy_count'] != 13:
        raise ValueError('Expected the Timber Wolf donor\'s 13 compiled body proxies')
    pieces, count, triangles = attached(game, joint_for)
    if (count, triangles) != (ATTACHED_PIECES, ATTACHED_TRIANGLES):
        raise ValueError(f'Expected {ATTACHED_PIECES} attached collision pieces with {ATTACHED_TRIANGLES} triangles, found {count} with {triangles}')
    data.update(body_proxy_count=data['proxy_count'], body_triangles=data['triangles'],
                attached_count=count, attached_triangles=triangles)
    data['pieces'] += pieces
    data['proxy_count'] += count
    data['triangles'] += triangles
    return data
