"""Inventory donor chassis and stage their stock build data without importing any live assets.

Run from WSL: python3 Scripts/StageStockRoster.py <client>/Game
Requires a C++20 compiler for reading the game's actual fitting and weapon catalogues.
The mount reader uses NumPy and Pillow, also supported via uv’s local cache.
Outputs go only to Saved/StockRoster-<client build>/.
"""
import argparse
import csv
from collections import Counter, defaultdict
from dataclasses import dataclass
from functools import lru_cache
import importlib.util
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import tempfile
from xml.etree import ElementTree as ET
from zipfile import BadZipFile, ZipFile

from BatchStockChassis import asset_key
from ExportStockChassisStats import OMITTED_STOCK_WEAPONS, REGIONS, client_build, extract, read_xml
from StockMountPlan import plan_roster
from StockImportReceipts import native_receipts, receipt_files

ROOT = Path(__file__).resolve().parents[1]
# Only the old layout is measured by this baseline, for comparing scans across releases.
LEGACY_LIMITS = dict(head=0, left_arm=3, right_arm=3, centre_torso=2, left_torso=4, right_torso=5)
PROTECTED_CHASSIS = {'atlas', 'victor', 'timberwolf'}
DEDICATED_ASSETS = {
    'tbr-prime': ('Switchyard/Chassis/Rig/SK_TimberWolf', 'LocalPlaytests/TimberWolfCockpit/SM_TimberWolfCockpit',
                  'Switchyard/Chassis/Rig/DA_TimberWolfDoll'),
    'vtr-ds': ('LocalPlaytests/DragonSlayer/SK_VictorDragonSlayer', 'LocalPlaytests/DragonSlayer/SM_DragonSlayerCockpit',
               'LocalPlaytests/DragonSlayer/DA_VictorHitModel'),
}
RUNTIME_PROBE = r"""
#include "MechLoadout.h"
#include <cstdio>
int main() {
    for (const auto* fit : Armory::FactoryFits)
        std::printf("fit\t%s\t%d\n", fit->Chassis().StockLabel, fit->IsDeployable());
    for (const auto* weapon : Armory::LiveWeapons)
        std::printf("weapon\t%d\n", weapon->ClientItemId);
}
"""


def runtime_catalog(root):
    with tempfile.TemporaryDirectory(prefix='sy-roster-') as tmp:
        exe = Path(tmp) / 'catalog'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-I', str(root / 'Source/MechPrototype'),
                        '-x', 'c++', '-', '-o', str(exe)], input=RUNTIME_PROBE, text=True, check=True)
        rows = subprocess.check_output([str(exe)], text=True).splitlines()
    weapons = {1014, 1237}  # IS and Clan AMS use the dedicated defense slot.
    fits = {}
    for row in rows:
        kind, *values = row.split('\t')
        if kind == 'fit':
            fits[values[0].casefold()] = values[1] == '1'
        elif kind == 'weapon':
            weapons.add(int(values[0]))
    if not fits or len(weapons) == 2:
        raise ValueError('Runtime catalogue returned no stock fits or weapons.')
    return fits, weapons


@dataclass(frozen=True)
class Member:
    archive: str
    path: str
    offset: int

    @property
    def key(self):
        return PurePosixPath(self.path).stem.casefold()


def pair_members(definitions, loadouts):
    """Case-fold only for lookup. Ambiguous paths stay separate and are never guessed."""
    mdfs = defaultdict(list)
    stocks = defaultdict(list)
    for member in definitions:
        mdfs[member.key].append(member)
    for member in loadouts:
        stocks[member.key].append(member)
    for key in sorted(mdfs.keys() | stocks.keys()):
        ds, ls = mdfs[key], stocks[key]
        if len(ds) == len(ls) == 1:
            yield key, ds, ls, None
        else:
            reason = ('no matching MDF' if not ds else 'no matching stock loadout' if not ls else
                      'ambiguous MDF/loadout match')
            yield key, ds, ls, reason


def link_alternate_loadouts(rows):
    """A tutorial or alternate XML can explicitly name an existing stock design via MechID."""
    by_id = defaultdict(list)
    for row in rows:
        if row['status'] != 'unpaired_source' and row.get('source_mech_id'):
            by_id[row['source_mech_id']].append(row)
    for row in rows:
        if row['status'] != 'unpaired_source' or row['definitions'] or len(row['loadouts']) != 1:
            continue
        candidates = by_id.get(row.get('source_mech_id'), [])
        if len(candidates) == 1:
            base = candidates[0]
            row.update(status='alternate_loadout', chassis=base['chassis'], base_variant=base['key'],
                       base_definition=base['definitions'][0], promotion='alternate_loadout_only',
                       notes=[f'alternate loadout for {base["key"]} by source MechID {row["source_mech_id"]}; no separate MDF'])
        elif candidates:
            row['notes'].append('ambiguous MechID: ' + ', '.join(r['key'] for r in candidates))


