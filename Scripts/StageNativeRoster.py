"""On Windows, import and exercise approved, exported variants in an isolated UE project.

Run with Windows Python (UE's bundled python.exe works) and a staging .uproject.
Modes can run separately; each native import and pair of gameplay checks is resumable.
For example: python Scripts/StageNativeRoster.py all C:/Temp/Stage/MechPrototype.uproject Saved/RosterBatch-1.4.343.0
The private stage needs the project config, the current Editor module, the ControlCourse map and ordinary stock content.
Use a real, private Content/LocalPlaytests/StockRoster folder. Successful publication creates its own live receipts.
"""
from BatchStockChassis import asset_key
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'Scripts'


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix('.tmp')
    tmp.write_text(json.dumps(data, indent=2), encoding='utf-8')
    tmp.replace(path)


def private(path, root):
    if not path.resolve().is_relative_to(root.resolve()) or path.resolve().is_relative_to((ROOT / 'Content').resolve()):
        raise ValueError(f'Staging output resolves outside private project: {path}')


def native_files(folder, key):
    return [folder / f'{name}.uasset' for name in (f'SK_{key}', f'SM_{key}Cockpit', f'DA_{key}Hits')]


def latest(paths):
    return max(p.stat().st_mtime_ns for p in paths)


def complete(receipt, status):
    return receipt.is_file() and read(receipt).get('status') == status


@contextmanager
def stage_lock(path):
    import msvcrt
    with path.open('a+b') as stream:
        stream.seek(0)
        msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
        try:
            yield
        finally:
            stream.seek(0)
            msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)


