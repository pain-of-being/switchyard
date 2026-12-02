"""Build stock fitting profiles from donor components and measured weapon stations."""
import argparse
from collections import Counter
import json
from pathlib import Path
from zipfile import ZipFile

from ExportStockChassisStats import OMITTED_STOCK_WEAPONS, REGIONS, extract, header, read_xml


ROOT = Path(__file__).resolve().parents[1]
REGION = dict(zip(REGIONS, ('Hull', 'Cockpit', 'LeftArm', 'RightArm', 'LeftLeg', 'RightLeg', 'LeftTorso', 'RightTorso')))
STOCK_FEEDS = {
    'NARCAmmo': 'NARC', 'SRMAmmoArtemis': 'SRMArtemis',
    'LRMAmmoArtemis': 'LRMArtemis', 'LB2-XACAmmo': 'LB2X',
    'RotaryAC2Ammo': 'RotaryAC2', 'RotaryAC5Ammo': 'RotaryAC5',
    'HeavyMachineGunAmmo': 'HeavyMachineGun', 'MRMAmmo': 'MRM',
    'ClanLB2-XACAmmo': 'ClanLB2X', 'ClanLB5-XACAmmo': 'ClanLB5X',
    'ClanLB10-XACAmmo': 'ClanLB10X', 'ClanLB20-XACAmmo': 'ClanLB20X',
    'ClanLRMAmmoArtemis': 'ClanLRMArtemis', 'ClanSRMAmmoArtemis': 'ClanSRMArtemis',
    'ClanNARCAmmo': 'ClanNARC', 'ClanLightMachineGunAmmo': 'ClanLightMachineGun',
    'ClanHeavyMachineGunAmmo': 'ClanHeavyMachineGun', 'ClanATMAmmo': 'ClanATM',
}
AMMO = {
    **STOCK_FEEDS,
    'UltraAC2Ammo': 'UltraAC2', 'UltraAC10Ammo': 'UltraAC10', 'UltraAC20Ammo': 'UltraAC20',
    'ClanUltraAC2Ammo': 'ClanUltraAC2', 'ClanUltraAC5Ammo': 'ClanUltraAC5', 'ClanUltraAC10Ammo': 'ClanUltraAC10', 'ClanUltraAC20Ammo': 'ClanUltraAC20',
    'StreakSRMAmmo': 'StreakSRM', 'ClanStreakSRMAmmo': 'ClanStreakSRM', 'AC2Ammo': 'AC2', 'AC10Ammo': 'AC10', 'LRMAmmo': 'LRM', 'SRMAmmo': 'SRM', 'AC20Ammo': 'AC20',
        'LB10-XACAmmo': 'LB10X', 'UltraAC5Ammo': 'UltraAC5', 'AC5Ammo': 'AC5', 'GaussAmmo': 'Gauss', 'ClanGaussAmmo': 'ClanGauss', 'ClanLRMAmmo': 'LRM', 'ClanSRMAmmo': 'SRM',
        'MachineGunAmmo': 'MachineGun', 'ClanMachineGunAmmo': 'MachineGun', 'AMSAmmo': 'AMS', 'ClanAMSAmmo': 'AMS'}
LEGACY = ('Stalker', 'Centurion', 'Catapult', 'Trebuchet', 'Locust')
KIND = {'beam': 'Energy', 'energy': 'Energy', 'ballistic': 'Ballistic', 'missile': 'Missile', 'ams': 'AMS'}


def catalog(data):
    def modules(path):
        return {int(row.attrib['id']): row for row in read_xml(data, 'Libs/Items/' + path)}
    return dict(pod_sets={int(p.attrib['id']): p.attrib['set'] for p in read_xml(data, 'Libs/Items/OmniPods.xml')},
                mech_factions={m.attrib['name'].lower(): m.attrib['faction'] for m in read_xml(data, 'Libs/Items/Mechs/Mechs.xml')},
                upgrades=modules('UpgradeTypes/UpgradeTypes.xml'), jets=modules('Modules/JumpJets.xml'),
                ammo=modules('Modules/Ammo.xml'), equipment={**modules('Modules/Equipment.xml'), **modules('Modules/MASC.xml')},
                weapons={w.attrib['id']: w for w in read_xml(data, 'Libs/Items/Weapons/Weapons.xml').iter('Weapon')})


def ammo_kinds(sections, ammo):
    """Keep the original MG feed key for single-size fits, including half-ton-only fits."""
    installed = {item for section in sections.values() for item in section['ammo']}
    kinds = {item: AMMO.get(ammo[item].find('AmmoTypeStats').attrib['type']) for item in installed}
    for kind in (*STOCK_FEEDS.values(), 'MachineGun', 'ClanUltraAC10', 'ClanUltraAC5'):
        weights = {item: float(ammo[item].find('ModuleStats').attrib['tons'])
                   for item in installed if kinds[item] == kind}
        if set(weights.values()) == {.5, 1.}:
            for item, weight in weights.items():
                if weight == .5:
                    kinds[item] = kind + 'Half'
    return kinds


