"""Source-to-station contract shared by the automated art and factory-fit exporters."""
import errno
import json
import math
import os
import shutil
import tempfile
from pathlib import Path

from ExportStockChassisStats import OMITTED_STOCK_WEAPONS

HARDPOINT_TYPES = {0: 'Ballistic', 1: 'Energy', 2: 'Missile', 4: 'AMS'}
SECTIONS = ('left_arm', 'right_arm', 'left_torso', 'right_torso', 'centre_torso', 'head', 'left_leg', 'right_leg')


def ordered_seats(row):
    if row['mount_plan']['status'] != 'complete':
        raise ValueError(f"{row['key']}: unresolved donor mount plan")
    if len(row['mount_plan']['seats']) != row['stock_weapon_count']:
        raise ValueError(f"{row['key']}: missing measured stock mounts")
    mount = 0
    for region in SECTIONS:
        points = {p['id']: i for i, p in enumerate(row['donor']['sections'][region]['hardpoints'])}
        seats = [s for s in row['mount_plan']['seats'] if s['region'] == region and s['item'] not in OMITTED_STOCK_WEAPONS]
        for local, seat in enumerate(sorted(seats, key=lambda s: (points[s['hardpoint']], s['slot']))):
            yield mount, local, seat
            mount += 1


def specification(roster, key):
    row = next((r for r in roster['variants'] if r['key'].casefold() == key.casefold()), None)
    if row is None:
        raise ValueError(f'Unknown donor variant key {key}')
    definition = row['base_definition'] if 'base_definition' in row else row['definitions'][0]
    source = Path(definition['path'].lower())
    seats = list(ordered_seats(row))
    return dict(folder=str(source.parent), pak='mechs/' + definition['archive'], mdf=source.name,
                loadout=row['loadouts'][0]['path'], variant=row['donor']['variant'], prefix=None,
                row=row, seats=seats, weapon_names=roster['donor_weapon_names'], client_build=roster['client_build'])


def resolve(spec, mdf, loadout, hardpoints, pods):
    parts = {}
    for c in mdf.find('ComponentList'):
        name = c.attrib['Name']
        _, pod = pods.get(name, (None, ()))
        for block in (*c, *pod):
            for att in block.iter('Attachment'):
                piece = att.get('AName', '').casefold()
                if piece:
                    parts[piece] = (name, att.get('permanentPiece') == '1')
    # Leave the donor blank in place and exclude the omitted barrel from the body.
    removed = {s['attachment'].casefold() for s in spec['row']['mount_plan']['seats']
               if s['item'] in OMITTED_STOCK_WEAPONS}
    guns, covers = [], {}
    for mount, local, seat in spec['seats']:
        hid, slot, piece = seat['hardpoint'], seat['slot'], seat['attachment'].casefold()
        point = hardpoints[hid]
        cover = point['empty'] or next((a for a, search in point['slots'][slot - 1] if search == 'Default'), None)
        token = piece.rsplit('_', 1)[-1]
        blank_tokens = (token, token.replace('h', 'b'))
        blanks = [p for p, (section, _) in parts.items()
                  if section == seat['region'] and 'blank' in p and p.rsplit('_', 1)[-1] in blank_tokens]
        removed.update(blanks)
        cover = cover.casefold() if cover else next(iter(blanks), None)
        if cover:
            removed.add(cover)
            covers[mount] = (cover, seat['region'])
        removed.add(piece)
        item = str(seat['item'])
        guns.append(dict(mount=mount, local=local, component=seat['region'], piece=piece, item=item,
                         group=str(seat['group']), weapon=spec['weapon_names'][item], stock=True,
                         hardpoint=hid, slot=slot, cover=cover))
    return ([(p, *entry) for p, entry in parts.items() if p not in removed], guns, covers,
            sorted(removed.intersection(parts)), loadout.get('MechID'))


def slots_document(spec, ports, mech_id):
    slots = []
    for mount, local, seat in spec['seats']:
        port = ports[mount]
        tips = port['tubes'] or [port['position_cm']]
        helpers = seat['helpers']
        if (len(tips) != len(helpers) or math.dist(port['position_cm'], seat['tip_cm']) > .02 or
                any(math.dist(tip, helper['position_cm']) > .02 for tip, helper in zip(tips, helpers)) or
                math.dist(port['forward'], helpers[0]['forward']) > .0001):
            raise ValueError(f"{spec['variant']} {port['piece']}: measured tip differs from roster")
        section = seat['region']
        hardpoints = spec['row']['donor']['sections'][section]['hardpoints']
        h = next(h for h in hardpoints if h['id'] == seat['hardpoint'])
        slots.append(dict(section=section, local=local, id=mount, type=HARDPOINT_TYPES[h['type']],
                          hardpoint=seat['hardpoint'], slot=seat['slot'], item=port['item'], weapon=port['weapon'], group=port['group'],
                          piece=port['piece'], cover=port['cover'], tip_cm=port['position_cm'], tubes=len(port['tubes']), native_bone=seat['bone']))
    return dict(variant=spec['variant'], client_build=spec['client_build'], mech_id=int(mech_id), slots=slots)