def list_members(archive, predicate):
    with ZipFile(archive) as pak:
        return [Member(archive.name, info.filename, info.header_offset) for info in pak.infolist()
                if predicate(info.filename.casefold())]


@lru_cache(maxsize=None)
def batch_asset_keys(root):
    path = root / 'Source/MechPrototype/RosterFactoryCatalog.inl'
    if not path.is_file():
        return {}
    return {key.casefold(): asset for asset, key in
            re.findall(r'^ROSTER_FIT\((\w+), "([^"]+)"', path.read_text(), re.M)}


def required_assets(root, key, chassis):
    if key in DEDICATED_ASSETS:
        return DEDICATED_ASSETS[key]
    batch_asset = batch_asset_keys(root).get(key)
    if batch_asset:
        directory = f'LocalPlaytests/StockRoster/{batch_asset}'
        return tuple(f'{directory}/{name}' for name in (
            f'SK_{batch_asset}', f'SM_{batch_asset}Cockpit', f'DA_{batch_asset}Hits'))
    text = (root / 'Source/MechPrototype/RangeStockPort.h').read_text()
    for row in re.findall(r'\{Armory::[^}]+\}', text):
        paths = re.findall(r'TEXT\("/Game/(.*?)"\)', row)
        if len(paths) == 3 and Path(paths[0]).parent.name.casefold() == chassis.casefold():
            return paths
    return ()


def missing_materials(folder):
    materials = json.loads((folder / 'Materials.json').read_text())
    exterior = materials['skins']['stock']['slots']
    cockpit = materials['cockpit']['slots']
    missing = []
    for slots, names in ((exterior, materials['exterior_slot_order']), (cockpit, materials['cockpit_slot_order'])):
        for name in names:
            definition = slots.get(name) or exterior[name]  # a cockpit prop can use the exterior material
            for role, ref in definition['maps'].items():
                source = ref.get('client_path', '')
                if source.casefold().endswith('.ui'):
                    continue  # Original cockpit monitors draw dynamic UI content.
                if not ref.get('file') or not (folder / ref['file']).is_file():
                    missing.append(f'{name}/{role}: {source}')
    return missing


def staged_geometry(root, build):
    """Only complete exports from the selected client can pass the GLB/texture/proxy verifier."""
    directory = root / 'Saved' / ('StockPort-' + build)
    result = {}
    if not directory.is_dir():
        return result
    for path in sorted(directory.glob('*/*.json')):
        chassis = path.parent.name
        if path.stem != chassis:
            continue
        report = json.loads(path.read_text())
        key = (chassis.casefold(), report['variant'].casefold())
        if report.get('client_build') != build:
            result[key] = ('wrong_source_build', path.name)
            continue
        run = subprocess.run([sys.executable, str(root / 'ArtSource/Chassis/StockPort/verify.py'), chassis,
                              '--reports', str(directory)], text=True, capture_output=True, cwd=root)
        if run.returncode == 0:
            missing = missing_materials(path.parent)
            if missing:
                result[key] = ('export_needs_review', 'unresolved used material maps: ' + '; '.join(missing))
                continue
        detail = run.stdout.strip() if run.returncode == 0 else (run.stderr or run.stdout).strip()
        result[key] = ('ready_for_native_import' if run.returncode == 0 else 'export_needs_review', detail)
    return result


