# Importing a stock MWO chassis

Reads the October 2017 client or Steam build 1.4.343.0 and writes private inputs to `Saved/StockPort/<Chassis>/` by default. Needs Python 3.11 with
numpy and Pillow; no Blender. The readers, axes, texture decoding and material records are the Dragon Slayer port's
(`../DragonSlayer/cryfile.py`, `gltfwrite.py`, `convert.py`), imported unchanged.

```
uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/StockPort/stockport.py Stalker "<client>/Game"
uv run --offline --python 3.11 --with numpy python ArtSource/Chassis/StockPort/verify.py Stalker
```

The original five registered ports are Stalker, Centurion, Catapult, Trebuchet and Locust. The newer source also supplies Piranha PIR-1 and Sunder SD1-O. The counts below describe the original five ports’ October 2017 collision geometry. The last column counts alternate guns or empty covers excluded from the factory fit.

| Chassis | Factory weapons | Body triangles | Triangles on fitted parts | Alternate triangles |
|---|---:|---:|---:|---:|
| Stalker STK-3F | 10 | 1,118 | 520 | 68 |
| Centurion CN9-A | 4 | 620 | 1,120 | 76 |
| Catapult CPLT-C1 | 6 | 666 | 962 | 108 |
| Trebuchet TBT-5N | 5 | 698 | 1,166 | 80 |
| Locust LCT-1E | 4 | 648 | 496 | 36 |

The Locust carries a medium and small laser on each arm. Each arm also has a third energy port. When standard lasers share the same housing in the original hardpoint XML, swapping sizes preserves its muzzle and shootable surface.

## Using the newer client

A roster scan reads the selected client’s mech definitions, loadouts and mounted geometry. The CSV lists which variants have a complete physical mount plan, which weapons Switchyard can fire, which bodies have a matching native import, and which have been flown. The full JSON includes the per-station donor evidence and blockers. In `Summary.json`, `sole_missing_weapon_with_complete_mounts` counts stock variants that could proceed to fitting if that one weapon were added. Weight, slots and ammunition still have to pass. The scan writes under `Saved/StockRoster-<build>/`. It can be rerun without modifying any playable assets.

```sh
game="/path/to/MWO-1.4.343.0-Mech-Reference/Game"
python3 Scripts/StageStockRoster.py "$game"
```

To prepare models for a later weapons pass, run the batch exporter with a complete mount plan and the donor file key. This exports the cockpit, exterior, fitted weapon geometry and hit surfaces while leaving the playable catalogue alone. The exporter checks the stored mech ID before reusing art.

```sh
uv run --offline --python 3.11 --with numpy --with pillow python Scripts/BatchStockChassis.py Saved/StockRoster-1.4.343.0/Roster.json "$game" --geometry-only --variants hbk-iic-c hbk-iicc
```

To export an individual factory variant with a finished mount plan, use its roster key and a unique alphanumeric Unreal asset name. For example:

```sh
reports=Saved/RosterBatch-1.4.343.0
roster=Saved/StockRoster-1.4.343.0/Roster.json
uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/StockPort/stockport.py BHBK4G "$game" --variant hbk-4g --roster "$roster" --output "$reports/BHBK4G"
uv run --offline --python 3.11 --with numpy python ArtSource/Chassis/StockPort/verify.py BHBK4G --reports "$reports"
```

The generated `Slots.json` describes occupied stations in donor hardpoint and weapon-slot order within each section. The source scan keeps both flamer types so it can resolve the original hardpoint order. The playable export omits their barrels, collision and firing stations. Every retained weapon keeps its donor group, firing point and physical slot. The exporter checks each barrel or tube mouth against the independently measured roster plan. The CDF supplies the skeleton, body archive and seated cockpit, including variants that reuse another chassis’s art. Set `STOCK_TEXTURE_CACHE` to share decoded maps between different output directories. `Scripts/BatchStockChassis.py` runs this export across eligible variants. Playing them also requires an accepted factory fit and the native meshes and hit data.

For a playable batch, generate the factory entries first and export the accepted variants. The queue takes one variant per chassis before additional variants of that chassis.

