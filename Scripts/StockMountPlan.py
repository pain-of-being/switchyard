"""Resolve the stock weapons in an MDF/loadout pair to the donor's physical firing helpers."""
from collections import Counter, defaultdict
from contextlib import closing
from pathlib import Path
import json
import math
import re
import struct
import sys
from xml.etree import ElementTree as ET
from zipfile import BadZipFile

from ExportStockChassisStats import OMITTED_STOCK_WEAPONS, selected_omnipods

READ_ERRORS = (ValueError, KeyError, IndexError, AssertionError, StopIteration, OSError, BadZipFile, struct.error, ET.ParseError)


def case_name(value):
    return value.replace('\\', '/').casefold()


def source_error(exc):
    return f'{type(exc).__name__}: {exc}'


def select_slots(declared, weapons, catalog, layout, corrected_ids=None):
    """Follow equipped section, hardpoint and WeaponSlot order, including explicit HardpointID."""
    slots = defaultdict(list)
    for point in declared:
        name = point['id']
        if name not in layout:
            raise ValueError(f'unknown declared hardpoint {name}')
        for index, slot in enumerate(layout[name], start=1):
            slots[point['type']].append((name, index, slot))
    used = set()
    for weapon in weapons:
        item = int(weapon.attrib['ItemID'])
        result = dict(item=item, group=int(weapon.get('WeaponGroup', '0')))
        try:
            kind, aliases = catalog[item]
            choices = [seat for seat in slots[kind] if seat[:2] not in used]
            selected = weapon.get('HardpointID')
            if selected is not None:
                result['source_hardpoint_id'] = selected
                if corrected_ids:
                    selected = corrected_ids.get((item, selected), selected)
                choices = [seat for seat in choices if seat[0] == selected or
                           (seat[0].isdigit() and selected.isdigit() and int(seat[0]) == int(selected))]
                if len({hid for hid, _, _ in choices}) > 1:
                    raise ValueError(f'ambiguous explicit hardpoint ID {selected}')
            if not choices:
                raise ValueError(f'no remaining slot of type {kind}' + (f' on explicit hardpoint {selected}' if selected else ''))
            hid, local, slot = choices[0]
            used.add((hid, local))
            result.update(hardpoint=hid, slot=local)
            options = [a for a in slot if a.get('AName') and a.get('search') in aliases]
            if not options:
                raise ValueError(f'no matching attachment alias at {hid}/{local}')
            choice = options[0]  # XML priority precedes less-specific matches and the generic fallback.
            if any(o.get('search') == choice.get('search') and o.get('AName') != choice.get('AName') for o in options):
                raise ValueError(f'multiple attachments for the same alias {choice.get("search")} at {hid}/{local}')
            result.update(alias=choice.attrib['search'], attachment=choice.attrib['AName'])
        except (KeyError, ValueError) as exc:
            result['issue'] = source_error(exc)
        yield result


def fire_nodes(cf, data):
    model = cf.Model(data)
    result = []
    for node, item in model.nodes.items():
        name = item['name']
        match = re.fullmatch(r'fire(\d*)', name.casefold())
        if not match:
            continue
        seen = set()
        parent = node
        while parent != -1:
            if parent in seen:
                raise ValueError(f'cyclic CGA transform for {name}')
            seen.add(parent)
            parent = model.nodes[parent]['parent']
        axes, position = model.node_matrix(node)
        result.append((int(match.group(1) or 1), name, axes[1], position))
    result.sort(key=lambda node: node[0])
    if not result:
        raise ValueError('CGA has no fire helper')
    seen = Counter(node[0] for node in result)
    missing = sorted(set(range(1, max(seen) + 1)) - set(seen))
    repeated = sorted(i for i, count in seen.items() if count > 1)
    if missing or repeated:
        raise ValueError(f'invalid CGA fire helper numbering: missing {missing}, repeated {repeated}')
    return result


