"""Cook a private Mac package, extract its ZIP, and verify native Timber Wolf assets.

Run only after the editor build and native Timber Wolf import complete. This is a
focused packaged-content check, not a release publisher or visual review.
"""
import argparse
from datetime import datetime
import os
from pathlib import Path
import subprocess


def run(command, log, cwd, timeout=None):
    print(f'Running {command[0]} -> {log}', flush=True)
    with log.open('w') as output:
        subprocess.run(command, cwd=cwd, stdout=output, stderr=subprocess.STDOUT,
                       check=True, timeout=timeout)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--verify-extracted', action='store_true',
                        help='Check an existing --output/Extracted package without rebuilding')
    args = parser.parse_args()
    if args.verify_extracted and args.output is None:
        parser.error('--verify-extracted requires --output')
    root = Path(__file__).resolve().parents[1]
    version = (root / '.ue-version').read_text().strip()
    engine = Path(os.environ.get('UE_ROOT', '/Users/Shared/Epic Games/UE_' + '.'.join(version.split('.')[:2])))
    output = args.output or root / 'Saved/NativeTimberWolfPackage' / datetime.now().strftime('%Y%m%d-%H%M%S')
    output = output.resolve()
    if not args.verify_extracted:
        output.mkdir(parents=True, exist_ok=False)
    print(f'Validation output: {output}', flush=True)
    if not args.verify_extracted:
        run([str(engine / 'Engine/Build/BatchFiles/RunUAT.sh'), 'BuildCookRun',
         '-WaitForUATMutex', '-ubtargs=-WaitMutex -NoUBA -MaxParallelActions=2',
         '-project=' + str(root / 'MechPrototype.uproject'), '-skipbuildeditor', '-nop4',
         '-platform=Mac', '-clientconfig=Development', '-build', '-cook',
         '-map=/Game/LocalPlaytests/CanyonNetwork2017', '-stage', '-pak', '-package',
         '-nodebuginfo', '-ddc=InstalledNoZenLocalFallback',
         '-stagingdirectory=' + str(output / 'Stage'), '-unattended', '-utf8output'],
            output / 'Package.log', root)
        stage = output / 'Stage/Mac'
        if not stage.is_dir():
            raise RuntimeError(f'Missing staged Mac package: {stage}')
    archive = output / 'NativeTimberWolfMac.zip'
    extracted = output / 'Extracted'
    if not args.verify_extracted:
        run(['/usr/bin/ditto', '-c', '-k', '--sequesterRsrc', '--keepParent', str(stage), str(archive)],
            output / 'Archive.log', root)
        run(['/usr/bin/ditto', '-x', '-k', str(archive), str(extracted)], output / 'Extract.log', root)
    candidates = list(extracted.rglob('MechPrototype.app/Contents/MacOS/MechPrototype'))
    if len(candidates) != 1:
        raise RuntimeError(f'Expected one extracted game executable, found {candidates}')
    executable = candidates[0]
    for label, flag in [('BodyAndWeapons', '-RangeNativeTimberWolf'),
                        ('OmniPods', '-RangeNativeTimberWolfPods'),
                        ('Hits', '-RangeNativeTimberWolfHits')]:
        log = output / (label + '.log')
        console = output / (label + 'Console.log')
        # Only fresh output may satisfy this run when rechecking an existing package.
        if log.exists():
            log.unlink()
        run([str(executable), '/Game/LocalPlaytests/CanyonNetwork2017', '-RangeSmoke', flag,
             '-SkipHangar', '-nullrhi', '-nosound', '-unattended',
             '-userdir=' + str(output / (label + 'Profile')), '-abslog=' + str(log)],
            console, executable.parent, timeout=240)
        # Some packaged Mac configurations emit stdout without opening -abslog.
        result_log = log if log.exists() else console
        text = result_log.read_text(errors='replace')
        if 'Range smoke PASSED' not in text or 'Range smoke FAILED' in text:
            raise RuntimeError(f'Extracted package check failed: {result_log}')
        for line in text.splitlines():
            if 'checks, ' in line or 'Range smoke PASSED' in line:
                print(line, flush=True)
    print(f'EXTRACTED MAC TIMBER WOLF CHECKS PASSED: {archive}', flush=True)


if __name__ == '__main__':
    main()