def weapon_stats(items, item):
    weapon = items[str(item)]
    base = weapon.get('InheritFrom')
    return (items[base] if base else weapon).find('WeaponStats')


def profile(game, name, reports, data, *, source=None, port=None, slot_report=None, items=None, layout=None):
    port = port if port is not None else json.loads((reports / name / f'{name}.json').read_text())
    chassis = source['chassis'] if source else name
    stats = source['donor'] if source else extract(game, chassis, port['variant'])
    items = items or catalog(data)
    if port.get('client_build') and stats['client_build'] and port['client_build'] != stats['client_build']:
        raise ValueError(f'{name}: port report is from {port["client_build"]}, but client is {stats["client_build"]}. '
                         'Regenerate the art report from the selected client.')
    slots = {}
    if name not in LEGACY:
        report = slot_report if slot_report is not None else json.loads((reports / name / 'Slots.json').read_text())
        if (not stats['client_build'] or stats['client_build'] != port.get('client_build') or
                stats['client_build'] != report.get('client_build') or report['variant'].upper() != port['variant'].upper()):
            raise ValueError(f'{name}: slot and art reports must match the selected client build and variant')
        slots = {str(row['id']): row for row in report['slots'] if row['id'] is not None}
        if len(slots) != len(report['slots']) or slots.keys() != port['ports'].keys():
            raise ValueError(f'{name}: physical station IDs missing, duplicated, or without a corresponding supported port')
    engine = stats['engine_item']
    upgrades = items['upgrades']
    for part in ('Armor', 'Structure', 'HeatSinks'):
        if part not in stats['upgrades']:
            raise ValueError(f'{name}: missing donor {part} construction record')
    armor, structure, cooling = [upgrades[stats['upgrades'][part]] for part in ('Armor', 'Structure', 'HeatSinks')]
    # A Clan chassis can carry the same standard armor item as an Inner Sphere chassis.
    key = source['key'] if source else stats['variant']
    faction = items['mech_factions'].get(key.lower(), armor.attrib['faction'])
    material = {2810: 'Standard', 2816: 'Standard', 2811: 'Ferro', 2812: 'LightFerro', 2815: 'Ferro'}.get(stats['upgrades']['Armor'])
    structure_id = stats['upgrades']['Structure']
    # Artemis mass and slots are charged per installed enhanced launcher in the weapon catalog.
    if material is None or structure_id not in (3100, 3101, 3102, 3103):
        raise ValueError(f'{name}: unsupported armor or structure configuration')
    if faction not in ('Clan', 'InnerSphere'):
        raise ValueError(f'{name}: unrecognized technology {faction}')
    armor_per_ton = float(armor.find('ArmorTypeStats').attrib['armorPerTon'])
    endo = structure_id in (3101, 3102)
    sink_id = int(cooling.find('HeatSinkTypeStats').attrib['compatibleHeatSink'])
    if sink_id not in (3000, 3001, 3004):
        raise ValueError(f'{name}: unsupported installed heat sink {sink_id}')
    jets, ammo, weapons = (items[key] for key in ('jets', 'ammo', 'weapons'))
    kinds = ammo_kinds(stats['sections'], ammo)
    feeds, equipment, bin_sizes = Counter(), Counter(), {}
    fixed = stats['mass'] * float(structure.find('StructureTypeStats').attrib['weightPerTon'])
    sink_sections = [0] * len(REGIONS)
    engine_sinks = 0
    # Fixed center sinks fill the engine's extra slots first. The ten mandatory sinks
    # are already present in an engine of rating 250 or above.
    places = REGIONS if source else (c.get('Name') for c in
        read_xml(data, f'libs/mechloadout/{port["variant"]}.xml').iter('component'))
    for place in places:
        if place not in stats['sections']:
            continue
        # The first donor bin also defines the default home when fitting this ammo family.
        index, section = REGIONS.index(place), stats['sections'][place]
        # The shared fitting model already reserves the shoulder and upper actuator. A
        # donor's lower arm/hand actuator occupies another slot whenever it is installed.
        if name not in LEGACY and place in ('left_arm', 'right_arm'):
            state_key = 'LeftActuatorState' if place == 'left_arm' else 'RightActuatorState'
            state = stats['actuator_state'].get(state_key, 'EActuatorState_None')
            enabled = {'EActuatorState_None': (), 'EActuatorState_ArmsOnly': (1910,),
                       'EActuatorState_HandsAndArms': (1910, 1911)}[state]
            for internal in section['internals']:
                item = internal['item']
                if item in (1910, 1911) and (not internal['toggleable'] or item in enabled):
                    label = 'lower arm actuator' if item == 1910 else 'hand actuator'
                    equipment[REGION[place], label, 1] += 1
        for item in section['ammo']:
            row = ammo[item]
            ammo_type = row.find('AmmoTypeStats').attrib['type']
            kind = kinds[item]
            if kind is None:
                raise ValueError(f'{name} {place}: unsupported ammo {ammo_type} ({item})')
            weight = float(row.find('ModuleStats').attrib['tons'])
            size = (weight, int(row.find('AmmoTypeStats').attrib['numShots']))
            if weight not in (.5, 1.) or bin_sizes.setdefault(kind, size) != size:
                raise ValueError(f'{name} {place}: unsupported mixed bin sizes for {kind}')
            feeds[kind, REGION[place]] += 1
        for item in section['fixed'] + section['modules']:
            if item == engine['id']:
                continue
            if item == sink_id:
                sink_sections[index] += 1
            elif item in jets:
                mod = jets[item].find('ModuleStats')
                fixed += float(mod.attrib['tons'])
                kind = 'jump jet' if 1500 <= item <= 1504 else jets[item].attrib['name']
                equipment[REGION[place], kind, int(mod.attrib['slots'])] += 1
            elif source and item in items['equipment']:
                module = items['equipment'][item]
                fixed += float(module.find('ModuleStats').attrib['tons'])
                equipment[REGION[place], module.attrib['name'], int(module.find('ModuleStats').attrib['slots'])] += 1
            else:
                raise ValueError(f'{name} {place}: unsupported module {item}')
        if place == 'centre_torso':
            engine_sinks = min(sink_sections[index], max(0, engine['sink_capacity'] - 10))
            sink_sections[index] -= engine_sinks
    fixed += sum(sink_sections) + engine_sinks - max(0, 10 - stats['engine'] // 25)
    rows = [f'inline constexpr FStockStation {name}Stations[] = {{' if port['ports'] else
            f'inline constexpr std::array<FStockStation, 0> {name}Stations = {{']
    if layout is None:
        with ZipFile(game / 'mechs' / f'{chassis.lower()}.pak') as art:
            layout = read_xml(art, f'objects/mechs/{chassis}/{chassis}-hardpoints.xml')
    stations = {h.get('id'): h.findall('WeaponSlot') for h in layout.findall('Hardpoint')}
    for mount, station in sorted(port['ports'].items(), key=lambda item: int(item[0])):
        item = station['item']
        kind = 'AMS' if item in ('1014', '1237') else KIND[weapon_stats(weapons, item).attrib['type'].lower()]
        group = int(station['group']) if station['stock'] else 0
        if station['stock'] and kind == 'AMS' and group == 0:
            group = 1  # Automated AMS has no player trigger group. Nonzero distinguishes factory installed.
        if station['stock'] and not 1 <= group <= 6:
            raise ValueError(f'{name}: stock item {item} in {station["component"]} needs a supported group (got {group})')
        if kind == 'AMS' and (not source or not station['stock']):
            feeds['AMS', REGION[station['component']]] = 1
        # A laser swap retains the gun and physical proxy if the archive actually selects that same CGA.
        standard_beams = []
        if kind == 'Energy':
            attachments = stations[station['hardpoint']][station['slot'] - 1].findall('Attachment')
            for weapon_id in ('1003', '1001', '1008'):
                aliases = weapons[weapon_id].get('HardpointAliases', '').split(',')
                selected = next((a.get('AName') for a in attachments if a.get('search') in aliases), None)
                if selected == station['piece']:
                    standard_beams.append(weapon_id)
        compatible = ', {' + ', '.join(standard_beams) + '}' if standard_beams else ''
        if name not in LEGACY:
            row = slots[mount]
            region, local = row['section'], row['local']
            if (region != station['component'] or row['hardpoint'] != station['hardpoint'] or row['slot'] != station['slot'] or
                    (station['stock'] and (row['item'] != item or int(row['group']) != int(station['group'])))):
                raise ValueError(f'{name}: donor, posed geometry and mounted item disagree at station {mount}')
            compatible = (compatible or ', {}') + f', ERegion::{REGION[region]}, {local}'
        rows.append(f'    {{{mount}, {item}, ESocketKind::{kind}, {group}{compatible}}},')
    # Every retained donor weapon must stay in its original section and group.
    wanted = Counter((region, item, group) for region, guns in stats['weapons'].items()
                     for item, group in guns if not source or item not in OMITTED_STOCK_WEAPONS)
    ports = Counter((s['component'], int(s['item']), int(s['group'])) for s in port['ports'].values() if s['stock'])
    if wanted != ports:
        raise ValueError(f'{name}: donor weapons disagree with exported stations: missing {wanted-ports}, extra {ports-wanted}')
    # A refit can use another ammo family in the same hardpoint. Keep its starter ton in
    # the stock ammunition bay. StarterBins adds it only when that new gun is installed.
    for family in (('LRM', 'SRM'), ('AC10', 'AC5', 'Gauss', 'AC20') if name not in LEGACY else ('AC10', 'AC5', 'Gauss')):
        home = next((region for (kind, region) in feeds if kind in family), None)
        if home:
            for kind in family:
                if all(installed != kind for installed, _ in feeds):
                    feeds[kind, home] = 1
    if source:
        for place in REGIONS:
            actual = len(stats['sections'][place]['ammo'])
            if actual > (1 if place == 'head' else 12):
                raise ValueError(f'{name} {place}: factory ammo placement exceeds fitting support ({actual} bins)')
    rows += ['};', (f'inline constexpr FAmmoFeed {name}Feeds[] = {{' if feeds else
                    f'inline constexpr std::array<FAmmoFeed, 0> {name}Feeds = {{')]
    for (kind, region), units in feeds.items():
        size = f', {bin_sizes[kind][0]:g}, {bin_sizes[kind][1]}' if name not in LEGACY and kind in bin_sizes else ''
        rows.append(f'    {{EAmmo::{kind}, ERegion::{region}, {units}{size}}},')
    rows += ['};', f'inline constexpr FFixedComponent {name}Equipment[] = {{', '    {ERegion::Cockpit, "Cockpit"},']
    for (region, kind, slots), units in equipment.items():
        if kind == 'jump jet':
            rows.append(f'    StockJets(ERegion::{region}, {units}),')
            continue
        label = (kind[0].upper() + kind[1:]) if units == 1 else f'{units} {kind}s'
        rows.append(f'    {{ERegion::{region}, "{label}", {units * slots}}},')
    tuning = ''
    construction = ''
    if name not in LEGACY:
        array = '{' + ', '.join(map(str, sink_sections)) + '}'
        tuning = f', EFaction::{faction}, {str(sink_id != 3000).lower()}, {engine_sinks}, {array}'
        construction = (f', EFaction::{faction}, {str(engine["fixed"]).lower()}, {str(endo).lower()}, '
                        f'{armor_per_ton:g}, EArmorMaterial::{material}')
    if name == 'BAS7DDCESCORT':
        construction = f', EFaction::{faction}, true, {str(endo).lower()}, {armor_per_ton:g}, EArmorMaterial::{material}, true'
    if source:
        capacity = [len(stats['sections'][place]['ammo']) for place in REGIONS]
        if max(capacity) > 4:
            construction += ', false, {' + ', '.join(map(str, capacity)) + '}'
    rows += ['};', f'inline constexpr auto {name}Armor = PortArmor(StockChassis::{name}{tuning});',
             f'inline constexpr auto {name}Profile = MakeStockProfile(StockChassis::{name}, {name}Stations,',
             f'    {name}Feeds, {name}Equipment, {name}Armor, {fixed:g}{construction});', '']
    engine_type = None
    if faction == 'Clan':
        engine_name = engine['name'].rsplit('_', 1)[0]
        engine_type = {'Engine_Clan_XL': 'ClanXL', 'Engine_Std': 'Standard'}.get(engine_name)
        if engine_type is None or (engine['slots'], engine['side_slots']) != (6, 2 if engine_type == 'ClanXL' else 0):
            raise ValueError(f'{name}: unsupported Clan engine {engine["name"]}')
    return header(dict(stats, variant=source['key']) if source else stats, name, engine_type=engine_type, pod_sets=items.get("pod_sets")), '\n'.join(rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('--reports', type=Path, default=ROOT / 'Saved/StockPort')
    parser.add_argument('--output', type=Path, default=ROOT / 'Source/MechPrototype')
    parser.add_argument('--chassis', nargs='+', help='Emit stand-alone stock fit files for selected chassis')
    args = parser.parse_args()
    names = args.chassis or LEGACY
    try:
        with ZipFile(args.game / 'GameData.pak') as data:
            profiles = {name: profile(args.game, name, args.reports, data) for name in names}
    except (FileNotFoundError, KeyError, ValueError) as error:
        parser.error(str(error))
    args.output.mkdir(parents=True, exist_ok=True)
    comment = '// Generated by Scripts/ExportStockFitProfiles.py. Mount IDs are persistent.\n'
    for name, (source, fit) in profiles.items():
        (args.output / f'{name}StockStats.h').write_text(source, encoding='utf-8')
        if args.chassis:
            (args.output / f'{name}StockFit.inl').write_text(comment + fit, encoding='utf-8')
    if not args.chassis:
        (args.output / 'StockPortFits.inl').write_text(comment + '\n'.join(text for _, text in profiles.values()), encoding='utf-8')
