# Timber Wolf Prime pilot cockpit

These tools rebuild the standard cabin from the October 19, 2017 Windows client, Steam depot 342201, manifest 1219386698088270022. The extractor reads `mechs/timberwolf.pak`, `Objects.pak` and `Textures.pak` from the installation’s `Game` directory. It shares the Dragon Slayer Cry file reader, binary glTF writer and DDS decoder.

## Build

From the project root, run the following in PowerShell. Supply either the install root or its `Game` folder. The script pins Python 3.11, NumPy and Pillow through `uv`.

```powershell
uv run --python 3.11 --script ArtSource/Chassis/TimberWolfCockpit/extract.py "<2017 client>"
uv run --python 3.11 --with numpy python ArtSource/Chassis/TimberWolfCockpit/exterior_fairing.py
$editor = "$env:ProgramFiles\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$project = (Resolve-Path MechPrototype.uproject).Path
$script = (Resolve-Path Scripts/ImportTimberWolfCockpit.py).Path
& $editor $project -run=pythonscript "-script=$script" -unattended -multiprocess -NullRHI -NoShaderCompile -nosound -nop4
```

The intermediates live in `Saved/TimberWolfCockpit/`. They include `SM_TimberWolfCockpit.glb`, 26 PNGs in `Textures/`, `CabinManifest.json` for dimensions and binds, `MaterialInputs.json` for the import, and `SourceFiles.json` for all 31 archive entries. To use a different intermediate directory, pass `--output <directory>` to the extractor and set `SWITCHYARD_TBR_COCKPIT_SOURCE` to that directory for the editor.

The native result is `/Game/LocalPlaytests/TimberWolfCockpit/SM_TimberWolfCockpit`, with 11 materials and 26 textures in the adjacent `Materials/` and `Textures/` folders. Reopen the saved packages in a second process with the read-only check below. It also works with the source art offline.

```powershell
& $editor $project -run=pythonscript "-script=$script" -VerifyTimberWolfCockpit -unattended -multiprocess -NullRHI -NoShaderCompile -nosound -nop4
```

### Pilot controls

The extractor also writes the three meshes used by the animated pilot view. Given an existing approved GLB, the first command below regenerates them directly. The controls-only editor pass uses the installed cabin's materials. Run the last command in a fresh editor process to check the saved meshes, material references, pilot eye and neutral pivots.

```powershell
uv run --python 3.11 --with numpy==1.26.4 python ArtSource/Chassis/TimberWolfCockpit/controls.py
& $editor $project -run=pythonscript "-script=$script" -TimberWolfControlsOnly -unattended -multiprocess -NullRHI -NoShaderCompile -nosound -nop4
& $editor $project -run=pythonscript "-script=$script" -VerifyTimberWolfControls -unattended -multiprocess -NullRHI -NoShaderCompile -nosound -nop4
```

`SM_TimberWolfCockpitShell` contains 26,095 triangles in the original chassis coordinates. Its `PilotEye_1x` socket matches the full cabin. `SM_TimberWolfJoystick` contains 424 triangles in the right stick's joint space. `SM_TimberWolfThrottle` contains 135 in the left throttle's joint space. Attach them at `Control_Joystick` and `Control_Throttle` with identity relative transforms to reconstruct the neutral donor geometry. Both controls use the original `cockpit_shared` finish. The control socket positions and axes come from the October cockpit CDF's bindings to `pilot.chr`; the extractor records them in `ControlsManifest.json`.

The original `Objects.pak` entry `Objects/characters/pilot/pilot.chrparams` names six additive clips. Their tracks are in `Animations.pak` at `Animations/humans/pilot/pilot.dba`. The four joystick clips end at about 20° up, down, left or right. The two throttle clips translate the grip ±14.9098 cm forward, with ±0.0382 cm of lateral travel and about ±0.08° of yaw in Unreal socket space. The clips span frames 0–15 at 30 Hz. Switchyard maps mouse displacement per frame to a fraction of the active aim rate and drives the lever from the throttle command. At full input each control takes half a second to reach its endpoint from rest. Head look moves the camera independently.

The 2017 Canyon enemies use `SK_TimberWolfRangeTarget`. The fit places the same cabin on the Timber Wolf’s existing rig so the glazing, seat and controls follow the torso. Weapon hits use the fitted mesh’s armor regions. To update only this mesh after editing its fit, rerun `exterior_fairing.py` and add `-TimberWolfRangeTargetOnly` to the editor import command.

## Reference

The accepted GLB SHA-256 is `1748105febfd8195c6aecf955a8ed9778a74f02d468192c58f3b16f84380c737`. LOD 0 has 26,654 triangles, including the neutral right joystick, left throttle and 479 triangles of two-sided glazing. Both forms retain the chassis feet origin (+X forward, +Z up in UE). The bounds span 385.193 × 223.021 × 241.111 cm. The `PilotEye_1x` socket sits at (277.710, 0.00011, 1229.170) cm with the donor optical axes and a 60° normal vertical FOV. The four runtime monitor faces appear powered down.
