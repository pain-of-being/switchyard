# Switchyard

Switchyard is a private Unreal Engine 5 mech-combat game for Windows. Fit a Timber Wolf or Victor Dragon Slayer, or fly an imported stock variant from the light, medium, heavy and assault classes. **Select Mech → My Bays** lists the variants installed in your build. Practice offline on October 2017 Canyon Network or an installed Forest Colony, and fly against another pilot on the shared AWS Canyon host. A scheduled four-pilot configuration supports two teams of two. The 2017 maps and several optional content packs are imported locally from a preserved game installation. [Windows playtest](Playtest.txt) · [Canyon multiplayer](docs/canyon-duel.md)

![A natural rock bridge spans the western end of Canyon Network above the canyon floor.](assets/previews/canyon-western-bridge.jpg)

For the current build's playable roster, online capabilities and limits, see the development stocktake. The master TODO tracks the gaps for a finished private PvP game and the extra work for a public team release. [Development status](docs/development-status.md) · [Master TODO](MASTER_TODO.MD.txt)

## Team resources

- [Build and run the Windows playtest](#run-on-windows)
- [Stage the MWO roster and port a stock chassis](ArtSource/Chassis/StockPort/README.md)
- [Live Timber Wolf cockpit and handling comparison](docs/timber-wolf-parity.md)
- [Linux team handoff](docs/Mech-Combat-Linux-Team-Handoff-2026-11-18.txt)
- [Cook setup for Windows and WSL](tools/cook/README.md)
- [Timber Wolf concept image, modeling brief and generation prompt](assets/README.md)

## Run on Windows

Clone with Git LFS enabled and run `git lfs pull` to materialize the Unreal assets and Blender sources. The project pins Unreal Engine 5.8.4 in [.ue-version](.ue-version). This laptop is the initial Win64 build worker. Use the Epic Games Launcher installation, Visual Studio 2022 Build Tools 17.14 with the x64 MSVC v143 toolset, the .NET Framework 4.8 SDK, and Windows SDK 10.0.26100.0. Set `UE_ROOT` if the engine is outside the default Epic Games folder. [Epic's release announcement](https://forums.unrealengine.com/t/5-8-4-hotfix-released/2842775)

From PowerShell in the repository, run the commands below. `Test` uses the Windows compiler and runs independently of the engine. `Play` builds the editor target and opens the hangar. Import the October 2017 map as described below, then choose **Testing Grounds** to enter it. To edit the project, open `MechPrototype.uproject` after building.

```powershell
.\Scripts\Windows.ps1 Test
.\Scripts\Windows.ps1 Play
```

### Redwater Canyon

Run `.\Scripts\PlayRedwater.ps1` to open Redwater Canyon with the standard range targets. The map uses a 14.38 m standing collision hull and a 12.29 m pilot eye. Its starter Timber Wolf has bare shoulders. A saved MechLab fit takes precedence over that starter equipment. [Redwater terrain generator](ArtSource/SiltbreakCanyon/siltbreak_canyon.py)

## Play October 2017 Canyon Network locally

Run `.\Launch-Playtest.cmd -Cockpit` from PowerShell to enter the original Testing Grounds spawn directly. To try a team insertion, run `.\Launch-Playtest.cmd -Cockpit -Drop Scouting_B_Alpha_3`. The local level uses the October 19, 2017 client data.

The Windows playtest seats the Timber Wolf pilot inside its October 2017 cockpit. The right stick follows mouse aim and returns to center when the mouse stops. The left throttle follows the commanded drive setting, including reverse. Hold Left Ctrl and look down toward either side to see the controls. The four physical monitors are dark and the combat HUD is active. For Unreal Editor, extract the release’s optional editor-content ZIP into the project root, or rebuild the cabin from your preserved client. [Cockpit importer](ArtSource/Chassis/TimberWolfCockpit/README.md)

![View from the Timber Wolf cockpit, with the targeting reticle over the canyon and the map between the pilot’s instruments.](assets/previews/timberwolf-pilot-seat.jpg)

To rebuild the level, run the following from the project directory with Python 3.11+, NumPy, SciPy, Pillow, and `UE_ROOT` set to the engine installation. Set `$Game2017` to the preserved client's `Game` directory. The converter writes its intermediates under `Saved/ClassicCanyon2017`. Unreal bakes the playable level and its materials under `Content/LocalPlaytests`.

```powershell
python .\ArtSource\Canyon\retail_terrain.py $Game2017 --classic-2017
python .\ArtSource\Canyon\classic_ground_maps.py $Game2017
python .\ArtSource\Canyon\classic_scenery_surfaces.py $Game2017
python .\ArtSource\Canyon\retail_water_maps.py --client $Game2017
.\Scripts\Windows.ps1 Build
& "$env:UE_ROOT\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$PWD\MechPrototype.uproject" /Engine/Maps/Entry -run=pythonscript "-script=$PWD\Scripts\ImportRetailCanyon.py" -Canyon2017 -d3d11 -AllowCommandletRendering -RenderOffScreen -unattended -nosound
```

The terrain shader uses four Poly Haven scans at their photographed scale. Pebbles follow the wash, cracked mud follows the dry bed, and the slopes show eroded sandstone beds. The original geographic color map ties them together. **Settings → Graphics → Shading & materials** controls how much relief appears and how far it carries. The boulders and western arch use the original scenery textures for relief and reflected light. [Scan sources](ArtSource/Range/Sources.json) · [Poly Haven asset license](https://polyhaven.com/license)

The sun follows the October map's 07:15 morning bearing. The full DX12/SM6 build adds software Lumen lighting and reflections and uses virtual shadow maps. The river, lake and oil retain their own ripple patterns. Each uses its captured sky reflection when Lumen reflections are off. Water depth and distance to the bank come from the original terrain and water triangles. [Environment converter](ArtSource/Canyon/retail_environment.py) · [Water materials](Scripts/ImportRetailWater.py)

## Benchmark Canyon

In the hangar or pause menu, open **Settings → Graphics → Run Benchmark** to measure Canyon with your selected graphics, resolution, VSync and frame limit. Choose **Keep** if you changed the display mode or size. The benchmark uses the active renderer. A renderer selected for the next launch takes effect after restarting the game. A live FPS counter is visible in the cockpit and throughout the flythrough. After the six views, Graphics shows each area's average FPS and the overall result. **Open Report Folder** opens the folder containing `Summary.csv` and `Settings.txt`, which records the settings used for that run. Escape returns to Graphics early and keeps the last completed result in the panel.

For the scripted run, double-click `Scripts\Benchmark-Canyon.cmd` in the project or in the extracted Windows build. In the checkout the benchmark uses the current playtest. The game runs at native desktop resolution with Cinematic graphics, VSync off and an uncapped frame rate, using a separate profile. The route visits Western Bridge, Kappa Lake, Riverbank, Dry Wash, Oil Pit and Theta Overlook. Each view warms up for five seconds before ten seconds of measurement. Allow about 90 seconds plus loading. Escape cancels the run.

When the game closes, the launcher displays the average FPS for each pass and for the whole route. Each completed run has its own folder under `Saved\CanyonBenchmarks`. `Summary.csv` contains frame counts, elapsed seconds and average FPS. `CanyonBenchmark.log` records the GPU, renderer and viewport. The launcher prints the location, including when it uses local app data for a read-only installation.

## Make a playtest ZIP

Double-click `Launch-Playtest.cmd`, the only launcher in the project root, to open the full Canyon game in the hangar. Choose **Home → Testing Grounds** to practice offline as a guest. To fight online, sign in under **Pilot Account**, equip a mech and press **Join Playtest**. [Online duel](docs/canyon-duel.md)
The launcher opens the newest complete published Win64 playtest by its build date. Old shortcuts passed to it lead to the same current build. A package still being copied or tested becomes available after publication.
Options include `-Cockpit`, `-Drop <insertion>`, `-ClassicLaserMix` and `-ArgumentLine "<game arguments>"`. A normal launch uses the graphics settings you last saved under **Settings → Apply**.
When this machine's firewall helper is installed, the launcher waits for the build's
exceptions before opening the game. This prevents a newly copied build from starting
before its firewall rules are ready.

```powershell
.\Scripts\Windows.ps1 Package
```

Packaging runs the portable suite, cooks a Win64 Development build with prerequisites, extracts the ZIP and runs the cockpit tests on that copy. The tests cover driving, torso and arm aim, the editable group matrix, single-muzzle obstruction, target locking, missile arrival, reactor controls, sensors, equipment, pause and observer input. The packaged default is checked at its original spawn, eight targets, 128 team insertions and bridge underpass. A separate measurement course exercises fixed firing distances, uphill travel and jet landings. The ZIP, extracted game, smoke log, cockpit screenshots and exterior, jump and landing captures share a timestamped directory under `Artifacts`. The cockpit build ID matches the manifest. On the shipped terrain, both chassis also run ledge and falling checks, calibrated weapon shots, an armor scan through partial cover, and a MechLab apply-and-reload test.

One extracted `Windows` folder supports both Testing Grounds and online Canyon play. The launcher opens that extracted copy and the ZIP is for sharing or reinstalling the same build. Keep the extracted build you play and any local `Saved` data you want to carry forward. An older build can be useful for rollback or for joining a host that still runs that version. Git ignores `Artifacts`.

Run `MechPrototype.exe -RangeImpactDemo` from an extracted build to watch nine seconds of live fire from beside the target. The sequence closes after checking the laser stroke, ballistic impacts, missile explosions and cockpit destruction. For a development capture of individual hit marks, add `-SkipHangar -ExecCmds="r.AntiAliasingMethod 0,r.MotionBlurQuality 0,sy.AuditImpactAttachment"` and `-RangeShots="C:\Captures\Impact"` to a Canyon launch with a disposable pilot profile. It compares the same rendered forearm, fitted gun and terrain with each mark visible and hidden.

## Develop on Linux

Run `./Scripts/Linux.sh test` with a C++17 compiler. For an engine build, use a Linux-native checkout, install the pinned Linux editor and matching v26 clang 20.1.8 toolchain, then set `UE_ROOT` and run `./Scripts/Linux.sh build` or `./Scripts/Linux.sh play`. [Epic's Linux development requirements](https://dev.epicgames.com/documentation/en-us/unreal-engine/linux-development-requirements-for-unreal-engine?application_version=5.8)

## Develop on Mac

Macs render through Metal. Unreal uses Metal SM6, with the DX12 build's Lumen, virtual shadow and Nanite settings, only where the OS and GPU support it. Otherwise it falls back to SM5, which keeps the D3D11-style lighting described in `DefaultEngine.ini`. On an M3 with macOS 14.6.1, Unreal 5.8.4 falls back to SM5. The renderer code adds Metal only under `PLATFORM_MAC`, so Windows and Linux builds are unchanged. The editor build and a `-game` launch of Redwater Canyon have been tested on that machine. A packaged Mac build has not.

Run `./Scripts/Mac.sh test` with Xcode's command line tools. For an engine build, install Xcode, Git LFS (`git lfs install && git lfs pull`) and the pinned Unreal version from the Epic Games Launcher. `UE_ROOT` defaults to `/Users/Shared/Epic Games/UE_<major.minor>`. Then run `./Scripts/Mac.sh build` or `./Scripts/Mac.sh play`. Without an imported October 2017 Canyon Network, `play` opens Redwater Canyon. The first launch compiles every material's Metal shaders and can take a long time. The in-game renderer picker and the Windows playtest launchers do not apply on Mac.

Fresh Mac profiles start at 1440×932 in a window (half the development Mac’s native 2880×1864 in each dimension), with Medium graphics, High textures, 100% render scale and a 60 FPS limit. These defaults are in `Config/Mac/MacGameUserSettings.ini`; existing saved settings take precedence. Settings → Apply saves subsequent changes. Borderless mode uses the desktop resolution, which can be much more expensive on a Retina display. `play` still uses the editor executable in game mode; it is not a cooked Mac package. Use the Canyon benchmark to measure performance on the current machine.

## Chassis and range

![A teal Timber Wolf on the sandy test range, with twin missile pods above the cockpit and a second mech beneath the bridge.](assets/previews/timberwolf-range.jpg)

The Timber Wolf's chassis dimensions, pilot eye and joint pivots are calibrated against the native reference. Units are centimetres, with +X forward, +Y right and +Z up. The origin is on the ground between the legs. Hull, cockpit and arms rotate about the same vertical pivot. The movement capsule blocks obstacles. Weapon hits use the nearest visible triangle of the posed chassis or intervening world cover. Each chassis triangle identifies the body section receiving the hit. [Chassis definition](Source/MechPrototype/ChassisModel.h)

### Classic Timber Wolf handling

The 75-ton Timber Wolf uses the XLR 375 and two lower-arm actuators. Every fit gets the same pre-May-2017 doubled Basic and Elite efficiencies. Pod selection determines hardpoints. [Variant data](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/mechs.json) · [Stock loadout](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/loadouts.json) · [OmniPod data](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/omnipods.json)

| Handling parameter | Fully trained value used in the range |
| --- | --- |
| Forward and reverse top speed | 87.075 and 57.992 km/h |
| Leg turn at rest, at 66.6% speed, and at full speed | 103.13, 72.19, and 55.00°/s |
| Torso travel and slew | ±99.75° yaw at 103.95°/s, ±31.5° pitch at 76.79°/s |
| Free arm travel relative to torso | ±25° yaw, ±30° pitch at 200.81°/s on each axis |
| Cockpit freelook | ±60° yaw, ±40° pitch |

Arm yaw uses the number of lower-arm actuators installed across the chassis. The range chassis has one in each arm, giving it the full 25° on either side of the torso. Mouse travel is limited to the amount each actuator can turn in the frame. When the mouse stops, the torso catches up to the reachable arm bearing. [Piranha’s explanation of Clan arm travel](https://mwomercs.com/news/2014/12/1020-patch-notes-36-dec-9th-2014) · [Prime arm pods](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/omnipods.json)

The factory engine and chassis give 81.0 km/h. Elite Speed Tweak adds 7.5% once. The eight Basic bonuses double on completing Elite. Kinetic Burst and Hard Brake each add 15% of the base rate. At the middle of the response curve that gives 33.649 km/h/s acceleration and 36.417 km/h/s braking. The drive samples the curves in steps of at most 1/240 second and brakes through zero when reversing direction. [Classic rules and sources](docs/timber-wolf-parity.md#classic-basic-and-elite-performance) · [Drive implementation](Source/MechPrototype/TimberWolfDrive.h)

Both chassis can step onto a ledge up to 2.5 m high if the hull and head have clearance. The range uses the October 2017 world gravity of 36.3 m/s². In the prototype a 30 m drop takes about 1.30 s, and landing preserves armor and structure. [Movement implementation](Source/MechPrototype/RangeJumpJets.cpp)

W and S command full forward and reverse while held. The number pad selects a cruising throttle and the decimal key reverses it. In the range, Num5 settles at 47.7 km/h forward and 34.9 km/h in reverse. The green mark on the speed tape moves when the pilot changes the command. The cyan pointer and speed flag follow the chassis as it accelerates or brakes. [Live comparison](docs/timber-wolf-parity.md)

A and D steer the legs, C centers the torso, and F brings the legs under the current torso bearing. The compass and center minimap show the leg and torso headings independently. Either Shift key temporarily switches arm lock, G toggles it, and Left Ctrl lets the pilot look around while keeping the weapon on its bearing. Z or middle mouse cycles 1×, 1.5×, and 2× cockpit magnification. The inner square follows the free arms. The six group indicators stay on the torso sight and show readiness and recharge. A damaging hit on a hostile briefly turns both sights red. Locking the arms brings both sights together. Small locked mouse inputs move the torso immediately, up to its actuator speed. Free arms can still lead the torso. Mouse sensitivity scales with magnification. Set `bThrottleDecay=False` for a latching W/S throttle or `bArmLocked=False` to start with free arms. [Pilot settings](Config/DefaultGame.ini)

### Cockpit instruments

The cockpit view leans slightly into a turn and settles back when the mech stops turning. Weapon aim follows the torso and arm sights.

The lower-left schematics show the pilot's front and rear armor. Press **R** to select a detected enemy. Your personal sensors cover 60° on either side of the unzoomed sight. With your aim steady, repeated presses step to the next available contact and wrap, so a lone contact stays selected. A wingman can report a contact outside your cone. A selected enemy that leaves your sensors stays tracked for five seconds, with its bracket, scan and readout, as timed in live MWO for a pilot with trained target decay. Then the target is lost and **R** acquires it again. Brackets appear immediately, including on a visible cockpit, arm or shoulder rack above cover. Hold **Q** for detected enemy IDs and friendly pilot, chassis, range and health. An identified contact keeps its paper doll while moving between range bands in sight. Stock sensors reach 800 m. The detailed armor and weapon panel slides into view after 2 seconds below 300 m, 4.5 seconds from 300 m to under 500 m, or 7 seconds from 500 m onward. Distances are horizontal. Each contact keeps its own elapsed scan time, which drains once the target is lost. The projected rim is the surviving armor on that facing. The interior is the remaining structure, shared by the front and rear torso. A depleted layer disappears immediately. Damaged layers pulse red and settle to their remaining-health color. An unmodified centered missile seeker fills in one second. Its rings rotate around the arm sight, and crossing 25° drops the lock. **F8** shows the target's remaining and starting armor and structure for all eight sections. In the range and in Canyon Duel, the center minimap tracks the canyon survey, detected contacts and both chassis headings. Adjacent gauges show speed, throttle, jump fuel and heat. Red arcs point toward incoming fire that dealt damage. The cabin plays a muffled hit, and heavier weapon impacts can jolt the view. The top clock shows time on the range, with target disables in blue and incoming hits in red. **F9** shows the build ID. [In-game cockpit](assets/previews/timberwolf-cockpit.jpg) · [PGI’s 2017 scan-time changes](https://mwomercs.com/game/patch-notes/1821)

The reference is MWO client 1.4.139.0 from the October 19, 2017 Canyon depot. The scan bands and base sensor reach come from the client. The damage colors, visibility and entrance animations come from `ClanHUD.gfx` and `CLAN_HUDComponents.gfx` in `GameData.pak`. The local cockpit can play both targeting callouts and all three missile cues from the original FMOD dialogue and cockpit banks. Run `python ArtSource/Audio/targeting_audio.py <Game/Sounds.pak>` and run the editor art import with `-ClassicTargetAudioOnly` to prepare them. The shared build includes synthesized callouts and tones. [October targeting changes](https://mwomercs.com/news/2017/10/1910-patch-notes-14137-18oct2017)


### Stock armor and internal structure

The factory Timber Wolf reference has **460 armor and 237 internal structure**. The pilot's armor allocation depends on the selected fit. Weapon hits resolve against section armor and structure without equipment critical rolls or ammunition explosions. Terrain collisions and landings preserve both pools. The armor allocation comes from the factory Timber Wolf fit in MWO client 1.4.343.0. [Stock allocation](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/loadouts.json) · [OmniPod bonuses](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/omnipods.json) · [TBR-Prime in MechDB](https://mwo.nav-alpha.com/mechlab/tbr-prime)

| Body section | Front or single armor pool | Rear armor | Internal structure |
| --- | ---: | ---: | ---: |
| Head | 18 | — | 15 |
| Center torso | 72 | 18 | 46 |
| Side torso, each | 50 | 14 | 32 |
| Arm, each | 48 | — | 24 |
| Leg, each | 64 | — | 32 |

A hit uses the plate it strikes. Excess damage reaches that section's structure even when the opposite plate is intact. An 18-point hit to a fresh rear side torso consumes its 14 rear armor and 4 structure, leaving 50 front armor and 28 structure.

At zero structure a section goes offline. Losing a side torso takes its arm and mounted weapons with it. Losing the head, center torso, both legs or both side torsos disables the Timber Wolf. When a shot destroys an arm or leg, 40% of its excess reaches the same-side torso on that shot. A destroyed side torso passes 40% inward to the center torso. Later hits use the same rule at each missing section and preserve the original facing. For example, a 15-point front hit on an arm with one point of structure left takes the arm and sends 5.6 points to the front side torso. [MechDB damage mechanics](https://mwo.nav-alpha.com/wiki/taking-damage)

Kin3ticX's 2016 MWO guide reports that a hit to a destroyed limb transferred 40% to its side torso, or 20% of the original hit to the center torso if both sections were already gone. Switchyard's two successive transfers deliver 16%. Applying the same factor to excess from the destroying shot is also a Switchyard rule. [Period MWO damage-transfer guide](https://www.scribd.com/document/352742149/MWO-Guide-Last-Updated-1-12-16)

### Mech Lab

Every pilot receives one free bay per installed variant. Imported stock variants arrive armed with their donor loadout. In **Select Mech → My Bays**, search by designation (for example, **JR7-D**), choose the bay and open **Loadout** to change it. After changing weapons, choose **Apply & rearm** and check **Weapon Groups** before entering **Testing Grounds**. **Stock Catalog** previews the starting fit of each installed chassis. **Add Stock Copy** creates a separate bay for it. Existing pilots keep their saved fits and receive newly installed chassis.

**Select Mech → My Bays** groups your copies by chassis. Search by weapon, bay number or custom name. Click a bay to inspect its 3D model, installed weapons and fitted mass. **Rename Bay** names that copy, and **Open Loadout** edits it. An **Unsaved edits** marker identifies a working draft.

Open **Pilot Account** in the hangar to register with an email, password and callsign. Enter the emailed code, then sign in. The pilot's bays and active selection follow the account between PCs. Graphics, controls and guest bays stay local. You can also enter the range as a guest. [Account service](tools/pilot-accounts/README.md)

Guest bay names stay with the local pilot. Signed-in names stay on this PC when the pilot service lacks name syncing. The next sign-in to an updated service imports them into the account.

On **Home**, choose **Location → Forest Colony (2017) → Testing Grounds** to deploy into the forest. Canyon Network (2017) is the starting location. The dropdown lists cooked training worlds directly under a project or plugin's `Content/Switchyard/Maps` and locally imported worlds in `Content/LocalPlaytests`. For a fresh checkout, follow the [Forest Colony import instructions](ArtSource/Maps/ForestColony.md). To bring in your own static GLB terrain and props, use the [authored map importer](ArtSource/Maps/AuthoredMaps.md). In the training grounds, **Esc → MechLab** opens the fitting screens from pause. **L** opens **Loadout** directly.

Drag across the mech to orbit the 3D hangar. Home and the mech bays show the selected chassis and its installed fit. Loadout previews changes as you fit or remove equipment. The training session stays paused while you inspect the mech.

Select a hardpoint and choose **Compare** beside a warehouse weapon to see damage per shot, heat, recycle, range and the resulting chassis weight. A launcher's shot damage assumes its entire salvo connects. The equipment portraits show the fitted models, including the Timber Wolf’s distinct ER large and ER medium emitters and its left- and right-side missile racks. **Fit to draft** tries the swap, and **Apply & rearm** saves it.

Choose a weapon in the warehouse to highlight its compatible mounts across the mech. Select a highlighted mount to see the outgoing and incoming weapon, projected mass and any tonnage or critical-slot excess. You can also start by selecting a mount. **Install** or **Replace** stages the change. **Cancel** inside this preview keeps your existing draft.

Select a fitted gun and choose **Move / swap**, or drag it to another mount. The swap preview shows where both weapons will end up. Dropping onto an empty compatible mount fits the weapon immediately. On the **Ammo** tab, drag a bin onto an arm, torso or leg. Drag fitted bins between sections to move them. Drop a fitted weapon or bin back into the warehouse to remove it. **Apply & rearm** saves and deploys the selected bay's fit. **Cancel** discards the draft. **Restore starter fit** puts the bay's starting configuration back in the draft. In ordinary play this clears its weapons.

The Victor has three energy hardpoints, two ballistic hardpoints, two missile hardpoints and one AMS hardpoint. Its warehouse offers the Inner Sphere PPC, medium pulse laser, Gauss rifle, standard AC/5, SRM 6 and automatic AMS. The local large pulse pack also enables the IS large pulse laser. Either right-arm ballistic station accepts the AC/5. Its full-ton bin holds 30 rounds. Gauss bins hold 12 rounds and SRM bins hold 150 missiles. On the Timber Wolf, the **OmniPods** tab lets you replace a section's hardpoint layout.

Inner Sphere chassis use XLR, which has XL mass and takes zero side-torso critical slots. The Victor accepts ratings from 160 to 400. Clan chassis use Standard or Clan XL engines. Clan XL takes two critical slots per side torso. The Timber Wolf carries a fixed Clan XL 375, Clan Endo Steel structure and Clan Ferro-Fibrous armor. An XLR or Clan XL loses speed and engine cooling with a side torso, and losing both side torsos destroys the mech. Universal XLR saves retain their rating and use Clan XL on configurable Clan chassis or the factory engine type on fixed Clan chassis. Each section has adjustable armor, with separate front and rear sliders on the torsos. The bay keeps a saved design for editing if it exceeds the current fitting limits and deploys the chassis's starter configuration until a legal fit is applied.

The Inner Sphere **Chassis** tab carries Standard, Light Ferro-Fibrous and full Ferro-Fibrous armor. Light Ferro is the default in a new bay when the fit has room. Standard armor frees those slots at the cost of more weight for the same protection. Each chassis starts with its 2017 structure and cooling. The tab lets you fit Endo Steel, switch between single and double sinks, and change the sink count. Each external double sink takes two slots, each external single takes one, and engine-mounted sinks use no external slots. The MechLab places the sinks and accounts for the upgrade slots automatically. [2017 armor costs](https://mwomercs.com/news/2017/07/1859-patch-notes-14126-18jul2017) · [Fitting rules](Source/MechPrototype/MechLoadout.h)

New catalog entries use the same editor. Define the chassis's hardpoints or OmniPods, technology, ammo, armor and fixed equipment in its `FFitProfile`, then register its factory fit and exterior model in the inventory catalog. The warehouse, bay saves and factory reset use that definition. [Chassis fitting definitions](Source/MechPrototype/MechLoadout.h) · [Mech bay catalog](Source/MechPrototype/RangeMechInventory.cpp)

Choose **Resume Game** to continue or **Quit Match** to return to the hangar. Open **Settings** from the hangar or the cockpit pause menu. **Controls** lets you change bindings, add alternates, apply them immediately or restore defaults. **Audio** lets you preview the selected track and apply it during play. New profiles start with **Donald Trump** when the pack is installed. Choose **Standard** or **Donald Trump** and select **Apply** to remember that choice across launches. The Donald Trump track uses recorded voice clips for weapons, engines, footsteps and canyon ambience. Each ER laser shuffles four vocal takes. A fitted Victor AC/5 says “China” on every shot and stretches it out on the last round. **Display & View** controls window mode, resolution, frame limit, VSync, cockpit vertical field of view (40–100°, default 60°), and menu scale (100%, 115% or 130%). Borderless follows the desktop. **Graphics** offers five Unreal quality presets, individual quality settings and independent render scale. On Windows, **Renderer (next launch)** lists the supported DirectX 11, DirectX 12 and Vulkan options. Apply the setting and restart the game to use it. Choose **Apply** to save. A display mode or resolution change gives you 15 seconds to choose **Keep** before the previous display returns.

Fresh Windows profiles use DirectX 12 and Shader Model 6 on supported hardware. The launcher honors a renderer saved in **Settings → Graphics**. **Active renderer** shows the API and shader model in use. If DX12 startup is interrupted, a normal restart can recover on DirectX 11. For a one-time recovery from an extracted build, run `MechPrototype.exe -d3d11 -sm5`. [Canyon DX12 rollout](docs/canyon-dx12-implementation-plan.md)

The game picks one recording when music first plays and loops it for the session. The same recording continues through deployment, pause, Mech Lab and map loading. Music fades to 25% of your chosen volume while you’re in a match and returns to full volume in the hangar. Under **Settings → Audio**, toggle **Music** on or off and set **Music volume**. Turning music off remembers the level. **Apply** saves both settings for the next launch. **Back** restores the previous settings. [Playlist sources and preparation](ArtSource/MenuMusic/README.md)

The base project includes a fallback score using Alexander Nakarada’s *Metal Interlude* and *The Collapse*, trimmed, level-adjusted and joined into a stereo loop. [Metal Interlude](https://creatorchords.com/music/metal-interlude/) · [The Collapse](https://creatorchords.com/music/the-collapse/) · [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)

**Weapon Groups** shows the selected mech’s installed mounts under Arms and Torso. Click a number to toggle membership in that group, or move with the arrow keys and toggle with **Right Ctrl**. **Save** stores assignments for that mech. **Revert** discards uncommitted hangar edits. In the cockpit, **Right Ctrl** and **Backspace** save group membership and chain fire directly to the active mech bay. Launch with `-SkipHangar` to enter the cockpit directly.

The Timber Wolf's five editable sections offer 26 location-specific layouts from ten MWO OmniPod sets. The left and right arms each have three choices, the left torso has eight, the right torso has nine, and the center torso has three. The cockpit and legs carry no weapon hardpoints. A TBR-C left torso accepts a missile launcher and an optional automatic AMS. A TBR-BH2 right torso accepts three missile launchers, one ballistic and one energy weapon. Copies of an identical hardpoint layout share a card. Weapons must match the hardpoint family at that location. Each arm, torso and leg can carry up to four range ammo bins. [MWO OmniPod data](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/omnipods.json) · [PGI's TBR-BH2 specifications](https://mwomercs.com/packages/icons)

Each pod places its weapons at firing points measured from the installed MWO client’s Timber Wolf attachment transforms and weapon mesh helpers. One native metre is 100 Unreal centimetres. In a neutral stance the Prime’s cockpit eye is 12.29 m above the soles. The shoulder armor reaches 14.38 m, the rear antenna 15.58 m and the fitted LRM housings 15.71 m. The cheek laser sits 1.60 m below the eye, the upper and lower arm lasers 3.44 m and 4.10 m below it, and the shoulder rack mouths average 2.11 m above it. The TBR-A/M left torso and TBR-M right torso put three energy mounts side by side 1.84 m above the eye. Hover over a socket in the Mech Lab to see its height. The muzzle of each fitted mesh determines whether that weapon clears terrain. Empty shoulder bays disappear when you apply the fit. [Mount measurements and pod mapping](Source/MechPrototype/TimberWolfMounts.h)

### Factory reference fit and weapon groups

These are the armed Prime reference loadout and its group assignments. A fresh ordinary bay uses the weapons you fit in the Lab. Values below are per mount with classic Fast Fire. Laser damage and heat accrue over the burn. An LRM rack emits two missiles every 0.05 s and starts its cooldown after its last pair.

| Group | Weapon and location | Damage per mount | Full damage through / maximum | Cooldown | Heat |
| --- | --- | --- | ---: | ---: | ---: |
| 1 / left mouse | Clan ER large laser, one per arm | 11 over 1.25 s | 740 / 1,480 m | 4.0375 s | 9.5 |
| 2 / right mouse | Clan ER medium laser, one per arm | 6 over 1.05 s | 400 / 800 m | 3.80 s | 4.8 |
| 3 / mouse 4 | Clan medium pulse laser, left torso | 7 over 0.8 s | 330 / 561 m | 2.85 s | 3.7 |
| 4 / mouse 5 | Clan machine gun, center and right torso | 0.1 per round at 10 rounds/s | 130 / 260 m | 0.1 s between rounds | 0 |
| 5 | Clan LRM 20, one per side torso | 1 per missile, up to 20 per rack | 180–900 / 900 m | 4.37 s | 6.0 |

Use 1–6 to fire groups independently or together. Arrow keys move the matrix cursor, Right Ctrl assigns the highlighted mount, and Backspace toggles chain fire on that group. A mount can belong to several groups. Slash fires the highlighted group and backslash fires all available mounts. Weapon assignments survive repair and lane changes during the session. Free arms and torso mounts can aim at separate surfaces. Each direct-fire mount resolves its own muzzle obstruction and range. Lasers apply damage throughout their burn as the pilot tracks or sweeps the sight. Disabling a side torso takes its mounted weapons and the adjoining arm offline. [Stock groups and ammunition](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/data/loadouts.json) · [October 2017 weapon curves and playtest timings](docs/weapon-balance-2017.md)

The classic volley limits are two Clan ER large lasers, three Inner Sphere large or ER large lasers combined, two PPCs combined, and six medium lasers combined across models. Each family counts actual weapon starts in the preceding half second. Starts exactly 0.5 s apart fall in separate volleys. The stock Prime can alpha at ordinary heat. A third Clan ER large inside the window adds 7.2 heat on top of the three burns. The extra heat uses the count curve and the highest base heat and multiplier in that family. Only these four families participate. [Heat scale calculation](https://github.com/lisongmechlab/lsml/blob/3762588539b87f8648f5dd8cf9437b1b39ce55cc/src/main/java/org/lisoft/lsml/model/metrics/GhostHeat.java)

In the armed Prime reference fit the machine guns share a 2,200-round bin in the right torso. The missile racks draw first from the right torso's 240 missiles, then from the left torso's 240. Losing a section also loses the ammunition still in it. For example, after firing 40 LRMs, losing the left torso leaves 200 missiles for the right launcher. LRM velocity is 175 m/s indirect and 245 m/s direct. [Ammunition consumption order](https://mwo.nav-alpha.com/wiki/weapons-and-ammo) · [Direct-fire velocity](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/app.js#L2836-L2849)

With 17 Clan double heat sinks and classic efficiencies, the Timber Wolf holds 59.5 heat and dissipates 3.91 heat/s while stationary on every map. Full-speed travel generates 0.30 heat/s. Heat Containment adds 20% of the chassis’s 30 heat. Cool Run adds 15% of base dissipation. Each arm carries one sink. Losing one side torso and its arm leaves 49 capacity and 1.955 heat/s of cooling when the opposite arm is intact. Heat shutdown inhibits new discharges and drive. The range restarts at 80% heat. [Heat calculation](https://github.com/kmonkeyhead/mwolab/blob/386cf0e233bf898efb531e8f11f4567062bf6a70/public/app.js#L9789-L9806) · [Clan XL damage](https://mwo.nav-alpha.com/wiki/taking-damage)

At the 300 m position, press **R** with the dummy in view. Group 5 guides its salvos at full lock and fires down the sightline without one. If a fully locked contact slips behind ordinary cover, the sight briefly marks its last confirmed position. A completed lock holds for two seconds. Within the 25° cone, drifting off a visible target gradually unwinds the seeker. Missiles check world cover throughout flight and lose guidance when the lock breaks. Inside 180 m, Clan LRMs deal the square of the distance fraction, so a missile at 90 m deals 0.25 damage. Flight arcs and the distribution of impacts within the published spread are range approximations. [PGI on retaining a lock through cover](https://mwomercs.com/news/2019/02/2232-public-test-session-long-range-missile-updates-series-21) · [Arsenal and falloff data](Source/MechPrototype/TimberWolfArsenal.h) · [MechDB weapon mechanics](https://mwo.nav-alpha.com/wiki/weapons-and-ammo)

During a powered climb the arm and torso sights shake irregularly. A projectile takes the sight direction at release. A laser keeps the offset it had when the burn began, and you can still steer it with the mouse. Paired lasers fired together converge on the same point. Cutting thrust restores ordinary aim immediately, including while coasting upward or falling. Switchyard treats the October chassis spread values as maximum angles of 2.625° for the Timber Wolf and 3.3125° for the Victor. The timing of the shake is tuned for this prototype. [PGI jump-jet patch notes](https://mwomercs.com/forums/topic/120882-patch-notes-12226-04062013/)

The sights measure distance to the nearest actual surface under each reticle. All barrels on that sight converge on the same world point. Each muzzle traces the Timber Wolf’s posed armor, canopy, racks, barrels and legs. Each machine gun and missile rack follows its own repeatable spread pattern. Repair or refit restarts the patterns. The muzzle position, aim, range and guidance determine where each shot lands. The first visible surface or piece of cover stops the shot. A gap between plates lets it pass. Each triangle carries its body section, and the incoming direction selects the front or rear torso armor. Lasers leave a cooling stroke on the moving part, machine guns throw sparks and leave pits, and individual missiles flash and throw smoke on impact. MG damage lands immediately while its tracer travels. [PGI’s machine-gun timing notes](https://mwomercs.com/news/2017/07/1859-patch-notes-14126-18jul2017)

The editor and packaged game start on October 2017 Canyon Network. The eight training targets occupy the map’s original positions. **F6** repairs, clears impact marks and rearms at the current distance. **F8** displays the target’s section health and the bounds around its posed surfaces.

On the armed Prime reference fit, **1** fires the paired Clan ER large lasers, **2** the paired ER mediums, and **3** the torso pulse laser. On the **Standard** audio track, small, medium and large Clan ER lasers have a bright attack that settles as the shot plays out. Inner Sphere standard and ER lasers have distinct small and medium discharges and share the stronger-attack large discharge. Each mount plays the sound at its muzzle, with a mechanical tail that can continue after the visual beam ends.


### October 2017 cockpit and Canyon audio

The local Windows playtest blends Switchyard's recordings with the installed October 2017 MechWarrior Online audio. The Timber Wolf and Victor Dragon Slayer each have their own reactor, drivetrain, yaw and pitch motors, and startup and shutdown sounds. Each foot reads the material below its sole. Sand, rock, dirt and water each have four takes in the cockpit and four outside. A foot above the water on the bridge stays dry. **Space** starts the jump jets, with ignition at the exhausts, a sustained burn and a cutoff when thrust ends. The lake, river and whirlwind sounds follow the Canyon survey. [Launch the 2017 playtest](Launch-Playtest.cmd)

The Clan machine gun plays a single round at each firing event. Each LRM 20 and SRM 6 tube plays one launch, and the impact plays where the missile lands. The Dragon Slayer adds its Inner Sphere PPC, paired medium pulse lasers and Gauss charge, hold, discharge and fizzle. The Clan Gauss showcase has a separate discharge. Both rifles share the charging sounds specified by the 2017 client. In the **F10** equipment drill, **Insert** injects coolant and **Home** launches the UAV. These two cues use the original recordings. Hit confirmation stays silent. [Machinery and jet mixes](ArtSource/Audio/mix_classic_machinery.py) · [Weapon mixes](ArtSource/Audio/mix_classic_weapons.py)

After importing the five classic laser mixes, launch `.\Launch-Playtest.cmd -Cockpit -ClassicLaserMix` and press **Y** between shots to compare them with the authored sounds. On the stock fit, **1** fires the ER large pair, **2** the ER medium pair, and **3** the medium pulse. The 2017 laser layer sits 4 dB below the authored shot before loudness matching. Use `-StandardAudio` for a one-session audition of the Standard track. `-AuthoredAudio` plays the project's bundled recordings, including the nine approved laser fittings.

To prepare a local installation, use the October 2017 client's `Game/Sounds.pak` and the matching `Game/GameData.pak` for weapon and contact assignments. Keep `Levels/canyonnetwork/level.pak` beside it in its original directory structure for the water surface survey. From the project directory, run the following with NumPy and Pillow installed and `UE_ROOT` set to Unreal Engine. The generators write to `Saved`, and the native import writes to `Content/LocalPlaytests`. Build the editor target first so the importer can create the Canyon audio data asset. The private recordings are from MechWarrior Online (Piranha Games). Each action generator writes a `Voices.json` beside its WAVs with the source takes and authored layers.

```powershell
$bank = "C:\path\to\2017\Game\Sounds.pak"
python ArtSource/Audio/mix_classic_lasers.py $bank
python ArtSource/Audio/bring_over_classic_audio.py $bank
python ArtSource/Audio/mix_classic_machinery.py $bank
python ArtSource/Audio/mix_classic_weapons.py $bank
foreach ($pass in "-ClassicLaserMixOnly", "-ClassicDriveAudioOnly", "-ClassicActionAudioOnly") {
    & "$env:UE_ROOT\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$PWD\MechPrototype.uproject" /Engine/Maps/Entry -run=pythonscript "-script=$PWD\Scripts\ImportRangeArt.py" $pass -unattended -nullrhi -nosound
}
```

### Cockpit controls and equipment

F1 opens a three-page field manual that reads the player’s active mappings. The number row, mouse buttons, weapon matrix, vision modes, power and tactical displays follow MWO’s cockpit layout. Some optional actions have convenient range bindings, including G for arm lock, brackets and 7–9 for optical presets, and = / - / comma for cycling or clearing contacts. The range uses F2, F4, F6, F8 and F10 for its own tools. The complete keyboard and mouse layout ships with each build. [Playtest controls](Playtest.txt) · [Input mappings](Config/DefaultInput.ini) · [PGI field manual reference](https://mwomercs.com/news/2015/09/1355-patch-notes-14110-22sep2015)

P powers the reactor down or up in 1.34 seconds with Quick Ignition. O can override a heat shutdown. Heat above capacity during override damages center-torso structure. H and N switch between thermal, night and daylight. Thermal signatures follow reactor state, weapon heat and recent damage, and opaque cover masks them. F3 keeps the sights and weapons live in third person. F5 and K separate observer movement from the cockpit. [PGI power control](https://mwomercs.com/conduct)

The starting canyon loadout adds jump jets to the Timber Wolf. V toggles 4.4× magnification inside the central cockpit sight. F10 equips an additional training loadout with MASC, ECM, stealth armor, AMS and four consumables. Its opposing sensor and missile simulator provides a target for defensive equipment. The unskilled ECM field reduces direct sensor reach to 560 m. The UAV covers a 240 m radius for 60 seconds. MASC stress and strike patterns are training approximations. The two sensors use different rules for line-of-sight contact and an elevated UAV radar return. The local scorecard counts actual armor and structure lost by training targets and interceptions by AMS. [PGI equipment and skills](https://mwomercs.com/game/patch-notes/1821) · [PGI advanced optic magnification](https://mwomercs.com/news/2017/02/1742-patch-notes-14105-21feb2017)

## Art source

![Timber Wolf concept sheet showing the chassis in three-quarter, front, and side views.](assets/concepts/timberwolf-study-01/concept.png)

When installed, the [original MWO Timber Wolf exterior](ArtSource/Chassis/TimberWolf/README.md) is selected for the player, MechLab and range targets, together with its native stock weapon housings. It uses the existing movement and loadout systems and the separately imported original cockpit. Without that local import, these views use the Timber Wolf built from the supplied Study 01 sheet. The Blender chassis contains the cockpit glazing, armor plates, receiver housings, pelvis, leg links, feet and exhausts on a 32-joint armature. The weapon meshes mount separately. Each vertex follows one joint. The Unreal importer retains the render mesh for surface traces. The hidden **Gameplay damage boxes (cm)** collection supplies design dimensions and mount references. [Editable Blender scene](ArtSource/Chassis/TimberWolf.blend) · [Concept and modeling brief](assets/concepts/timberwolf-study-01/)

Walking, reversing and steering pose the legs from actual chassis movement. The feet sample the canyon surface and tuck during a jump. The torso and arms pose the fitted gun and launcher meshes. A shoulder rack has twenty tubes. The secondary torso faces have fifteen or six, according to the pod. The plates carry their damage region in the second UV channel so armor wear and disabled components remain visible. [Portable GLB](ArtSource/Chassis/Switchyard.glb) · [In-game model](assets/previews/timberwolf-range.jpg)

### Canyon Network

The port uses the October 19, 2017 terrain, landmarks and spawn records. Open the battlegrid with **B** to find contacts or choose a named team insertion with the 2017 launcher. The surveyed stone bridge has separate deck, underside and canyon-floor collision. [Terrain and spawn importer](ArtSource/Canyon/retail_terrain.py)

Hold **Space** to burn jump fuel while steering or driving. Release to coast and descend. The fuel gauge shows thrust, airborne and refueling states. A full burn lasts about 2.9 s, with about 6.25 s for a full recharge on the ground. To land on a ledge, gain height before driving across its lip and release thrust above the landing surface. **F3** gives a chase view of the nozzles. **B** shows the terrain relief, crossings, landmarks and live contacts.

Press **F4** to inspect the target Timber Wolf. Move the mouse to orbit, and scroll to change distance. Press **F4** again for the canyon overlook and once more for the cockpit. The project also uses CC0 photographic references. [Photographic source credits](ArtSource/Range/Sources.json) · [Poly Haven’s license](https://polyhaven.com/license)

The native chassis and effects are in `Content/Switchyard`. The locally imported Canyon assets are in `Content/LocalPlaytests`. To reauthor the meshes, use Python 3.11+ with Blender 4.5’s `bpy` and a C++17 compiler. The CC0 source scans are included through Git LFS. The fetch script checks their original sizes and digests and restores any missing scans. The chassis preview option renders the exported GLB from three studio angles and at a simulated 45 m.

```bash
python3 ArtSource/Range/fetch_scans.py
python ArtSource/Range/build_range.py
python ArtSource/Canyon/jet_audio.py
python ArtSource/Chassis/build_chassis.py --preview
```

To reimport the approved [laser masters](ArtSource/Audio/ApprovedLasers), run [ImportWeaponAudio.py](Scripts/ImportWeaponAudio.py) in the Unreal editor commandlet with `-WeaponAudio=ApprovedLasers`. It converts the eight stereo masters into 48 kHz spatial mono SoundWaves. For the original synthesized laser voices, use `python ArtSource/Audio/generate.py --lasers-only` and the `ImportRangeArt.py` command below with `-LaserAudioOnly`. The reactor and drivetrain loops use `python ArtSource/Audio/drive_audio.py` and `-DriveAudioOnly`. The powered cockpit has a quiet reactor hum. Travel in either direction and turning on the ground bring up the drivetrain. Shutdown silences both layers.

Run a Windows build with `-RangeLaserPreview` to record ER large, ER medium and medium pulse in sequence, followed by all five laser emitters firing together. Use `-RangeDrivePreview` to record acceleration, braking, reverse, a reactor restart and a pulse shot. The game writes its stereo output to `Saved/AudioPreviews/TimberWolfLasers.wav` or `TimberWolfDrive.wav` and exits.

For hand edits, open the native Blender scene, edit the armor assemblies and save your copy. Each assembly uses one bone group and a `damage_region` custom property. Export the edited scene with the command below, then run the Unreal chassis import. The exporter also generates a reduced silhouette for asset inspection and verifies the GLB before replacing it.

```bash
python ArtSource/Chassis/build_chassis.py --from-blend ArtSource/Chassis/TimberWolf.blend
```

From the repository in PowerShell with `UE_ROOT` set, import the environment before the chassis. The chassis finish samples the same metal scan. Build the editor target before importing the source art and baking the automated measurement course.

```powershell
foreach ($script in 'ImportRangeLook.py', 'ImportRangeArt.py', 'ImportImpactFX.py', 'ImportRangeOptics.py', 'ImportCanyonSupport.py') {
    & "$env:UE_ROOT\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$PWD\MechPrototype.uproject" -run=pythonscript "-script=$PWD\Scripts\$script" '-EnablePlugins=PythonScriptPlugin,EditorScriptingUtilities' -unattended -nullrhi -nosound
    if ($LASTEXITCODE) { throw "$script failed" }
}
& "$env:UE_ROOT\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$PWD\MechPrototype.uproject" /Engine/Maps/Entry -run=pythonscript "-script=$PWD\Scripts\BuildControlCourse.py" -unattended -nullrhi -nosound
```
