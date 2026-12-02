"""Read stock BattleMech and OmniMech fitting data from a local MWO Game directory."""
import argparse
import json
import re
from pathlib import Path
from xml.etree import ElementTree as ET
from zipfile import ZipFile

REGIONS = ('centre_torso', 'head', 'left_arm', 'right_arm', 'left_leg', 'right_leg', 'left_torso', 'right_torso')
# Preserve these weapons in donor records, but leave them out of playable stock fits.
OMITTED_STOCK_WEAPONS = frozenset((1007, 1210))  # IS and Clan flamers


def read_xml(pak, path):
    if isinstance(pak, ZipFile):
        names = {name.lower(): name for name in pak.namelist()}
        path = names[path.lower()]
    return ET.fromstring(pak.read(path))


def client_build(game):
    build = game.parent / 'build_info.xml'
    return ET.parse(build).findtext('BuildVersion') if build.is_file() else None


def selected_omnipods(art, data, folder, body, stock):
    """Resolve equipped pod IDs to their component definitions, including the locked center pod."""
    selected = {region: stock.get(region, {}).get('OmniPod') or component.get('OmniPod')
                for region, component in body.items()}
    selected = {region: item for region, item in selected.items() if item and item.lower() not in ('0', 'none')}
    if not selected:
        return {}
    index = {pod.get('id'): pod for pod in read_xml(data, 'Libs/Items/OmniPods.xml')}
    chassis = Path(folder).name
    sets = read_xml(art, f'{folder}/{chassis}-omnipods.xml')
    pods = {}
    for region, item in selected.items():
        pod = index.get(item)
        if pod is None or pod.get('chassis', '').lower() != chassis.lower() or pod.get('component') != region:
            raise ValueError(f'{chassis} {region}: invalid OmniPod ID {item}')
        definition = sets.find(f"./Set[@name='{pod.get('set')}']/component[@name='{region}']")
        if definition is None:
            raise ValueError(f'{chassis} {region}: missing OmniPod {item} definition for {pod.get("set")}')
        pods[region] = (int(item), definition)
    return pods


def extract(game, chassis, variant, *, art_archive=None):
    if art_archive is None:
        art_archive = game / 'mechs' / f'{chassis}.pak'
        if not art_archive.is_file():
            art_archive = game / 'mechs' / f'{chassis.lower()}.pak'
    with ZipFile(art_archive) as art, ZipFile(game / 'GameData.pak') as data:
        mdf = read_xml(art, f'objects/mechs/{chassis}/{variant}.mdf')
        stock = read_xml(data, f'libs/mechloadout/{variant}.xml')
        parts = {row.get('Name'): row for row in stock.iter('component')}
        bones = {row.get('Name'): row for row in mdf.iter('Component')}
        folder = f'objects/mechs/{chassis}'
        pods = selected_omnipods(art, data, folder, bones, parts)
        layout = read_xml(art, f'{folder}/{chassis}-hardpoints.xml')
        hardpoint_slots = {h.get('id'): len(h.findall('WeaponSlot')) for h in layout.findall('Hardpoint')}
        sections = {}
        for region in REGIONS:
            definition = bones[region]
            pod_id, pod = pods.get(region, (None, ()))
            contents = (*definition, *pod)
            sections[region] = dict(
                slots=int(definition.attrib['Slots']), omnipod=pod_id,
                hardpoints=[dict(id=h.get('ID'), type=int(h.attrib['Type']), mounts=hardpoint_slots[h.get('ID')])
                            for h in contents if h.tag == 'Hardpoint'],
                internals=[dict(item=int(i.attrib['ItemID']), toggleable=i.get('Toggleable') == '1')
                           for i in contents if i.tag == 'Internal'],
                fixed=[int(i.attrib['ItemID']) for i in contents if i.tag == 'Fixed'],
                modules=[int(i.attrib['ItemID']) for i in parts[region].findall('Module')],
                ammo=[int(i.attrib['ItemID']) for i in parts[region].findall('Ammo')])
        engines = {int(row.attrib['id']): row for row in read_xml(data, 'Libs/Items/Modules/Engines.xml')}
        installed_engines = [(item, fixed) for section in sections.values() for fixed, key in ((True, 'fixed'), (False, 'modules'))
                             for item in section[key] if item in engines]
        if len(installed_engines) != 1:
            raise ValueError(f'{variant}: expected one factory engine, found {installed_engines}')
        engine_id, engine_fixed = installed_engines[0]
        engine = engines[engine_id].find('EngineStats')
        upgrades = stock.find('Upgrades')
        artemis = upgrades.find('Artemis')
        actuators = stock.find('ActuatorState')
        mech, tune = mdf.find('Mech'), mdf.find('MovementTuningConfiguration')
        def movement(field):
            value = tune.attrib[field]
            # One 1.4.343.0 cosmetic MDF has a doubled decimal. Its 9SE sibling supplies the measured value.
            if variant.lower() == 'tdr-9sec' and field == 'TurnLerpLowRate' and value == '1..75':
                sibling = read_xml(art, f'{folder}/tdr-9se.mdf')
                value = sibling.find('MovementTuningConfiguration').attrib[field]
            try:
                return float(value)
            except ValueError as error:
                raise ValueError(f'{variant}: invalid {field} in the source MDF ({value!r})') from error
        def triple(stem):
            return [movement(stem + speed + 'Rate') for speed in ('Low', 'Mid', 'High')]
        def aim(axis):
            return [movement(key + axis) for key in ('MaxTorsoAngle', 'TorsoTurnSpeed', 'MaxArmRotation', 'ArmTurnSpeed')]
        return dict(
            variant=mech.attrib['Variant'], mass=int(mech.attrib['MaxTons']), engine=int(engine.attrib['rating']),
            min_engine=int(mech.attrib['MinEngineRating']), max_engine=int(mech.attrib['MaxEngineRating']),
            max_jets=int(mech.get('MaxJumpJets', '0')), speed=movement('MaxMovementSpeed'), reverse=movement('ReverseSpeedMultiplier'),
            accel=triple('AccelLerp'), brake=triple('DecelLerp'), turn=triple('TurnLerp'), yaw=aim('Yaw'), pitch=aim('Pitch'),
            front=[int(parts[r].attrib['Armor']) for r in REGIONS],
            rear=[int(parts[r + '_rear'].attrib['Armor']) if r + '_rear' in parts else 0 for r in REGIONS],
            structure=[int(bones[r].attrib['HP']) for r in REGIONS],
            single_sinks=[len(parts[r].findall("Module[@ItemID='3000']")) for r in REGIONS],
            weapons={r: [(int(w.attrib['ItemID']), int(w.get('WeaponGroup', '0'))) for w in parts[r].findall('Weapon')]
                     for r in REGIONS if parts[r].find('Weapon') is not None},
            client_build=client_build(game),
            engine_item=dict(id=engine_id, name=engines[engine_id].attrib['name'], fixed=engine_fixed,
                             slots=int(engine.attrib['slots']), side_slots=int(engine.attrib['sideSlots']),
                             sink_capacity=int(engine.attrib['heatsinks']), net_tons=float(engine.attrib['weight'])),
            upgrades={item.tag: int(item.attrib['ItemID']) for item in upgrades if 'ItemID' in item.attrib},
            artemis=artemis is not None and artemis.get('Equipped') == '1',
            actuator_state=actuators.attrib if actuators is not None else {},
            sections=sections)


