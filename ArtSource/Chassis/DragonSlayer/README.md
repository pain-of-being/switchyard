# Dragon Slayer (MWO VTR-DS) extraction

Reads the installed client and writes private inputs to `Saved/DragonSlayer/Source/` (never tracked). Needs Python 3.11 with
numpy and Pillow; no Blender, no Unreal.

```
uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/DragonSlayer/convert.py "<client>/Game"
uv run --offline --python 3.11 --with numpy --with pillow python ArtSource/Chassis/DragonSlayer/verify.py  "<client>/Game"
```

`cryfile.py` reads CryEngine chunk files (CHR skeleton, CGA/CGF meshes, nodes, helpers), `gltfwrite.py` writes the GLBs,
`convert.py` does the port and `verify.py` re-checks the output independently (own glTF reader, the client's rigid hit proxies
in `victor.chr`, and `measure_native.py`'s formulas).

## Outputs (`Saved/DragonSlayer/Source/`)

| File | What |
|---|---|
| `SK_VictorDragonSlayer.glb` | the exterior in the stock fit: 35 pieces, 26,353 triangles, one rigid joint per vertex, on the 22 bones `TimberWolfMeshComponent` requires plus `VTR_*` helper joints |
| `MechLab/SK_VictorDragonSlayer.glb` | the playable exterior, with independently visible client weapon attachments and empty torso covers for the eight fixed hardpoints |
| `SM_DragonSlayerCockpit.glb` | the stock cockpit interior (19,177 triangles, 10 materials) plus the two bound controls (726 triangles, one slot each) in the same feet-origin frame |
| `Materials.json`, `Textures/` | every material of both meshes, in the `stock` and Dragon Slayer `hero_a` paints, with the client's maps as PNG |
| `DragonSlayer.json` | measured frame, joints, eye, weapon tips and tube helpers, regions, piece bounds |

## Axes

Client model space: metres, +x right, +y forward, +z up, z = 0 on nominal ground, CDF root at the origin. Nothing is recentred.
Chassis space: centimetres, +X forward, +Y right, +Z up; `chassis = (y, x, z) * 100`. The GLBs are glTF Y-up metres exactly as
`Switchyard.glb` is: a vertex is `(X, Z, Y) / 100`, a cyclic permutation of the client's axes, so winding and normals are untouched.
Primary UVs (`TEXCOORD_0`) are the client's values unchanged. `TEXCOORD_1` is `(region / 7, 0.5)` with `MechChassis::ERegion` order
(Hull 0, Cockpit 1, LeftArm 2, RightArm 3, LeftLeg 4, RightLeg 5, LeftTorso 6, RightTorso 7); rear plates take their front torso's region.

The skeleton has `Switchyard.glb`'s structure: `Root` rotated -90 degrees about X over Blender-axes translations, every other joint with
an identity rest rotation, so its bind rotations come out in Unreal as the Timber Wolf's do.

## Joints

Native positions are the CHR's bind pose. Pieces are rigid on the joint that moves their native bone.

| Joint | From |
|---|---|
| `Pelvis` `Torso` `Cockpit` | Bip01 Pelvis, Bip01 Spine2 (torso yaw), COCKPIT |
| `UpperArm_x` `Forearm_x` | Bip01 x UpperArm, Forearm. Clavicle pieces ride `Torso`: they are permanent, not shed with the arm |
| `Thigh_x` `Shin_x` `Foot_x` | Bip01 x Thigh, Calf, Foot. The native Knee bone is a child of the Thigh, so the knee cap rides `Thigh_x`; toe and talon ride `Foot_x` |
| `Hock_x` | on the ankle: the native calf is one rigid link, so there is no second joint to bend |
| `Exhaust_x` | jet1_m, jet2_m |
| `Side_x` | centre of that side torso's piece (no native bone); carries the side torso, its rear plate and its guns |
| `Pod_x` | top of that piece; never skinned |
| `VTR_Eye` | COCKPIT bone + the MDF view offset (0, -0.08, 0) m: (110.06, 0, 1539.91) cm, a child of `Cockpit` |
| `VTR_PPC` `VTR_Gauss` | fire helper of the stock gun, children of `Forearm_L` and `Forearm_R` |
| `VTR_Pulse1` `VTR_Pulse2` | fire helpers of laser eh1 and eh2, children of `Side_R` |
| `VTR_SRM`, `VTR_Tube01..06` | centroid and the six fire helpers of the SRM 6, children of `Side_L` |

A fire helper's local +Y is forward; its axes are in `DragonSlayer.json`.

## Stock fit

Derived from `vtr-ds.mdf`, `Libs/MechLoadout/vtr-ds.xml`, the hardpoint file and weapon aliases, and asserted to be left arm PPC 1009,
right arm Gauss 1021, right torso two medium pulse lasers 1011 and left torso SRM 6 1031. The MDF's `blank_eb1` and `blank_eb2` covers
are removed because the lasers replace them (their triangles coincide). Nothing else is duplicated. Four triangles repeat inside the
client's own `vtr_centre_torso_twist` piece and are kept as authored.

## Materials

Slot names are the client's: `victor_body`, `decals` (unused by any triangle), `victor_variant`, `victor_window`, `generic`. The
`generic` textures (weapon barrels) are in `mechs/generic.pak`. The Dragon Slayer's own paint is `PaintStats.xml` PermanentID 5000,
MechIDs 87: `victor_hero_a` with primary 0x202433, secondary 0x77201c, tertiary 0xf3491f (also in `Materials.json`, linear and sRGB).
Normal maps are the client's ATI2 x/y with z rebuilt, y as stored; specular alpha is gloss; `*_alpha.png` hold other alpha channels.
The stock `*_rgb` and hero `*_rgb` maps are the skin-colour masks. The cockpit environment cube map is not converted.

## Cockpit controls

The cockpit CDF binds `control_joystick` and `control_throttle` (`is_retro_control_*.cgf` in `Objects.pak`) to bones of `pilot.chr`. An
attachment's position and rotation are that bone's bind pose, so the controls sit at their neutral transforms in the same pilot-model
space as the shell, and take the mech's COCKPIT attachment with it: joystick (130..142, 39..50, 1469..1495) cm on the right, throttle
(119..131, -53..-33, 1468..1481) cm on the left. They are appended after the shell's ten primitives, which are byte-identical to the
shell-only export, each with its own material slot named after the attachment. Both resolve to sub-material 2 of the attachment's
override material (`jenner_a_cockpit_standard`), `cockpit_sharedpanels`, whose maps and tint are the shell's own; `Materials.json`
records them under `cockpit.slots.control_joystick` and `control_throttle` with those textures, so no new texture was needed.

## Not included

The skinned pilot (`pilot.chr`) and the animated monitor screens are outside this import.

The head glass (`vtr_head_cockpit`, 12 triangles, X 62..150 cm) surrounds the eye, so a first-person view needs it suppressed.

## Importing into Switchyard

From the project root, run the converter and verifier above, then export the original armor surfaces beside the GLBs.

```powershell
python Scripts/DragonSlayerHitboxes.py "<client>/Game" Saved/DragonSlayer/Source/Hitboxes.json
$project = (Resolve-Path MechPrototype.uproject).Path
$script = (Resolve-Path Scripts/ImportDragonSlayer.py).Path
& "$env:UE_ROOT/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $project -run=pythonscript "-script=$script" -unattended -NullRHI -nosound
```

Build the project's pinned Win64 Editor target before running the import. Set `UE_ROOT` to that engine installation.
The importer writes `Content/LocalPlaytests/DragonSlayer/` and checks that the D3D11 cockpit retains the client's full triangle count.
Both the generated inputs and the original-client content stay in the local checkout. A packaged build containing the assets exposes
**Victor Dragon Slayer** in the Mech Bays chassis store. Claim it, select its bay and open **Loadout** to edit its fixed hardpoints and ammunition.
The visible exterior and firing points use the chosen attachments. The second right-arm ballistic mount uses the native secondary ballistic housing.
The `-DragonSlayer` launch argument equips an owned Victor with its saved fit or claims a factory copy. Its stock groups are 1 for the PPC, 2 to charge and release the
Gauss, 3 for the six-tube SRM salvo, and 4 for the two right-torso pulse lasers. The weapon groups can be edited per owned copy.

The pilot sees the separate client interior. Its sight passes through the exterior center torso at 40 cm, so the pilot view hides
the exterior center-torso skin and head glass while retaining the arms and fitted side torsos. Chase and hangar views draw the entire
exterior. Weapon hits always use the original posed armor surfaces, including the center torso and head.

For the packaged combat check, launch the 2017 Canyon with `-DragonSlayer -RangeSmoke -RangeDragonSlayerSmoke` and an isolated
user directory. `-RangeShots=<directory>` saves the cockpit, paired pulse and exterior captures. The separate `-RangeDragonSlayerBay`
check starts in the hangar with a fresh user directory and exercises claiming, fitting, bay switching and deployment. Run it again with
`-RangeHangarReload` and the same user directory to check the saved Victor, factory restore, cancel and Timber Wolf deployment.
