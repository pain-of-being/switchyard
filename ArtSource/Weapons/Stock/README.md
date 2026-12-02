# Stock weapon import (2017 client)

`stock_weapons.py` turns archived client weapons into live definition data and standalone donor models. It reads
`Libs/Items/Weapons/Weapons.xml` and `Libs/Items/Modules/Ammo.xml`, holds them to the generated catalogue
(`Source/MechPrototype/WeaponCatalog2017.inl`, same Weapons.xml SHA-256), and converts the CGA each configured chassis mounts
for the weapon with the Victor port's readers (`../../Chassis/DragonSlayer`). Needs Python 3.11 with numpy and Pillow.

```
uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Weapons/Stock/stock_weapons.py "<client>/Game"
UnrealEditor-Cmd.exe <abs>/MechPrototype.uproject -run=pythonscript -script=<abs>/Scripts/ImportStockWeapons.py ^
    -EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities -unattended -nullrhi -nosound
```

| Item | Live definition | Donor model | Source |
|---|---|---|---|
| 1020 AutoCannon10 | `Armory::AutoCannon10`, live 16 | `SM_AutoCannon10` | CN9-A `cn9_right_arm_forearm_ac10_bh1` (the whole forearm, 6.2 m behind the muzzle) |
| 1028 LRM15 | `Armory::ISLRM15`, live 17 | `SM_LRM15`, `SM_LRM15_R` | TBT-5N `tbt_left_torso_missile15_mh1`, `tbt_right_torso_missile15_mh1`; CPLT-C1 arm housings cross-checked |

The Victor Dragon Slayer has four separate 2017 fittings for these items. The two AC/10 forearm meshes occupy slots 1 and 3, and the two LRM15 left-torso meshes occupy slots 4 and 7. The export writes `VictorStockWeaponSeats.inl` with their measured positions and orientations in the live skeleton. Each launcher has its own fifteen mouths.

Each of the seven reusable models has a separate complex-collision mesh made from its compiled CGA physical shapes. The native importer traces a ray that distinguishes the physical shape from the render surface. For a partial import, pass `-StockWeapons=SM_VTR_AC10_Bh1,SM_VTR_AC10_Bh2` (or another comma-separated list of exported mesh names).

Outputs: `Source/MechPrototype/WeaponImports2017.inl` (ammunition, full-ton module and rounds, the client's impulse, spread,
tracking, volley spacing, lifetime and mouth count; written only when every configured item is imported), and under
`Saved/StockWeapons/` the GLBs, `StockWeapons.json` (frames, sockets, provenance) and `Materials.json` with `Textures/`.

A model's frame is its first fire helper (+Y along the bore, +X right, +Z up) at the centre of all its mouths, so `Exit` is the
origin and the barrel runs along +X. A housing may hold more mouths than the salvo; each mouth keeps the client's order as
`Tube_00` (fire), `Tube_01` (fire2) ... Every vertex is on damage region 0 (second UV set `(0, 0.5)`) and the slot keeps the donor's
material name in its stock paint. The importer writes `/Game/LocalPlaytests/StockWeapons/` and checks bounds, triangle counts,
an orientation probe, every socket and the region UVs; the game loads these models from there (`FWeaponLook::ArchivedModel`),
taking the `_R` copy on right-side mounts.

The import refuses an item with no configured donor, a delivery the game does not model (anything but single-shell `bullet`
cannons and locking `javelin` racks), a missing WeaponStats attribute, a disagreement with the catalogue, an ammunition type
without exactly one full-ton module, a donor its hardpoint file does not offer for the weapon, a variant whose stock fit does
not carry it, or a housing with fewer mouths than the salvo.
