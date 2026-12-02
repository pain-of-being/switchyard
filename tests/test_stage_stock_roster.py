import json
import sys
from xml.etree import ElementTree as ET
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Scripts'))
from StageStockRoster import Member, classify, link_alternate_loadouts, missing_materials, pair_members, staging_directory


from StockMountPlan import select_slots


class RosterStagingTests(unittest.TestCase):
    def test_case_and_ambiguous_and_orphan_members(self):
        defs = [Member('a.pak', 'Objects/A/AS7-D(F).mdf', 1), Member('a.pak', 'A/one.mdf', 2),
                Member('b.pak', 'B/ONE.mdf', 3), Member('b.pak', 'B/local-only.mdf', 4)]
        stocks = [Member('GameData.pak', 'Libs/MechLoadout/as7-d(f).xml', 5),
                  Member('GameData.pak', 'Libs/MechLoadout/one.xml', 6),
                  Member('GameData.pak', 'Libs/MechLoadout/tutorial.xml', 7)]
        rows = {key: (ds, ls, reason) for key, ds, ls, reason in pair_members(defs, stocks)}
        self.assertEqual(rows['as7-d(f)'], ([defs[0]], [stocks[0]], None))
        self.assertEqual(rows['one'], (defs[1:3], stocks[1:2], 'ambiguous MDF/loadout match'))
        self.assertEqual(rows['tutorial'][2], 'no matching MDF')
        self.assertEqual(rows['local-only'][2], 'no matching stock loadout')

    def test_overflow_identifies_work_without_rejecting_source(self):
        row = dict(key='pir-1', chassis='piranha', weapon_counts={'left_torso': 6},
                   donor={'weapons': {'left_torso': [(1209, 1)] * 6}})
        classify(row, Path('.'), {}, {1209}, {1209: 'ClanMachineGun'})
        self.assertTrue(row['exceeds_legacy_layout'])
        self.assertEqual(row['missing_runtime_weapon_ids'], [])
        self.assertEqual(row['status'], 'needs_factory_fit')
        classify(row, Path('.'), {}, set(), {1209: 'ClanMachineGun'})
        self.assertEqual(row['status'], 'needs_firing_support')
        self.assertIn('ClanMachineGun (1209)', ' '.join(row['notes']))

    def test_alternate_loadout_uses_only_a_unique_source_id(self):
        base = dict(key='as7-s', status='needs_factory_fit', source_mech_id='216', chassis='atlas', definitions=['AS7-S.mdf'])
        other = dict(key='alternate', status='unpaired_source', source_mech_id='216', definitions=[], loadouts=['Veteran.xml'], notes=[])
        link_alternate_loadouts([base, other])
        self.assertEqual((other['status'], other['base_variant'], other['definitions']), ('alternate_loadout', 'as7-s', []))
        other.update(status='unpaired_source', notes=[])
        link_alternate_loadouts([base, dict(base, key='different'), other])
        self.assertEqual(other['status'], 'unpaired_source')
        self.assertIn('ambiguous', other['notes'][0])

    def test_ordered_aliases_and_explicit_hardpoint(self):
        points = [dict(id='01', type=1), dict(id='02', type=1)]
        slot = ET.fromstring('<WeaponSlot><Attachment search="specific" AName="first"/>'
                             '<Attachment search="general" AName="second"/></WeaponSlot>')
        catalog = {1001: (1, {'specific', 'general'})}
        guns = [ET.fromstring('<Weapon ItemID="1001" HardpointID="2"/>'), ET.fromstring('<Weapon ItemID="1001"/>')]
        a, b = select_slots(points, guns, catalog, {'01': [slot], '02': [slot]})
        self.assertEqual((a['hardpoint'], a['slot'], a['attachment']), ('02', 1, 'first'))
        self.assertEqual(b['hardpoint'], '01')
        guns[0].set('HardpointID', '4')
        self.assertIn('no remaining slot', next(select_slots(points, guns, catalog, {'01': [slot], '02': [slot]}))['issue'])
        slot.append(ET.fromstring('<Attachment search="specific" AName="alternate"/>'))
        self.assertIn('multiple attachments', next(select_slots(points, guns[1:], catalog, {'01': [slot], '02': [slot]}))['issue'])

    def test_material_check_flags_referenced_images_and_allows_dynamic_monitor(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            cockpit = dict(used=dict(maps=dict(Diffuse=dict(client_path='cross_chassis.dds', file=None))),
                           monitor=dict(maps=dict(Diffuse=dict(client_path='SquareMonitor.ui', file=None))),
                           unused=dict(maps=dict(Bumpmap=dict(client_path='unused.dds', file=None))))
            data = dict(skins=dict(stock=dict(slots={})), exterior_slot_order=[], cockpit=dict(slots=cockpit),
                        cockpit_slot_order=['used', 'monitor'])
            (folder / 'Materials.json').write_text(json.dumps(data))
            self.assertEqual(missing_materials(folder), ['used/Diffuse: cross_chassis.dds'])

    def test_output_cannot_escape_saved_through_version_or_symlink(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaises(ValueError):
                staging_directory(root, '../../Content')
            saved = root / 'Saved'
            saved.mkdir()
            content = root / 'Content'
            content.mkdir()
            (saved / 'StockRoster-1.2').symlink_to(content, target_is_directory=True)
            with self.assertRaises(ValueError):
                staging_directory(root, '1.2')
            self.assertFalse(list(content.iterdir()))


if __name__ == '__main__':
    unittest.main()