def header(stats, symbol, *, engine_type=None, pod_sets=None):
    if not re.fullmatch('[A-Za-z][A-Za-z0-9]*', symbol):
        raise ValueError('Expected a C++ identifier for the chassis name')
    def fmt(value):
        if isinstance(value, list):
            return '{' + ', '.join(map(str, value)) + '}'
        return json.dumps(value)
    keys = ('variant', 'mass', 'engine', 'min_engine', 'max_engine', 'max_jets', 'speed', 'reverse',
            'accel', 'brake', 'turn', 'yaw', 'pitch', 'front', 'rear', 'structure', 'single_sinks')
    rows = [', '.join([fmt(stats['variant'].upper())] + [fmt(stats[key]) for key in keys[1:8]])]
    rows.extend(fmt(stats[key]) for key in keys[8:])
    pods = [stats['sections'][r]['omnipod'] or 0 for r in REGIONS]
    if any(pods) or engine_type:
        rows.append(fmt(pods) if any(pods) else "{}")
    if engine_type or (any(pods) and pod_sets is not None):
        rows.append(f"MechChassis::EEngineType::{engine_type or 'XLR'}")
    if any(pods) and pod_sets is not None:
        rows.append('{' + ', '.join(fmt(pod_sets[pod].upper()) if pod else 'nullptr' for pod in pods) + '}')
    return ('// Generated from the original stock MDF and loadout by Scripts/ExportStockChassisStats.py.\n'
            '#pragma once\n#include "StockChassisStats.h"\n\nnamespace StockChassis\n{\n'
            f'inline constexpr FStats {symbol} = {{\n    ' + ',\n    '.join(rows) + '\n};\n}\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('chassis')
    parser.add_argument('variant')
    parser.add_argument('--header', type=Path, help='Write a C++ header with the original movement and armor data')
    options = parser.parse_args()
    try:
        data = extract(options.game, options.chassis, options.variant)
    except (FileNotFoundError, KeyError, ValueError) as error:
        parser.error(str(error))
    if options.header:
        options.header.write_text(header(data, options.chassis), encoding='utf-8')
    else:
        print(json.dumps(data, indent=2))


if __name__ == '__main__':
    main()