def classify(row, root, fits, supported, weapons):
    key = row['key']
    stats = row['donor']
    counts = row['weapon_counts']
    row['exceeds_legacy_layout'] = any(count > LEGACY_LIMITS.get(region, 0) for region, count in counts.items())
    equipped = {item for items in stats['weapons'].values() for item, group in items}
    missing = sorted(equipped - supported - OMITTED_STOCK_WEAPONS)
    row['missing_runtime_weapon_ids'] = missing
    notes = ['flamers omitted from stock fit'] if equipped & OMITTED_STOCK_WEAPONS else []
    if key not in fits:
        notes.append('no registered factory fit')
    elif not fits[key]:
        notes.append('registered factory fit fails deployment rules')
    if missing:
        notes.append('missing firing support: ' + ', '.join(f'{weapons.get(i, "unknown weapon")} ({i})' for i in missing))
    protected = row['chassis'].casefold() in PROTECTED_CHASSIS
    row['promotion'] = 'manual_only_preserve_existing_art' if protected else 'stage_only'
    if protected:
        notes.append('protected existing art; manual promotion only')
    if key not in fits:
        row['status'] = 'needs_firing_support' if missing else 'needs_factory_fit'
        notes.append('needs variant-specific seated view, firing ports and posed hit geometry verification')
    else:
        assets = required_assets(root, key, row['chassis'])
        absent = [p for p in assets if not (root / 'Content' / (p + '.uasset')).is_file()]
        if not assets:
            notes.append('no native bay asset registration')
        if absent:
            notes.append('missing native assets: ' + ', '.join(absent))
        row['status'] = ('registered_needs_work' if not fits[key] or missing or not assets or absent
                         else 'registered_and_installed')
        row['native_assets'] = list(assets)
    row['notes'] = notes


def stage(game, root, fits, supported):
    definitions = []
    archive_errors = []
    paks = sorted((game / 'mechs').glob('*'), key=lambda path: path.name.casefold())
    paks = [p for p in paks if p.is_file() and p.suffix.casefold() == '.pak']
    if not paks:
        raise ValueError(f'No mech archives in {game / "mechs"}')
    for pak in paks:
        try:
            definitions.extend(list_members(pak, lambda n: n.endswith('.mdf')))
        except (BadZipFile, OSError) as exc:
            archive_errors.append({'archive': pak.name, 'error': str(exc)})
    data_pak = game / 'GameData.pak'
    stocks = list_members(data_pak, lambda n: n.startswith('libs/mechloadout/') and n.endswith('.xml'))
    rows = []
    build = client_build(game)
    geometry = staged_geometry(root, build)
    with ZipFile(data_pak) as archive:
        weapon_data = read_xml(archive, 'Libs/Items/Weapons/Weapons.xml')
        weapons = {int(w.attrib['id']): w.attrib['name'] for w in weapon_data.iter('Weapon')}
        for key, ds, ls, reason in pair_members(definitions, stocks):
            row = dict(key=key, definitions=[vars(d) for d in ds], loadouts=[vars(s) for s in ls])
            rows.append(row)
            row['geometry_from_selected_build'] = 'unavailable'
            row['tested_in_game_from_selected_build'] = 'unverified'
            if reason:
                row.update(status='unpaired_source', notes=[reason])
                if not ds and len(ls) == 1:
                    try:
                        xml = ET.fromstring(archive.read(ls[0].path))
                        row['source_mech_id'] = xml.get('MechID')
                        row['loadout_name'] = xml.get('Name')
                        row['public'] = xml.get('Public')
                        row['weapon_counts'] = {c.attrib['Name']: len(c.findall('Weapon')) for c in xml.iter('component') if c.findall('Weapon')}
                        row['stock_weapon_count'] = sum(row['weapon_counts'].values())
                    except (KeyError, ValueError, ET.ParseError) as exc:
                        row['notes'].append(f'{type(exc).__name__}: {exc}')
                continue
            definition, stock = ds[0], ls[0]
            chassis = Path(definition.archive).stem
            row['chassis'] = chassis
            try:
                loadout = ET.fromstring(archive.read(stock.path))
                row['source_mech_id'] = loadout.get('MechID')
                row['public'] = loadout.get('Public')
                counts = {region.attrib['Name']: len(region.findall('Weapon')) for region in loadout.iter('component')}
                row['weapon_counts'] = {name: n for name, n in counts.items() if n}
                row['stock_weapon_count'] = sum(counts.values())
                stats = extract(game, chassis, Path(definition.path).stem, art_archive=game / 'mechs' / definition.archive)
                row['donor'] = stats
                classify(row, root, fits, supported, weapons)
                g_key = (chassis.casefold(), stats['variant'].casefold())
                state, evidence = geometry.get(g_key, ('awaiting_export', None))
                row['geometry_from_selected_build'] = state
                if evidence:
                    row['geometry_check'] = evidence
                if row['status'] == 'registered_and_installed':
                    row['notes'].append('playable local baseline; source build of the installed Unreal packages is unverified')
            except (OSError, BadZipFile, KeyError, ValueError, ET.ParseError, AttributeError, TypeError) as exc:
                row.update(status='source_review', notes=[f'{type(exc).__name__}: {exc}'])
    link_alternate_loadouts(rows)
    roster = dict(client_build=build, game=str(game), mech_archives=len(paks),
                source_mdfs=len(definitions), source_loadouts=len(stocks), unreadable_archives=archive_errors,
                runtime_weapons=sorted(supported), donor_weapon_names=weapons, variants=rows)
    plan_roster(roster, game, root)
    stage_dir = root / 'Saved' / ('StockPort-' + build)
    batch_dir = root / 'Saved' / ('RosterBatch-' + build)
    logs = receipt_files(stage_dir)
    for row in rows:
        plan = row.get('mount_plan')
        if plan and plan['issues']:
            row['notes'].extend(plan['issues'])
        comparison = roster['geometry_comparison'].get(row['key'], {})
        if comparison.get('issues') and row['geometry_from_selected_build'] == 'ready_for_native_import':
            row['geometry_from_selected_build'] = 'export_needs_review'
            row['notes'].extend(comparison['issues'])
        if 'donor' in row:
            asset = asset_key(row['key'])
            if asset == batch_asset_keys(root).get(row['key']) or (batch_dir / 'Queue' / (asset + '.json')).is_file():
                # Bulk jobs retain one durable receipt per installed bay.
                exported = batch_dir / asset / (asset + '.json')
                checked = batch_dir / 'NativeChecks/Passed' / (asset + '.json')
                if exported.is_file():
                    meta = json.loads(exported.read_text())
                    if meta.get('client_build') == build and meta['variant'].casefold() == row['donor']['variant'].casefold():
                        row['geometry_from_selected_build'] = 'exported'
                if checked.is_file() and row['status'] == 'registered_and_installed':
                    proof = json.loads(checked.read_text(encoding='utf-8-sig'))
                    if (proof.get('status') == 'promoted' and proof.get('asset') == asset
                            and proof.get('variant', '').casefold() == row['key']
                            and row['geometry_from_selected_build'] == 'exported'):
                        row['tested_in_game_from_selected_build'] = 'native_canary_passed'
                        row['native_canary_receipts'] = {'path': str(checked.relative_to(root))}
                        row['promotion'] = 'installed_stock_import'
                        row['notes'] = [note for note in row['notes'] if 'unverified' not in note]
                        if row['chassis'].casefold() in PROTECTED_CHASSIS:
                            row['notes'] = [note for note in row['notes'] if note != 'protected existing art; manual promotion only']
                            row['notes'].append('separate stock port preserves existing custom art')
                continue
            state, receipts = native_receipts(row, stage_dir, logs)
            row['tested_in_game_from_selected_build'] = state
            if receipts:
                row['native_canary_receipts'] = receipts
                if 'issue' in receipts:
                    row['notes'].append(receipts['issue'])
    return roster