```sh
python3 Scripts/BuildRosterFits.py --roster "$roster" --reports "$reports" --game "$game"
uv run --offline --python 3.11 --with numpy --with pillow python Scripts/BatchStockChassis.py "$roster" "$game" --output "$reports" --approved-only
```

Build the Editor after generating the entries. From the project directory in Windows PowerShell, create a private import project and use Windows Python to run the batch. Reuse the same staging project to resume.

```powershell
$stage = & .\Scripts\New-StockRosterStage.ps1
python Scripts/StageNativeRoster.py all $stage Saved/RosterBatch-1.4.343.0
```

The native batch imports the donor assets, deploys each stock fit, fires its weapons, traces the eight body regions, then reopens its saved bay in a second game process. Successful bays go into the live `Content/LocalPlaytests/StockRoster` directory for the next playtest cook. Rerunning resumes completed entries. `FitApproved.json` lists fit exclusions, and `NativeChecks/Passed` records promoted variants. Existing factory indices are persistent across saved fits and duel connections.


To rebuild the three representative chassis in a separate directory:

```sh
reports=Saved/StockPort-1.4.343.0
for chassis in Locust Piranha Sunder; do
  uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/StockPort/stockport.py "$chassis" "$game" --output "$reports/$chassis"
  uv run --offline --python 3.11 --with numpy python ArtSource/Chassis/StockPort/verify.py "$chassis" --reports "$reports"
done
python3 Scripts/ExportStockFitProfiles.py "$game" --reports "$reports" --output "$reports/Fits" --chassis Piranha Sunder
```

Use the source build’s reports for both geometry and fitting. The Piranha maps six machine guns to each side torso. Its XLR rating is adjustable. The Sunder uses the source’s fixed rating and selected eight OmniPods, including the head launcher. Alternate Sunder pod sets need their own art and fitting definitions. The project supplies XLR survivability and two-slot external double sinks. Raw donor values remain available in the stock stats export.

Run `Scripts/Test-StockCanaries.ps1 -StagingProject <private-project.uproject> -Reports <absolute-report-folder>` on Windows. The private project needs the current Win64 Editor module and the Canyon and Control Course maps. Its destination chassis directories must be private. This command imports the three fits, checks seated sights, all factory mounts and posed hit regions, then restarts each pilot to check a removed weapon and an edited firing group. Inspect the cockpit and exterior images under `NativeChecks/`. Existing custom Timber Wolf, Victor and Atlas artwork stays outside this import.

## Maintaining manually registered chassis

The roster path above handles ordinary factory variants. For a custom port that needs hand-assigned slot numbers or additional optional mounts, start with an entry in `stockport.py`'s `CHASSIS` table. Match the variant's original weapon pieces to stable game slot numbers, list any optional weapons, and cross-check the stock counts by section. The exporter reads the firing tips and rack mouths from those selected pieces. Inspect the seated view, limb assignments and firing points on the new chassis before enabling its bay entry.

After exporting the chassis listed above, regenerate their profiles, stock groups, section ammunition, heat sinks and handling tables. The script checks the archived loadout against the measured firing stations.

```sh
python Scripts/ExportStockFitProfiles.py "<client>/Game"
```

Use `python Scripts/ExportStockChassisStats.py "<client>/Game" <Chassis> <Variant>` to inspect a candidate’s equipment and groups as JSON. Use the section assignments and group numbers alongside the exporter’s measured ports when defining its factory fit. Append the playable fit to `Armory::FactoryFits` to give it a stable network ID. Each physical station has a chassis-local persistent ID, damage region and section-local ordinal. Keep existing station IDs and region ordinals stable on reimport. Register its three private assets in `RangeStockPort::Ports` and include its content directory in the local cook.

## Outputs