def run(options):
    project = options.project.resolve(strict=True)
    stage, reports = project.parent, options.reports.resolve(strict=True)
    if stage == ROOT or stage.is_relative_to(ROOT / 'Content'):
        raise ValueError('Supply a separate staging .uproject')
    proof = stage / 'Saved' / 'NativeRoster' / reports.name
    private(proof, stage)
    proof.mkdir(parents=True, exist_ok=True)
    source = stage / 'Content' / 'LocalPlaytests' / 'StockRoster'
    private(source, stage)
    shared = source / 'SharedTextures'
    private(shared, stage)
    approved = read(reports / 'FitApproved.json')
    jobs = []
    for fit in approved['profiles']:
        key, variant = fit['asset'], fit['variant'].upper()
        out_of_range = (options.min_index is not None and fit['index'] < options.min_index or
                        options.max_index is not None and fit['index'] > options.max_index)
        if key in options.exclude or (out_of_range and key not in options.include_extra):
            continue
        if not re.fullmatch(r'B[A-Z0-9]+', key) or key != asset_key(variant):
            raise ValueError(f'Invalid approved key {key} / {variant}')
        if options.asset and key not in options.asset:
            continue
        queue = reports / 'Queue' / (key + '.json')
        if not queue.is_file() or read(queue)['status'] != 'exported' or not (reports / key / 'Slots.json').is_file():
            continue
        private(source / key, stage)
        jobs.append({'asset': key, 'variant': variant, 'receipt': str(proof / 'Imports' / (key + '.json')),
                     'materials_only': options.materials_only})
    if options.asset and not set(options.asset) <= {j['asset'] for j in jobs}:
        raise ValueError('Some requested keys are not both approved and fully exported')
    # Give early, distinct chassis priority. A later session will resume where this one stops.
    jobs.sort(key=lambda j: (reports / 'Queue' / (j['asset'] + '.json')).stat().st_mtime_ns)
    print(f'{len(jobs)} approved donor exports', flush=True)
    engine = options.engine / 'Engine' / 'Binaries' / 'Win64'
    executor = {'import': engine / 'UnrealEditor-Cmd.exe', 'check': engine / 'UnrealEditor.exe'}
    os.environ['UE_SKIP_UBT_SDK_SETUP'] = '1'
    for action, exe in executor.items():
        if options.mode in (action, 'all'):
            subprocess.run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                            SCRIPTS / 'Wait-GameFirewall.ps1', '-ExecutablePath', exe], check=True)

    def imported(j):
        receipt, key = Path(j['receipt']), j['asset']
        files = native_files(source / key, key)
        if not complete(receipt, 'imported'):
            return False
        info = read(receipt)
        if not info.get('glass_slot_case') and any(n.casefold() == 'glass' and n != 'glass' for n in
                                                  read(reports / key / 'Materials.json')['cockpit_slot_order']):
            return False
        donor = reports / key
        inputs = [donor / name for name in (key + '.json', 'Hits.json', 'Materials.json', 'Slots.json',
                                            'SK_' + key + '.glb', 'SM_' + key + 'Cockpit.glb')]
        return (all(f.is_file() for f in files) and
                all((shared / (n + '.uasset')).is_file() for n in info.get('shared_textures', [])) and
                info['report'] == str(reports / key) and
                receipt.stat().st_mtime_ns >= latest(inputs + [reports / 'Queue' / (key + '.json')]))

    def check_file(j):
        return proof / 'Checks' / (j['asset'] + '.json')

    def checked(j):
        out = check_file(j)
        modules = stage / 'Binaries' / 'Win64' / 'UnrealEditor.modules'
        if options.same_production_as and Path(options.same_production_as).name != options.same_production_as:
            raise ValueError('--same-production-as expects a staged DLL filename')
        dll = modules.parent / (options.same_production_as or read(modules)['Modules']['MechPrototype'])
        receipt = Path(j['receipt'])
        return (imported(j) and complete(out, 'passed') and out.stat().st_mtime_ns >= latest([receipt, dll]) and
                read(out).get('input_generation', receipt.stat().st_mtime_ns) == receipt.stat().st_mtime_ns)

    def call(action, flags, log, count):
        try:
            result = subprocess.run([executor[action], project, *flags, '-unattended', '-NoSplash', '-NoCrashDialog',
                                     '-nosound', f'-abslog={log}'], cwd=stage, stdout=subprocess.DEVNULL,
                                    stderr=subprocess.STDOUT, timeout=max(180, options.timeout * count),
                                    creationflags=subprocess.CREATE_NO_WINDOW)
            return result.returncode
        except subprocess.TimeoutExpired:
            print(f'Unreal timed out after writing {log}', flush=True)
            return -1

    def batch(action, chunk):
        folder = proof / 'Runs' / uuid.uuid4().hex
        folder.mkdir(parents=True)
        print(f'{action}: ' + ', '.join(j['asset'] for j in chunk), flush=True)
        if action == 'import':
            manifest = folder / 'Input.json'
            write(manifest, chunk)
            call(action, ['-run=pythonscript', f'-script={SCRIPTS / "ImportStockChassis.py"}',
                          f'-StockBatchList={manifest}', f'-StockReports={reports}', '-d3d11', '-sm5'], folder / 'Import.log', len(chunk))
            # If a process crashed, retain every finished row. Retry missing receipts on a smaller group.
            missed = [j for j in chunk if not Path(j['receipt']).is_file() or complete(Path(j['receipt']), 'importing') or
                      Path(j['receipt']).stat().st_mtime_ns < manifest.stat().st_mtime_ns]
            if len(chunk) > 1 and missed:
                mid = max(1, len(missed) // 2)
                for half in [missed[:mid], missed[mid:]]:
                    if half:
                        batch(action, half)
            return
        generations = {j['asset']: Path(j['receipt']).stat().st_mtime_ns for j in chunk}
        manifest = folder / 'Variants.txt'
        manifest.write_text('\n'.join(j['variant'] for j in chunk) + '\n', encoding='utf-8')
        tubes = []
        for j in chunk:
            slots = read(reports / j['asset'] / 'Slots.json')['slots']
            tubes.extend(f'{j["variant"]} {s["id"]} {s["tubes"]}' for s in slots
                         if s['type'] == 'Missile' and s.get('item'))
        manifest.with_suffix('.txt.tubes').write_text('\n'.join(tubes) + '\n', encoding='utf-8')
        play = ['/Game/Automation/ControlCourse', '-game', '-RangeSmoke', '-RangeStockBatch', '-UseFixedTimeStep',
                '-fps=60', '-nullrhi', '-AssetGatherAll=false',
                f'-RangeRosterList={manifest}', f'-userdir={folder / "Profile"}']
        if options.audit_missiles:
            play.append('-RangeRosterMouthAudit')
        evidence, sampled_mouths = {}, {}
        armor, guns = {}, {}
        for phase in ['Fly', 'Reload']:
            log = folder / (phase + '.log')
            call('check', play + ['-RangeStockCanary' if phase == 'Fly' else '-RangeStockCanaryReload'], log, len(chunk))
            text = log.read_text(encoding='utf-8-sig', errors='replace') if log.is_file() else ''
            if phase == 'Fly':
                armor = dict(re.findall(r'Stock canary donor armor \| ([^| ]+) \| (\d+)/8 regions', text))
                guns = dict(re.findall(r'Stock deployment \| ([^| ]+) \| (\d+) guns fired', text))
                for match in re.finditer(r'Stock roster mouths \| (\S+) \| station (\d+) \| (\d+) mouths \| (\d+) missiles sampled \| first tube (\d+)', text):
                    station, mouths, missiles, first = (int(v) for v in match.groups()[1:])
                    sampled_mouths.setdefault(match[1], []).append(dict(station=station, mouths=mouths, missiles=missiles, first_tube=first))
            evidence[phase] = set(re.findall(r'Stock roster ' + phase + r' \| ([^| ]+) \| PASSED', text))
        for j in chunk:
            status = 'passed' if all(j['variant'] in records for records in evidence.values()) else 'failed'
            variant = j['variant']
            if armor.get(variant) != '8' or variant not in guns:
                status = 'failed'
            samples = sampled_mouths.get(variant, [])
            if options.audit_missiles:
                expected = {(int(slot), max(1, int(count))) for row in tubes for v, slot, count in [row.split()] if v == variant}
                observed = {(s['station'], s['mouths']) for s in samples if s['missiles'] > 0 and s['first_tube'] == 0}
                if not expected or observed != expected:
                    status = 'failed'
            generation = generations[j['asset']]
            if not imported(j) or Path(j['receipt']).stat().st_mtime_ns != generation:
                status = 'failed'
            write(check_file(j), {**j, 'status': status, 'input_generation': generation, 'missile_samples': samples, 'logs': str(folder), 'armor_regions': int(armor.get(variant, 0)),
                                  'guns_fired': int(guns.get(variant, 0)), 'reloaded': variant in evidence['Reload']})
            print(f'{j["variant"]} {status}', flush=True)

    def promote(j):
        key = j['asset']
        target = ROOT / 'Content' / 'LocalPlaytests' / 'StockRoster' / key
        published_receipt = reports / 'NativeChecks' / 'Passed' / (key + '.json')
        generation = Path(j['receipt']).stat().st_mtime_ns
        result = read(check_file(j))
        summary = {'status': 'promoted', 'asset': key, 'variant': j['variant'], 'stage': str(stage),
                   'import': str(j['receipt']), 'native_check': str(check_file(j)),
                   **{k: result[k] for k in ('logs', 'armor_regions', 'guns_fired', 'reloaded', 'missile_samples') if k in result}}
        if target.exists():
            if (not complete(published_receipt, 'promoted') or read(published_receipt)['asset'] != key or
                    not target.resolve().is_relative_to((ROOT / 'Content').resolve())):
                raise ValueError(f'Refusing to replace a directory outside roster ownership: {target}')
            if (read(published_receipt).get('stage') == str(stage) and
                    published_receipt.stat().st_mtime_ns >= Path(j['receipt']).stat().st_mtime_ns):
                if published_receipt.stat().st_mtime_ns < check_file(j).stat().st_mtime_ns:
                    write(published_receipt, summary)
                return
        target.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='RosterPromotion-', dir=ROOT / 'Saved') as tmp:
            pending = Path(tmp) / key
            textures = read(Path(j['receipt'])).get('shared_textures', [])
            if textures:
                target_shared = target.parent / 'SharedTextures'
                target_shared.mkdir(exist_ok=True)
                for name in textures:
                    if not re.fullmatch(r'T_(color|normal|mask)_[a-f0-9]{32}', name):
                        raise ValueError(f'Invalid shared texture dependency: {name}')
                    filename = name + '.uasset'
                    published = target_shared / filename
                    if not published.exists():
                        scratch = Path(tmp) / filename
                        shutil.copy2(shared / filename, scratch)
                        try:
                            scratch.rename(published)
                        except FileExistsError:
                            pass  # Another promotion finished the same immutable texture.
            def omit_legacy_textures(path, names):
                return ['Textures'] if textures and Path(path) == source / key and 'Textures' in names else []
            shutil.copytree(source / key, pending, ignore=omit_legacy_textures)
            if not checked(j) or Path(j['receipt']).stat().st_mtime_ns != generation:
                raise RuntimeError(f'{key} changed during publication; retry after its native checks')
            backup = reports / 'NativeChecks' / 'Previous' / key
            backup.parent.mkdir(parents=True, exist_ok=True)
            if backup.exists():
                if not target.exists():
                    backup.rename(target)
                else:
                    shutil.rmtree(backup)  # Completed swap from a previously interrupted publication.
            if target.exists():
                target.rename(backup)
            try:
                pending.rename(target)
            except OSError:
                if backup.exists():
                    backup.rename(target)
                raise
            if backup.exists():
                shutil.rmtree(backup)
        write(published_receipt, summary)
        print('promoted ' + key, flush=True)

    error = False
    for action in ['import', 'check', 'promote']:
        if options.mode not in (action, 'all'):
            continue
        with stage_lock(stage / ('.native-roster-' + action + '.lock')):
            if action == 'promote':
                for j in jobs:
                    if checked(j):
                        promote(j)
                continue
            accepted = imported if action == 'import' else checked
            pending = [j for j in jobs if (action == 'import' or imported(j)) and (options.materials_only or options.audit_missiles or not accepted(j))]
            if options.limit:
                pending = pending[:options.limit]
            for start in range(0, len(pending), options.batch_size):
                batch(action, pending[start:start + options.batch_size])
            error |= any(not accepted(j) for j in pending)
    return int(error)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['import', 'check', 'promote', 'all'])
    parser.add_argument('project', type=Path)
    parser.add_argument('reports', type=Path)
    parser.add_argument('--engine', type=Path, default=Path(os.environ.get('UE_ROOT', 'C:/Program Files/Epic Games/UE_5.8')))
    parser.add_argument('--batch-size', type=int, default=8)
    parser.add_argument('--limit', type=int)
    parser.add_argument('--timeout', type=int, default=80, help='maximum seconds per job in a process')
    parser.add_argument('--asset', action='append', help='specific approved asset key, repeatable')
    parser.add_argument('--audit-missiles', action='store_true', help='sample actual first salvo origins and physical tube wrap')
    parser.add_argument('--materials-only', action='store_true', help='refresh just existing native material packages for named variants')
    parser.add_argument('--same-production-as', metavar='DLL', help='reuse passing checks across a fixture-only relink of this staged runtime')
    parser.add_argument('--min-index', type=int, help='first inclusive stable factory catalog index')
    parser.add_argument('--max-index', type=int, help='last inclusive stable factory catalog index')
    parser.add_argument('--exclude-file', type=Path, help='JSON list of asset keys assigned to another importer')
    parser.add_argument('--include-extra-file', type=Path, help='JSON list of previously started keys outside the chosen range')
    args = parser.parse_args()
    if args.audit_missiles and (args.mode != 'check' or not args.asset):
        parser.error('--audit-missiles requires check and explicit missile-carrying --asset keys')
    if args.materials_only and (not args.asset or args.mode != 'import'):
        parser.error('--materials-only requires import and explicit --asset keys')
    args.include_extra = set(read(args.include_extra_file)) if args.include_extra_file else set()
    args.exclude = set(read(args.exclude_file)) if args.exclude_file else set()
    if args.batch_size < 1 or args.timeout < 1 or args.limit is not None and args.limit < 1:
        parser.error('batch-size, limit, and timeout must be positive')
    sys.exit(run(args))