def summarize(roster):
    rows = roster['variants']
    paired = [r for r in rows if r['status'] not in ('unpaired_source', 'alternate_loadout')]
    alternates = [r for r in rows if r['status'] == 'alternate_loadout']
    parsed = [r for r in paired if r['status'] != 'source_review']
    with_counts = [r for r in paired if 'weapon_counts' in r]
    ranked = Counter(i for row in parsed for i in row['missing_runtime_weapon_ids'])
    single_blockers = Counter()
    for row in parsed:
        missing = row['missing_runtime_weapon_ids']
        if len(missing) == 1 and row['status'] == 'needs_firing_support' and row.get('mount_plan', {}).get('status') == 'complete':
            single_blockers[missing[0]] += 1
    maximum = {}
    for region in (*REGIONS, 'total'):
        def count(r):
            return r['stock_weapon_count'] if region == 'total' else r['weapon_counts'].get(region, 0)
        amount = max(map(count, with_counts), default=0)
        maximum[region] = dict(count=amount, examples=[r['key'] for r in with_counts if amount and count(r) == amount][:5])
    return dict(client_build=roster['client_build'], mech_archives=roster['mech_archives'],
                source_mdfs=roster['source_mdfs'], source_loadouts=roster['source_loadouts'],
                matched_variants=len(paired), parsed_variants=len(parsed),
                chassis_with_matched_variants=len({r['chassis'] for r in paired}),
                unreadable_archives=roster['unreadable_archives'],
                status_counts=dict(sorted(Counter(r['status'] for r in rows).items())),
                alternate_loadouts=len(alternates),
                alternate_mount_plans=dict(sorted(Counter(r['mount_plan']['status'] for r in alternates).items())),
                stock_mount_plans=dict(sorted(Counter(r['mount_plan']['status'] for r in paired).items())),
                stock_seats=sum(len(r['mount_plan']['seats']) for r in paired),
                resolved_stock_seats=sum('helpers' in s for r in paired for s in r['mount_plan']['seats']),
                geometry_comparison=roster['geometry_comparison'],
                geometry_states=dict(sorted(Counter(r['geometry_from_selected_build'] for r in rows).items())),
                ready_for_native_import=[r['key'] for r in rows if r['geometry_from_selected_build'] == 'ready_for_native_import'],
                native_canaries_passed=[r['key'] for r in rows if r['tested_in_game_from_selected_build'] == 'native_canary_passed'],
                installed_playable_baselines=[r['key'] for r in rows if r['status'] == 'registered_and_installed'],
                old_layout_overflows=sum(any(n > LEGACY_LIMITS.get(s, 0) for s, n in r['weapon_counts'].items()) for r in with_counts),
                max_stock_weapons=maximum,
                omnimech_variants=sum(any(s['omnipod'] for s in r['donor']['sections'].values()) for r in parsed),
                fixed_engine_variants=sum(r['donor']['engine_item']['fixed'] for r in parsed),
                artemis_variants=sum(r['donor']['artemis'] for r in parsed),
                missing_weapon_variants=[dict(id=i, name=roster['donor_weapon_names'].get(i, 'unknown'), variants=n,
                                              sole_missing_weapon_with_complete_mounts=single_blockers[i])
                                         for i, n in ranked.most_common()])