| File | What |
|---|---|
| `SK_<Chassis>.glb` | the exterior in the stock fit, one rigid joint per vertex, plus the empty-mount covers and optional guns on their own joints |
| `SM_<Chassis>Cockpit.glb` | the stock cockpit shell, the MDF's cockpit prop and the bound joystick and throttle, in the feet-origin frame |
| `Materials.json`, `Textures/` | every material of both meshes in the stock paint (the body material's own skin colours), maps as PNG |
| `Hits.json` | the CHR body proxies and CGA fitted-part proxies as posed, labelled armor triangles |
| `<Chassis>.json` | frame, joints, eye, ports and tubes, fit, pieces, regions, hit summary and triangle counts |

The frame is the Dragon Slayer's: chassis centimetres, +X forward, +Y right, +Z up, origin between the feet; the GLBs are glTF Y-up
metres. Every joint has an identity rest rotation except `Root`.

## Joints

The rig includes `Root`, `Pelvis` (Bip01 Pelvis), `Torso` (the chassis MDF twist joint), `Cockpit` (COCKPIT),
`Side_L/R` and `Pod_L/R` (centre and top centre of the side torso piece), `UpperArm_L/R`, `Forearm_L/R`, `Thigh_L/R`,
`Shin_L/R` (Calf), `Hock_L/R` (on the ankle: the calf is one rigid link), `Foot_L/R`, and `Exhaust_L/R` (native jet bones when
present; the Stalker has none, so the centre of each rear torso plate, never skinned). Hips ride `Pelvis`, talons and toes `Foot_x`.

- `Port_Eye`, under `Cockpit`: the COCKPIT attachment plus its rotation-applied MDF `ViewOffset`. The Stalker’s offset is 8 cm aft.
- `Canopy` (under `Cockpit`) and `HullShell` (under `Torso`) are render-only: the head pieces and the main centre torso piece,
  the exterior around the eye. The runtime hides them in the pilot view. The hit model does not use them.
- `Port_N`: a gun's `fire` helper, or the centroid of a bank's mouths. `Port_N_Tube_00...` are its children in `fire`,
  `fire2` ... `fireN` order. `Port_N_Gun` carries the gun piece and `Port_N_Cover` the piece the client shows while the mount is
  empty (the hardpoint's `Default` blank or `NoWeaponAName` door, else the MDF blank the gun replaced). Both are siblings of
  `Port_N` under the section joint, so hiding either keeps the tip and tube sockets. Fire axes are in the report (local +Y forward).

Stalker mounts: left arm medium lasers 0 and 2 and LRM10 14; right arm 1, 3 and 15; left torso large laser 4 and SRM6 7; right
torso 6 and 8; the right-torso AMS (hardpoint 10, not stock) 11. 32 tube mouths in all.

## Hit model

For each installed part, the importer reads the CGA’s compiled physical triangles with their per-face material labels, or reconstructs the six faces of its oriented physics box. A cylindrical donor proxy uses 64 segments around its measured axis and radius. Each part follows its original joint. Only the installed fitting or the exposed empty cover can take a hit. The server records which parts were active alongside their pose for shot rewind. First-person canopy hiding affects drawing only. A new physical encoding stops the import for review.

The Catapult’s LRM15 housings have 20 actual tube mouths per arm. The mesh keeps all 20 and the stock weapon discharges 15 missiles.

Every body proxy face keeps the armor section of the body material's SurfaceType, except a generic 24-face stick (two parts of 14 and 10
faces whose labels cycle through the first six SurfaceTypes four faces each, a modelling package's default). On a limb bone that
stick takes the limb's section; the Stalker has nine (216 faces) and the Trebuchet has ten (240 faces). The Centurion and Catapult needed no such relabelling. Vertex positions remain as authored. The one inside
the Spine2 hull keeps its labels. Spine2 faces labelled left torso, right torso or head go to `Side_L`, `Side_R` and `Cockpit`.

## Importing

```
UnrealEditor-Cmd.exe <abs>/MechPrototype.uproject -run=pythonscript -script=<abs>/Scripts/ImportStockChassis.py -StockChassis=Stalker ^
    -EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities -unattended -nullrhi -nosound
```

Use `-StockReports=Saved/StockPort-1.4.343.0` to read the separately staged report directory. The command writes `/Game/LocalPlaytests/Stalker/` with `SK_Stalker`, `SM_StalkerCockpit`, `DA_StalkerHits`, `Materials/M_STK_*` and
`Textures/`, and checks that the D3D11 cockpit keeps the client's full triangle count. Pass `-StockHitsOnly` on a reimport to update the hit model without rebuilding the artwork. The generated inputs and imported content stay in the local checkout.

The [stock weapon importer](../../Weapons/Stock/README.md) produces reusable AC/10 and LRM15 meshes. Stock chassis retain their own fitted parts and firing points.