class DonorGeometry:
    def __init__(self, root, game, cf, convert):
        self.root, self.game, self.cf, self.convert = root, game, cf, convert
        self.members = defaultdict(list)
        self.helpers = {}
        from zipfile import ZipFile
        paths = list((game / 'mechs').glob('*.pak'))
        if (game / 'Objects.pak').is_file():
            paths.append(game / 'Objects.pak')
        for path in paths:
            with ZipFile(path) as pak:
                for info in pak.infolist():
                    if info.filename.casefold().endswith(('.cga', '.cgf', '.skin', '.chr')):
                        self.members[case_name(info.filename)].append((path, info.filename))

    def attach(self, mesh_pak, attachment):
        from zipfile import ZipFile
        binding = attachment.get('Binding', '')
        matches = self.members.get(case_name(binding), [])
        local = [candidate for candidate in matches if candidate[0] == mesh_pak]
        options = local or matches
        if len(options) != 1:
            raise ValueError(f'{len(options)} matching physical files for {binding!r}')
        pak, member = options[0]
        key = (pak, member)
        if key not in self.helpers:
            try:
                with ZipFile(pak) as reader:
                    self.helpers[key] = fire_nodes(self.cf, reader.read(member))
            except READ_ERRORS as exc:
                self.helpers[key] = source_error(exc)
        cached = self.helpers[key]
        if isinstance(cached, str):
            raise ValueError(f'{pak.name}/{member}: {cached}')
        bone = attachment.get('BoneName')
        if not bone:
            raise ValueError('CDF attachment has no posed bone')
        position = self.convert.floats(attachment.attrib['Position'])
        rotation = self.cf.quaternion_matrix(*self.convert.floats(attachment.attrib['Rotation'])).T
        helpers = []
        for number, name, axis, tip in cached:
            world = self.convert.to_chassis(tip @ rotation + position)
            forward = self.convert.direction_to_chassis(axis @ rotation)
            length = math.sqrt(sum(c * c for c in forward))
            if length < 1.e-8 or not all(math.isfinite(x) for x in (*world, *forward)):
                raise ValueError(f'invalid transform for {name}')
            helpers.append(dict(name=name, position_cm=world.round(4).tolist(), forward=(forward / length).round(6).tolist()))
        center = [round(sum(point['position_cm'][axis] for point in helpers) / len(helpers), 4) for axis in range(3)]
        return dict(binding=member, archive=pak.name, bone=bone, tip_cm=center, helpers=helpers)


def donor_definition(row):
    return row['base_definition'] if 'base_definition' in row else row['definitions'][0]


def variant_plan(row, art, data, game, geometry, catalog, layout, attachments):
    definition = donor_definition(row)['path']
    source = ET.fromstring(data.read(row['loadouts'][0]['path']))
    if 'donor' in row:
        sections = {region: section['hardpoints'] for region, section in row['donor']['sections'].items()}
    else:
        # A malformed tuning constant can block stats extraction and still have verifiable geometry.
        mdf = ET.fromstring(art.read(definition))
        body = {c.attrib['Name']: c for c in mdf.findall('ComponentList/Component')}
        stock = {c.attrib['Name']: c for c in source.iter('component')}
        pods = selected_omnipods(art, data, str(Path(definition).parent), body, stock)
        sections = {region: [dict(id=h.attrib['ID'], type=int(h.attrib['Type']))
                             for h in (*b, *pods.get(region, (None, ()))[1]) if h.tag == 'Hardpoint']
                    for region, b in body.items()}
    seats = []
    issues = []
    for component in source.iter('component'):
        region = component.attrib['Name']
        guns = component.findall('Weapon')
        if not guns:
            continue
        # These 1.4.343.0 loadouts name a missile port for their left-arm machine gun.
        # The MDF declares ballistic hardpoint 1 on this arm. Resolve its actual CDF barrel
        # and measured fire helper normally, retaining the stale ID on the seat for review.
        corrected_ids = None
        if (row['key'] in ('blr-3m', 'blr-3mp') and region == 'left_arm' and
                row.get('donor', {}).get('client_build') == '1.4.343.0' and
                [h['id'] for h in sections[region] if h['type'] == 0] == ['1']):
            corrected_ids = {(1024, '4'): '1'}
        for seat in select_slots(sections.get(region, ()), guns, catalog, layout, corrected_ids):
            seat['region'] = region
            seats.append(seat)
            if 'issue' not in seat:
                try:
                    name = seat['attachment']
                    options = attachments.get(case_name(name), ())
                    if len(options) != 1:
                        raise ValueError(f'{len(options)} CDF attachments named {name!r}')
                    seat.update(geometry.attach(game / 'mechs' / donor_definition(row)['archive'], options[0]))
                except READ_ERRORS as exc:
                    seat['issue'] = source_error(exc)
            if 'issue' in seat:
                issues.append(f'{region} item {seat["item"]}: {seat["issue"]}')
    counts = Counter(case_name(s['attachment']) for s in seats if 'attachment' in s)
    for name, count in counts.items():
        if count > 1:
            issues.append(f'{count} stock weapons assigned to the same attachment {name}')
    return dict(status='needs_review' if issues else 'complete', seats=seats, issues=issues)