def staging_directory(root, build):
    if not build or not re.fullmatch(r'\d+(?:\.\d+){1,4}', build):
        raise ValueError(f'Missing or invalid client BuildVersion: {build!r}')
    saved = root / 'Saved'
    output = saved / ('StockRoster-' + build)
    if not output.resolve().is_relative_to(saved.resolve()) or saved.is_symlink() or output.is_symlink():
        raise ValueError('The roster staging directory must be inside the project Saved folder.')
    output.mkdir(parents=True, exist_ok=True)
    return output


def write_reports(output, roster):
    summary = summarize(roster)
    # Each replacement installs a complete file. A partial scan leaves the preceding results intact.
    with tempfile.TemporaryDirectory(dir=output, prefix='.scanning-') as tmp:
        tmp = Path(tmp)
        (tmp / 'Roster.json').write_text(json.dumps(roster, separators=(',', ':')) + '\n', encoding='utf-8')
        (tmp / 'Summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
        with (tmp / 'Review.csv').open('w', newline='', encoding='utf-8') as stream:
            writer = csv.writer(stream)
            writer.writerow(['chassis', 'variant_key', 'variant_label', 'local_fit_status', 'physical_mount_plan', 'selected_build_geometry', 'selected_build_in_game_test', 'promotion', 'stock_weapons', 'notes'])
            for row in roster['variants']:
                writer.writerow([row.get('chassis', ''), row['key'], row.get('donor', {}).get('variant', ''),
                                 row['status'], row.get('mount_plan', {}).get('status', ''), row['geometry_from_selected_build'], row['tested_in_game_from_selected_build'],
                                 row.get('promotion', 'stage_only'), row.get('stock_weapon_count', ''), ' | '.join(row['notes'])])
        for name in ('Roster.json', 'Review.csv', 'Summary.json'):
            (tmp / name).replace(output / name)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path, help='Donor Game directory beside build_info.xml')
    args = parser.parse_args()
    if not importlib.util.find_spec('numpy') or not importlib.util.find_spec('PIL'):
        uv = shutil.which('uv')
        if uv:
            return sys.exit(subprocess.call([uv, 'run', '--offline', '--python', '3.11', '--with', 'numpy',
                                              '--with', 'pillow', 'python', str(Path(__file__).resolve()), *sys.argv[1:]]))
        parser.error('Install NumPy and Pillow for the donor CGA reader, or use the stockport uv environment.')
    game = args.game.resolve()
    try:
        output = staging_directory(ROOT, client_build(game))
        fits, weapons = runtime_catalog(ROOT)
        roster = stage(game, ROOT, fits, weapons)
        summary = write_reports(output, roster)
    except (OSError, ValueError, BadZipFile, ET.ParseError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'Roster staging failed: {exc}\n')
    print(f"{summary['matched_variants']} paired, {summary['parsed_variants']} parsed. {summary['status_counts']}")
    print(output / 'Review.csv')


if __name__ == '__main__':
    main()
