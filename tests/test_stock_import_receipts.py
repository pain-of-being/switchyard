from pathlib import Path
import os
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Scripts'))
from StockImportReceipts import native_receipts, receipt_files


class NativeEvidenceTests(unittest.TestCase):
    def test_current_pass_wrong_donor_and_stale_geometry(self):
        with tempfile.TemporaryDirectory() as temp:
            reports = Path(temp) / 'StockPort-1.4.343.0'
            folder = reports / 'NativeChecks'
            folder.mkdir(parents=True)
            geometry = reports / 'Piranha' / 'SK_Piranha.glb'
            geometry.parent.mkdir()
            geometry.touch()
            os.utime(geometry, (1, 1))
            source = folder / 'Import-Piranha.log'
            source.write_text('LogInit: Command Line: -script=Scripts/ImportStockChassis.py -StockChassis=Piranha '
                              '-StockReports="Saved/StockPort-1.4.343.0"\n'
                              '[2025.01.20-21.00.00:000][ 0]LogPython: PIR STOCK CHASSIS NATIVE IMPORT COMPLETE\n')
            fly = folder / 'Fly-PIR-1.log'
            fly.write_text('LogInit: Command Line: -PilotChassis=PIR-1 -RangeStockBatch -RangeStockCanary -userdir=test\n'
                           '[2025.01.20-21.01.00:000][ 0]LogTemp: Stock canary donor armor | PIR-1 | 8/8 regions\n'
                           '[2025.01.20-21.01.00:001][ 0]LogTemp: Stock deployment | PIR-1 | 15 guns fired | 18.99 tons\n'
                           '[2025.01.20-21.01.00:002][ 0]LogTemp: Stock chassis batch | PIR-1 | PASSED\n')
            reload = folder / 'Reload-PIR-1.log'
            reload.write_text('LogInit: Command Line: -PilotChassis=PIR-1 -RangeStockBatch -RangeStockCanaryReload -userdir=test\n'
                              '[2025.01.20-21.02.00:000][ 0]LogTemp: Stock canary reload PASSED | PIR-1\n')
            row = dict(donor=dict(variant='PIR-1'), chassis='piranha', stock_weapon_count=15,
                       geometry_from_selected_build='ready_for_native_import')
            logs = receipt_files(reports)
            self.assertEqual(native_receipts(row, reports, logs)[0], 'native_canary_passed')
            geometry.touch()
            self.assertEqual(native_receipts(row, reports, logs)[0], 'staged_inputs_changed')
            source.write_text(source.read_text().replace('1.4.343.0', '1.4.139.0'))
            state, evidence = native_receipts(row, reports, logs)
            self.assertEqual(state, 'needs_receipt_review')
            self.assertIn('different report directory', evidence['issue'])


if __name__ == '__main__':
    unittest.main()