class DonorArchives:
    """Follow exact donor member paths, including reskins pointing into another chassis."""
    def __init__(self, primary, game, factory):
        self.primary, self.game, self.factory = primary, game, factory
        self.others = {}

    def owner(self, path):
        path = path.lower().replace('\\', '/')
        if self.primary.has(path):
            return self.primary
        parts = path.split('/')
        if parts[:2] == ['objects', 'mechs'] and len(parts) >= 3:
            stem = parts[2]
            if stem not in self.others:
                file = self.game / 'mechs' / (stem + '.pak')
                self.others[stem] = self.factory(file) if file.is_file() else None
            other = self.others[stem]
            if other and other.has(path):
                return other
        return None

    def has(self, path):
        return self.owner(path) is not None

    def read(self, path):
        source = self.owner(path)
        if not source:
            raise KeyError(path)
        return source.read(path)


def body_joint(piece, skeleton, fallback):
    """Walk the actual bind hierarchy to the nearest joint the gameplay rig animates."""
    name = piece.native
    native = list(skeleton.values())
    # CryEngine resolves CDF bone names without regard to case (SNS-A binds 'Bip01 R talon_index2' to 'Talon_Index2').
    folded = {key.casefold(): key for key in reversed(skeleton)}
    if name.casefold() == 'cockpit':
        if piece.component == 'head':
            return 'Canopy'
        # WLF-C also binds a full replacement CT shell in front of the pilot seat.
        if piece.name.endswith(('_centre_torso', '_centre_torso_res_rpl')):
            return 'HullShell'
        if piece.component in ('left_torso', 'right_torso'):
            return 'Side_' + ('L' if piece.component == 'left_torso' else 'R')
        return 'Torso'
    while name:
        for s in ('L', 'R'):
            prefix = f'Bip01 {s} '
            if not name.startswith(prefix):
                continue
            part = name[len(prefix):].lower()
            for start, joint in (('toe', 'Foot_'), ('foot', 'Foot_'), ('calf', 'Shin_'), ('knee', 'Thigh_'),
                                 ('thigh', 'Thigh_'), ('forearm', 'Forearm_'), ('elbow', 'Forearm_'),
                                 ('upperarm', 'UpperArm_'), ('clavicle', 'Torso'), ('hip', 'Pelvis')):
                if part.startswith(start):
                    return joint + s if joint.endswith('_') else joint
        if name.casefold() == 'cockpit' or name.startswith('Bip01 Spine'):
            return 'Torso'
        if name == 'Bip01 Pelvis':
            return 'Pelvis'
        parent = skeleton[name if name in skeleton else folded[name.casefold()]]['parent']
        name = native[parent]['name'] if parent >= 0 else None
    return fallback()


def cached_textures(index, wanted, folder, cache, convert):
    """Atomically cache decoded donor textures. Variants link to the same immutable converted bytes."""
    cache.mkdir(exist_ok=True, parents=True)
    folder.mkdir(exist_ok=True, parents=True)
    done = {}
    for path in sorted(wanted):
        hit = index.find(path)
        if hit is None:
            done[path] = None
            continue
        pak, member = hit
        info = pak.zip.getinfo(member)
        stem = Path(member).stem.lower()
        key = f'{stem}-{info.CRC:08x}-{info.file_size}'
        entry = cache / key
        if not entry.exists():
            temp = Path(tempfile.mkdtemp(dir=cache, prefix='.dds-'))
            try:
                images, fmt = convert.decode(hit)
                meta = dict(format=fmt, size=list(images[''].size), suffixes=list(images))
                for suffix, image in images.items():
                    image.save(temp / (stem + suffix + '.png'), compress_level=3)
                (temp / 'meta.json').write_text(json.dumps(meta))
                try:
                    temp.rename(entry)
                except OSError as exc:
                    # A worker decoding the same DDS may have published its complete directory first.
                    if exc.errno not in (errno.EEXIST, errno.ENOTEMPTY, errno.EACCES) or not entry.is_dir():
                        raise
            finally:
                if temp.exists():
                    shutil.rmtree(temp)
        meta = json.loads((entry / 'meta.json').read_text())
        record = dict(format=meta['format'], size=meta['size'], source=f'{Path(pak.zip.filename).name}:{member}')
        for suffix in meta['suffixes']:
            name = stem + suffix + '.png'
            dst = folder / name
            if dst.exists() and not os.path.samefile(dst, entry / name):
                dst.unlink()
            if not dst.exists():
                try:
                    os.link(entry / name, dst)
                except OSError:
                    shutil.copyfile(entry / name, dst)
            record['alpha' if suffix else 'file'] = 'Textures/' + name
        done[path] = record
    return done
