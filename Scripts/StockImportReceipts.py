"""Match full native imports and separate game/reload canary runs to a staged donor export."""
from datetime import datetime, timezone
import re

from ExportStockChassisStats import OMITTED_STOCK_WEAPONS


class ReceiptMismatch(ValueError):
    pass


def option(command, name):
    match = re.search(r'(?:^|\s)(?:"-' + name + r'=([^"]+)"|-' + name + r'=(?:"([^"]+)"|([^\s"]+)))',
                      command, re.I)
    return next((v for v in match.groups() if v is not None), '') if match else ''


def has_flag(command, name):
    return bool(re.search(r'(?:^|\s)"?-' + name + r'"?(?=\s|$)', command, re.I))


def normalized_path(path):
    value = path.replace('\\', '/').rstrip('/').casefold()
    # Windows and WSL can refer to the same donor input with different spellings.
    return re.sub(r'^([a-z]):/', r'/mnt/\1/', value)


def load_log(path):
    data = path.read_bytes()
    text = data.decode('utf-16' if data.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig', errors='replace')
    command = re.search(r'^LogInit: Command Line:\s*([^\r\n]+)', text, re.M | re.I)
    if not command:
        raise ReceiptMismatch(f'{path.name}: missing engine command line')
    if re.search(r'LogPython: Error:|LogTemp: Error: Range smoke failed|Fatal error:', text, re.I):
        raise ReceiptMismatch(f'{path.name}: logged check, importer or process failure')
    return command[1], text


def event_time(log, message):
    match = re.search(r'^\[([0-9.:-]+)\]\[\s*\d+\].*?'
                      + message + r'\s*$', log, re.I | re.M)
    if not match:
        raise ReceiptMismatch(f'missing timestamped receipt: {message}')
    return datetime.strptime(match[1], '%Y.%m.%d-%H.%M.%S:%f').replace(tzinfo=timezone.utc)


def receipt_files(reports):
    return {p.name.casefold(): p for p in (reports / 'NativeChecks').glob('*.log')}


def native_receipts(row, reports, names):
    """Evidence concerns this donor canary. It does not promote files or certify the ordinary launcher."""
    build = reports.name
    variant = row['donor']['variant']
    if not names:
        return 'unverified', {}
    expected = [f'Import-{row["chassis"]}.log', f'Fly-{variant}.log', f'Reload-{variant}.log']
    logs = [names.get(name.casefold()) for name in expected]
    if not any(logs):
        return 'unverified', {}
    # An import is shared by variants of a chassis. Only a matching flight/reload belongs to this fit.
    if not any(logs[1:]):
        return 'unverified', {}
    evidence = dict(logs=[p.name for p in logs if p])
    if not all(logs):
        evidence['issue'] = 'missing ' + ', '.join(name for name, path in zip(expected, logs) if not path)
        return 'partial_receipts', evidence
    try:
        if row['geometry_from_selected_build'] != 'ready_for_native_import':
            raise ReceiptMismatch('the matching donor geometry and used textures have not passed')
        (ic, il), (fc, fl), (rc, rl) = map(load_log, logs)
        source = normalized_path(option(ic, 'StockReports'))
        if source not in (normalized_path(str(reports)), 'saved/' + build.casefold()):
            raise ReceiptMismatch('import command points to a different report directory')
        if option(ic, 'StockChassis').casefold() != row['chassis'].casefold() or has_flag(ic, 'StockHitsOnly'):
            raise ReceiptMismatch('full native import for this chassis required')
        if normalized_path(option(ic, 'script') or option(ic, 'ExecutePythonScript')).split('/')[-1] != 'importstockchassis.py':
            raise ReceiptMismatch('expected the stock chassis importer')
        variant_re = re.escape(variant)
        for command in (fc, rc):
            if option(command, 'PilotChassis').casefold() != variant.casefold() or not has_flag(command, 'RangeStockBatch'):
                raise ReceiptMismatch('flight or reload command selected the wrong variant or fixture')
        if not has_flag(fc, 'RangeStockCanary') or has_flag(fc, 'RangeStockCanaryReload') or not has_flag(rc, 'RangeStockCanaryReload'):
            raise ReceiptMismatch('expected separate flight and persisted canary reload')
        if normalized_path(option(fc, 'userdir')) != normalized_path(option(rc, 'userdir')):
            raise ReceiptMismatch('flight and reload used different pilot profiles')
        imported = event_time(il, r'LogPython:\s*\S+ STOCK CHASSIS NATIVE IMPORT COMPLETE')
        armor = event_time(fl, rf'Stock canary donor armor \| {variant_re} \| 8/8 regions')
        omitted = sum(item in OMITTED_STOCK_WEAPONS for guns in row['donor'].get('weapons', {}).values()
                      for item, _ in guns)
        expected_guns = int(row['stock_weapon_count']) - omitted
        weapons = event_time(fl, rf'Stock deployment \| {variant_re} \| {expected_guns} guns fired \| [\d.]+ tons')
        flight = event_time(fl, rf'Stock chassis batch \| {variant_re} \| PASSED')
        reload = event_time(rl, rf'Stock canary reload PASSED \| {variant_re}')
        if not (imported <= armor <= weapons <= flight < reload):
            raise ReceiptMismatch('import, armor, firing and reload receipts are out of order')
        evidence.update(imported_utc=imported.isoformat(), flight_utc=flight.isoformat(), reloaded_utc=reload.isoformat())
        stage = reports / next(child.name for child in reports.iterdir() if child.name.casefold() == row['chassis'].casefold())
        # Use only actual importer inputs. Later verification PNGs, logs and snapshots do not invalidate the run.
        inputs = [p for p in stage.iterdir() if p.is_file() and (p.suffix.casefold() == '.glb' or
                  p.stem.casefold() in (stage.name.casefold(), 'materials', 'hits'))]
        inputs.extend(p for p in (stage / 'Textures').rglob('*.png'))
        newer = [p.relative_to(stage).as_posix() for p in inputs if p.stat().st_mtime > imported.timestamp() + 2.]
        if newer:
            evidence['issue'] = 'staged importer inputs are newer than the successful native import'
            evidence['newer_inputs'] = sorted(newer)
            return 'staged_inputs_changed', evidence
        pictures = (reports / 'NativeChecks').rglob('*.png')
        wanted = {f'{variant}-Cockpit.png'.casefold(), f'{variant}-Exterior.png'.casefold()}
        evidence['screenshots'] = sorted(p.relative_to(reports).as_posix() for p in pictures if p.name.casefold() in wanted)
        return 'native_canary_passed', evidence
    except (OSError, ValueError, StopIteration) as exc:
        evidence['issue'] = str(exc)
        return 'needs_receipt_review', evidence
