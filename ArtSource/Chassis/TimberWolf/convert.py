"""Convert installed MWO Timber Wolf geometry without reshaping or recentering it.

uv run --python 3.11 --with numpy --with pillow python ArtSource/Chassis/TimberWolf/convert.py <Game>
Private source output lives under Saved/TimberWolf/Source. The existing runtime poses
the semantic joints; the client's attachment transforms, vertices and UVs are preserved.
"""
import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'DragonSlayer'))
import convert as common
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
import hitboxes as timber_hitboxes


# Each version imports into its own folder, so both can be installed side by side.
BUILDS = {'2017': '2017', 'latest': 'Latest'}
# Housings the October 2017 client lacks; the latest client has all 47.
UNSUPPORTED_MODELS = {'2017': 13, 'latest': 0}


def joint_for(name):
    side = 'L' if '_left_' in name else 'R'
    if name == 'tbr_head_cockpit': return 'Cockpit'
    if '_pelvis' in name or '_leg_hip' in name: return 'Pelvis'
    if 'centre_torso' in name or '_clavicle' in name: return 'Torso'
    if '_shoulder_blank' in name: return 'TBR_ShoulderBlank_' + side
    if '_forearm_blank' in name: return 'TBR_ArmBlank_' + side
    if '_torso' in name: return 'Side_' + side
    if '_upperarm' in name: return 'UpperArm_' + side
    if '_forearm' in name: return 'Forearm_' + side
    for part, joint in (('_thigh', 'Thigh_'), ('_calf', 'Shin_'), ('_foot', 'Foot_'),
                        ('_toe', 'Foot_'), ('_talon', 'Foot_')):
        if part in name: return joint + side
    raise ValueError(name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('--build', choices=BUILDS, required=True,
                        help='Which Timber Wolf version this client provides: the October 2017 client or the latest client')
    parser.add_argument('--output', type=Path, help='Write isolated outputs instead of Saved/TimberWolf/<build>/Source')
    parser.add_argument('--texture-game', type=Path,
                        help='Explicit source of generic.pak and Textures.pak when the donor extraction only contains the mech pak')
    args = parser.parse_args()
    output = args.output or Path(__file__).resolve().parents[3] / 'Saved/TimberWolf' / BUILDS[args.build] / 'Source'
    (output / 'MechLab').mkdir(parents=True, exist_ok=True)
    pak = common.cf.Pak(args.game / 'mechs/timberwolf.pak')
    attachments = {a.get('AName'): a for a in common.xml(pak.read('objects/mechs/timberwolf/timberwolf.cdf')).iter('Attachment')}
    bones = {b['name']: b for b in common.cf.bones(pak.read('objects/mechs/timberwolf/body/timberwolf.chr'))}
    mdf = common.xml(pak.read('objects/mechs/timberwolf/tbr-prime.mdf'))
    pieces = [common.Piece(pak, attachments, dict(name=a.get('AName'), component=c.get('Name')), joint_for(a.get('AName')))
              for c in mdf.find('ComponentList') for a in c.iter('Attachment') if a.get('AName')]
    by_name = {p.name: p for p in pieces}
    assert len(by_name) == len(pieces)
    joints = {}
    def joint(name, parent, position, note):
        joints[name] = (parent, np.asarray(position, dtype=float), note)
    def native(name): return common.to_chassis(bones[name]['world'][:, 3])
    joint('Root', None, [0, 0, 0], 'client ground datum')
    for name, parent, source in [('Pelvis', 'Root', 'Bip01 Pelvis'), ('Torso', 'Pelvis', 'Bip01 Spine2'), ('Cockpit', 'Torso', 'COCKPIT')]:
        joint(name, parent, native(source), source)
    for side, label in [('L', 'left'), ('R', 'right')]:
        torso = by_name[f'tbr_{label}_torso']
        points = np.concatenate([torso.placed(m)[0] for m in torso.meshes])
        centre = (points.min(0) + points.max(0)) / 2
        joint('Side_' + side, 'Torso', centre, torso.name)
        joint('Pod_' + side, 'Side_' + side, centre, 'weapon carrier; geometry is in the fitted weapon')
        for name, parent, source in [('UpperArm', 'Torso', 'UpperArm'), ('Forearm', 'UpperArm_' + side, 'Forearm'),
                                     ('Thigh', 'Pelvis', 'Thigh'), ('Shin', 'Thigh_' + side, 'Calf'),
                                     ('Hock', 'Shin_' + side, 'Foot'), ('Foot', 'Hock_' + side, 'Foot')]:
            source = f'Bip01 {side} {source}'
            joint(name + '_' + side, parent, native(source), source)
        jet = 'jet1_m' if side == 'L' else 'jet2_m'
        joint('Exhaust_' + side, 'Torso', native(jet), jet)
        for name, parent in [('TBR_ShoulderBlank_', 'Side_'), ('TBR_ArmBlank_', 'Forearm_')]:
            joint(name + side, parent + side, joints[parent + side][1], 'cover hidden when a weapon is fitted')
    indices = {name: i for i, name in enumerate(joints)}
    material_defs = common.read_materials(pak.read('objects/mechs/timberwolf/body/timberwolf_body.mtl'))
    slot_names = [m['name'] for m in material_defs]
    slots, doll, report = {}, [], []
    for p in pieces:
        for mesh in p.meshes:
            pos, nrm = p.placed(mesh)
            assert np.isfinite(pos).all() and np.isfinite(nrm).all()
            common.add_skin_mesh(slots, p, mesh, pos, nrm, indices[p.joint])
        points = np.concatenate([p.placed(m)[0] for m in p.meshes])
        doll.append(common.doll_part(p, points, p.joint == 'Cockpit'))
        report.append(dict(name=p.name, bone=p.joint, triangles=sum(len(m['tri']) for m in p.meshes),
                           bounds=[common.r3(points.min(0)), common.r3(points.max(0))]))
    used = common.write_skin(output / 'MechLab', joints, slots, slot_names, doll, 'SK_TimberWolfMWO')

    # EPort -> (left native hardpoint, right native hardpoint, slot). Select the
    # actual model from the client's search table, including its generic fallbacks.
    # In particular a second torso Gauss uses lbx5_bh2, not the bh1 Gauss shell.
    ports = {1: (40, 30, 0), 2: (40, 30, 1), 3: (42, 31, 0), 4: (1, 1, 0), 5: (0, 0, 0),
             6: (21, 12, 0), 7: (24, 11, 0), 8: (27, 15, 1), 9: (20, 10, 0),
             10: (23, 13, 1), 11: (26, 14, 1), 12: (26, 14, 2),
             13: (25, 16, 0), 14: (25, 16, 1), 15: (25, 16, 2), 16: (22, None, 0)}
    hardpoints = {int(h.get('id')): h for h in common.xml(pak.read('objects/mechs/timberwolf/timberwolf-hardpoints.xml')).findall('Hardpoint')}
    omni = common.xml(pak.read('objects/mechs/timberwolf/timberwolf-omnipods.xml'))
    pod_sets = {s.get('name'): {c.get('name'): [dict(h.attrib) for h in c.findall('Hardpoint')]
                              for c in s.findall('component')} for s in omni.findall('Set')}
    choices = {'Laser': ('Laser', 'Energy'), 'MG': ('MachineGun', 'Ballistic'),
               'Gauss': ('GaussRifle', 'Ballistic'), 'UAC10': ('UltraAutoCannon10', 'Ballistic'),
               'LRM': ('Missile20', 'Missile'), 'AMS': ('AntiMissileSystem',)}
    weapons, unsupported = {}, []
    for side, label in [('L', 'left'), ('R', 'right')]:
        for port, (left_id, right_id, slot) in ports.items():
            hardpoint = left_id if side == 'L' else right_id
            if hardpoint is None: continue
            definition = hardpoints.get(hardpoint)
            slots = definition.findall('WeaponSlot') if definition is not None else []
            kinds = ['Laser'] if port in (1, 2, 4, 6, 13, 14, 15) else ['LRM'] if port in (9, 10, 11, 12) else ['AMS'] if port == 16 else ['MG', 'Gauss', 'UAC10']
            for kind in kinds:
                model_name = f'SM_TBR_{port}_{side}_{kind}'
                reason = 'hardpoint absent from donor' if definition is None else 'slot absent from donor' if slot >= len(slots) else None
                if reason:
                    unsupported.append(dict(model=model_name, port=port, side=side, hardpoint=hardpoint, slot=slot, reason=reason))
                    continue
                options = slots[slot]
                name = next((a.get('AName') for a in options if a.get('search') in choices[kind] and a.get('AName')), None)
                if name is None:
                    unsupported.append(dict(model=model_name, port=port, side=side, hardpoint=hardpoint, slot=slot,
                                            reason=f'no donor attachment for {kind}'))
                    continue
                if name not in attachments:
                    raise ValueError(f'Donor hardpoint {hardpoint} slot {slot} references missing attachment {name}')
                component = 'centre_torso' if port in (4, 5) else label + ('_arm' if port <= 3 else '_torso')
                p = common.Piece(pak, attachments, dict(name=name, component=component), 'Torso')
                helpers = [n['name'] for n in p.model.nodes.values() if n['name'] == 'fire' or (n['name'].startswith('fire') and n['name'][4:].isdigit())]
                helpers.sort(key=lambda n: int(n[4:] or '1'))
                assert helpers, name
                tips = np.array([p.helper(h)[0] for h in helpers])
                origin = tips.mean(0) if kind == 'LRM' else tips[0]
                buckets = {}
                for mesh in p.meshes:
                    pos, nrm = p.placed(mesh)
                    common.add_skin_mesh(buckets, p, mesh, pos - origin, nrm, 0)
                glb = common.Glb('Original MWO Timber Wolf attachment')
                primitives, materials = [], []
                for mat, b in sorted(buckets.items()):
                    primitives.append(glb.primitive(len(materials), common.chassis_to_gltf(np.concatenate(b['pos'])),
                                      common.direction_to_gltf(np.concatenate(b['nrm'])), np.concatenate(b['uv']), np.concatenate(b['tri'])))
                    materials.append(dict(name=slot_names[mat]))
                glb.save(output / (model_name + '.glb'), [dict(name=model_name, mesh=0)],
                         [dict(name=model_name, primitives=primitives)], materials, [0], None, model_name)
                sockets = {'Exit': [0., 0., 0.], 'DonorOrigin': common.r3(origin)}
                if kind == 'LRM': sockets.update({f'Tube_{i:02d}': common.r3(t - origin) for i, t in enumerate(tips)})
                weapons[model_name] = dict(source=name, hardpoint=hardpoint, slot=slot, sockets=sockets,
                                          origin_cm=common.r3(origin), triangles=sum(len(m['tri']) for m in p.meshes))

    wanted = {path for m in material_defs for path in m['maps'].values()}
    texture_game = args.texture_game or args.game
    textures = common.convert_textures(common.TextureIndex([pak, common.cf.Pak(texture_game / 'mechs/generic.pak'),
                                      common.cf.Pak(texture_game / 'Textures.pak')]), wanted, output / 'Textures')
    records = {m['name']: common.material_record(m, textures) for m in material_defs}
    def srgb(x): return 12.92*x if x <= .0031308 else 1.055*x**(1/2.4)-.055
    paint = {channel + '_srgb': [srgb(x) for x in records[slot_names[0]]['skin_colors_linear']['SkinColor' + channel.title()]]
             for channel in ('primary', 'secondary', 'tertiary')}
    manifest = dict(exterior_slot_order=slot_names, cockpit_slot_order=[], cockpit=dict(slots={}),
                    skins=dict(stock=dict(slots=records, paint_stats=paint)))
    (output / 'Materials.json').write_text(json.dumps(manifest, indent=2))
    if len(unsupported) != UNSUPPORTED_MODELS[args.build]:
        raise ValueError(f'This client does not look like the {args.build} Timber Wolf: {len(unsupported)} housings are '
                         f'missing, expected {UNSUPPORTED_MODELS[args.build]}')
    collision = timber_hitboxes.extract(args.game, joint_for)
    (output / 'Hitboxes.json').write_text(json.dumps(collision, indent=2))
    compatibility = dict(available_hardpoints={str(hid): len(h.findall('WeaponSlot')) for hid, h in sorted(hardpoints.items())},
                         supported_models=sorted(weapons), unsupported_models=unsupported,
                         donor_pod_sets=sorted(pod_sets))
    (output / 'TimberWolf.json').write_text(json.dumps(dict(build=args.build, pieces=report, weapons=weapons, omnipods=pod_sets,
        compatibility=compatibility, hitboxes=dict(proxy_count=collision['proxy_count'], triangles=collision['triangles']),
        bones={n: dict(parent=v[0], position=common.r3(v[1]), source=v[2]) for n, v in joints.items()},
        triangles=sum(p['triangles'] for p in report)), indent=2))
    print(f'Timber Wolf: {len(pieces)} native body pieces, {len(joints)} joints, {len(weapons)} fitted models; {output}')
    if unsupported:
        print(f'{len(unsupported)} newer-client models are unavailable in this donor; see TimberWolf.json compatibility.unsupported_models')


if __name__ == '__main__': main()
