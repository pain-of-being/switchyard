"""Regression coverage for the stock fitting data found in newer client archives."""
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from xml.etree import ElementTree as ET
from zipfile import ZipFile


SCRIPT = Path(__file__).resolve().parents[1] / 'Scripts/ExportStockChassisStats.py'
SPEC = spec_from_file_location('stock_chassis_stats', SCRIPT)
stats = module_from_spec(SPEC)
SPEC.loader.exec_module(stats)


class StockChassisImportTest(unittest.TestCase):
    def test_fixed_engine_and_selected_pod(self):
        with TemporaryDirectory() as directory:
            game = Path(directory) / 'Game'
            (game / 'mechs').mkdir(parents=True)
            mdf = ET.Element('MechDefinition')
            ET.SubElement(mdf, 'Mech', Variant='TEST-1', MaxTons='80', MinEngineRating='320', MaxEngineRating='320')
            tune = ET.SubElement(mdf, 'MovementTuningConfiguration', MaxMovementSpeed='1', ReverseSpeedMultiplier='1')
            for name in ('AccelLerp', 'DecelLerp', 'TurnLerp'):
                for speed in ('Low', 'Mid', 'High'):
                    tune.set(name + speed + 'Rate', '1')
            for name in ('MaxTorsoAngle', 'TorsoTurnSpeed', 'MaxArmRotation', 'ArmTurnSpeed'):
                for axis in ('Yaw', 'Pitch'):
                    tune.set(name + axis, '1')
            body = ET.SubElement(mdf, 'ComponentList')
            fit = ET.fromstring('<Loadout><Upgrades><Armor ItemID="2810"/></Upgrades><ComponentList/></Loadout>')
            for region in stats.REGIONS:
                ET.SubElement(body, 'Component', Name=region, Slots='12', HP='10')
                ET.SubElement(fit.find('ComponentList'), 'component', Name=region, Armor='20')
            center = body.find("./Component[@Name='centre_torso']")
            center.set('OmniPod', '700')
            ET.SubElement(center, 'Fixed', ItemID='320')
            body.find("./Component[@Name='head']").set('OmniPod', 'none')
            body.find("./Component[@Name='left_arm']").set('OmniPod', '701')
            arm_fit = fit.find("./ComponentList/component[@Name='left_arm']")
            arm_fit.set('OmniPod', '702')
            ET.SubElement(arm_fit, 'Weapon', ItemID='1014')
            with ZipFile(game / 'mechs/test.pak', 'w') as art:
                art.writestr('Objects/mechs/test/test-1.mdf', ET.tostring(mdf))
                art.writestr('Objects/mechs/test/test-omnipods.xml',
                             '<OmniPods><Set name="base"><component name="centre_torso"><Fixed ItemID="3001"/>'
                             '</component></Set><Set name="donor"><component name="left_arm">'
                             '<Hardpoint ID="02" Type="4"/></component></Set></OmniPods>')
                art.writestr('Objects/mechs/test/test-hardpoints.xml',
                             '<Hardpoints><Hardpoint id="02"><WeaponSlot/></Hardpoint></Hardpoints>')
            with ZipFile(game / 'GameData.pak', 'w') as data:
                data.writestr('Libs/MechLoadout/Test-1.xml', ET.tostring(fit))
                data.writestr('Libs/Items/Modules/Engines.xml',
                              '<Modules><Module id="320" name="Engine_XL_320"><EngineStats rating="320" slots="6" '
                              'sideSlots="3" heatsinks="12" weight="18"/></Module></Modules>')
                data.writestr('Libs/Items/OmniPods.xml',
                              '<OmniPods><OmniPod id="700" chassis="test" component="centre_torso" set="base"/>'
                              '<OmniPod id="702" chassis="test" component="left_arm" set="donor"/></OmniPods>')

            exported = stats.extract(game, 'Test', 'TEST-1')
            self.assertEqual(exported['engine'], 320)
            self.assertTrue(exported['engine_item']['fixed'])
            self.assertEqual(exported['engine_item']['side_slots'], 3)
            self.assertEqual(exported['max_jets'], 0)
            self.assertEqual(exported['sections']['centre_torso']['fixed'], [320, 3001])
            self.assertIsNone(exported['sections']['head']['omnipod'])
            self.assertEqual(exported['sections']['left_arm']['omnipod'], 702)
            self.assertEqual(exported['sections']['left_arm']['hardpoints'], [{'id': '02', 'type': 4, 'mounts': 1}])
            self.assertEqual(exported['weapons']['left_arm'], [(1014, 0)])


if __name__ == '__main__':
    unittest.main()