def cross_check_art(plans, root, build):
    reports = root / 'Saved' / ('StockPort-' + build)
    comparisons = {}
    for f in reports.glob('*/*.json'):
        if f.stem != f.parent.name:
            continue
        report = json.loads(f.read_text())
        row = plans.get((f.parent.name.casefold(), report['variant'].casefold()))
        if report.get('client_build') != build or not row:
            continue
        art_ports = {p['piece']: p for p in report['ports'].values() if p['stock']}
        seats = [s for s in row['mount_plan'].get('seats', []) if s['item'] not in OMITTED_STOCK_WEAPONS]
        errors = []
        if len(seats) != len(art_ports):
            errors.append(f'{len(seats)} planned seats vs {len(art_ports)} exported')
        peak = 0.
        for seat in seats:
            p = art_ports.get(seat.get('attachment'))
            if (not p or 'helpers' not in seat or
                    (str(seat['item']), seat['region'], seat['hardpoint'], seat['slot']) !=
                    (str(p['item']), p['component'], p['hardpoint'], p['slot'])):
                errors.append(f'port mismatch on {seat.get("attachment", seat["item"])}')
                continue
            peak = max(peak, math.dist(seat['tip_cm'], p['position_cm']))
            tubes = p['tubes'] or [p['position_cm']]
            if len(tubes) != len(seat['helpers']):
                errors.append(f'{p["piece"]} helper count')
            else:
                peak = max(peak, *(math.dist(helper['position_cm'], tip) for helper, tip in zip(seat['helpers'], tubes)))
        if peak > .02:
            errors.append(f'exported tip or tube differs by {peak:.3f} cm')
        comparisons[row['key']] = dict(stock_seats=len(seats), max_error_cm=round(peak, 5), issues=errors)
    return comparisons


def plan_roster(roster, game, root):
    sys.path.insert(0, str(root / 'ArtSource/Chassis/DragonSlayer'))
    import convert as convert
    import cryfile as cf
    geometry = DonorGeometry(root, game, cf, convert)
    by_pak = defaultdict(list)
    for row in roster['variants']:
        if row['status'] != 'unpaired_source':
            by_pak[donor_definition(row)['archive']].append(row)
    data = cf.Pak(game / 'GameData.pak')
    with closing(data.zip):
        definitions = ET.fromstring(data.read('Libs/Items/Weapons/Weapons.xml'))
        catalog = {}
        for w in definitions.iter('Weapon'):
            stats = w.find('WeaponStats')
            if stats is not None and stats.get('type') in convert.HARDPOINT_TYPE:
                catalog[int(w.attrib['id'])] = (convert.HARDPOINT_TYPE[stats.attrib['type']],
                                                set(w.get('HardpointAliases', '').split(',')))
        for filename, rows in by_pak.items():
            art = cf.Pak(game / 'mechs' / filename)
            with closing(art.zip):
                folder = Path(donor_definition(rows[0])['path']).parent
                try:
                    cdf = ET.fromstring(art.read(str(folder / (folder.name + '.cdf'))))
                    defs = ET.fromstring(art.read(str(folder / (folder.name + '-hardpoints.xml'))))
                    layout = {h.attrib['id']: h.findall('WeaponSlot') for h in defs.findall('Hardpoint')}
                    attachments = defaultdict(list)
                    for attachment in cdf.iter('Attachment'):
                        attachments[case_name(attachment.get('AName', ''))].append(attachment)
                except READ_ERRORS as exc:
                    for row in rows:
                        row['mount_plan'] = dict(status='needs_review', issues=[source_error(exc)], seats=[])
                    continue
                for row in rows:
                    try:
                        row['mount_plan'] = variant_plan(row, art, data, game, geometry, catalog, layout, attachments)
                    except READ_ERRORS as exc:
                        row['mount_plan'] = dict(status='needs_review', issues=[source_error(exc)], seats=[])
    index = {(r['chassis'].casefold(), r['donor']['variant'].casefold()): r for rows in by_pak.values()
             for r in rows if 'donor' in r}
    roster['geometry_comparison'] = cross_check_art(index, root, roster['client_build'])
