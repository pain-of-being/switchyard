# Original MWO Timber Wolf

The local import replaces the exterior used by the MechLab, pilot and training targets.
It preserves the installed client's 43 TBR-Prime body attachments, their transforms,
UVs, normals and original paint textures. Rigid parts use the existing semantic rig;
the stock fit uses original gun and missile housings with native firing helpers.
The separately imported Timber Wolf cockpit remains the first-person interior.

From the project root:

```sh
uv run --python 3.11 --with numpy --with pillow python ArtSource/Chassis/TimberWolf/convert.py <client-Game-folder> --build <2017|latest>
./Scripts/Mac.sh build
```

Then run UnrealEditor-Cmd with the absolute project path, `/Engine/Maps/Entry`,
`-run=pythonscript -script=<project>/Scripts/ImportTimberWolf.py -TimberWolfBuild=<2017|Latest> -nullrhi -unattended`.
The converter reads `mechs/timberwolf.pak`, `mechs/generic.pak` and `Textures.pak`.
Generated source remains in `Saved/TimberWolf/<2017|Latest>/Source`; imported packages remain in
`Content/LocalPlaytests/TimberWolf2017` and `Content/LocalPlaytests/TimberWolfLatest`. Neither original-client content nor source paks
are committed. Checkouts without the import continue to use the authored body.

The newer-client import provides 47 laser, machine-gun, Gauss, UAC/10, LRM and AMS housings across
all 26 selectable OmniPod layouts. Its ten donor sets share their base armor;
fitted hardware and empty arm/shoulder covers provide their visible differences.
Models come from the original hardpoint search table, including the distinct second
torso ballistic housings. Existing separate large-pulse imports keep their own presentation.
UAC/10 geometry is included for the existing fitting showcase; this does not add a new
combat weapon to the warehouse. This is an exterior
port using the existing procedural gait and damage system, not an animation or
combat-system replacement.

## Two versions

The Timber Wolf comes in two versions that install side by side: **2017** from the
October 19, 2017 client (Steam depot 342201, like every other donor mech) and **Latest**
from the current client. Convert and import each with its own `--build` /
`-TimberWolfBuild`. The converter refuses a client whose housings do not match the
version named.

A session uses one body for its whole run. Launch with `-TimberWolfBuild=2017`,
`-TimberWolfBuild=Latest` or `-TimberWolfBuild=Old` (the hand-made body), or save
`TimberWolfBuild=2017|Latest|Old` under `[Switchyard.Chassis]` in the pilot's
`GameUserSettings.ini`. Without either, the game uses Latest when it is installed or packaged,
else 2017, else Old. Latest is the project's body: only it has the TBR-BH, BH2, N and M housings
behind seven of the Mech Lab's OmniPod layouts, which the AI training roster also uses. If the selected imported version is missing, the hand-made body is used
offline; the game never falls back to the other imported version. Duel fits carry the sender's
choice, and a host refuses a Timber Wolf from a peer on a different body. The two imported
versions place some muzzles differently (the left-torso medium pulse by about 25 cm).

### Choosing the bodies in a Windows package

`.\Scripts\Windows.ps1 Package -TimberWolf <All|2017|Latest|Old>` picks which imported
bodies a package contains. `Latest` is the default; the hand-made body is always included. Only
Latest is in the cook list, so add the 2017 folder back to `Config/DefaultGame.ini` before packaging `All` or `2017`.
The package defaults to the first imported version it contains, so `-TimberWolf Latest`
ships Latest by default and `-TimberWolf Old` ships only the hand-made body. The script
refuses a version that is not imported, and checks the staged files match the choice.

The release suite measures the hand-made body, so it runs with `-TimberWolfBuild=Old`. Each
packaged imported version then gets its own checks: donor hit shapes, the Mech Lab with its
donor racks, and (Latest only) every OmniPod layout. To retire a version, delete its
`Content/LocalPlaytests` folder and its cook entry in `Config/DefaultGame.ini`.

## Donor versions

The converter reads the selected donor's hardpoint IDs, slot counts, attachment
search tables and OmniPod sets. It exports only models present in that donor:

| Donor | Body pieces | Fitted models | Donor pod sets |
| --- | ---: | ---: | ---: |
| October 2017 | 43 | 34 | 6 |
| Newer client | 43 | 47 | 10 |

The October client lacks hardpoint IDs 14, 15, 16 and 27, and the second and third
slots of hardpoint 26. Its 13 unavailable newer-client models are listed with
reasons in `TimberWolf.json` under `compatibility.unsupported_models`; the report
also records available hardpoints, supported models and donor pod sets. Missing
optional hardpoints do not abort an import, while broken references to an attachment
that the donor declares remain an error. Use the newer client for the complete
current OmniPod model set.

Reimporting an older donor removes only the newer housings explicitly reported
as unsupported. The native MechLab hides layouts that require those housings,
and saved/network fits using them are rejected. Each imported model carries its
donor muzzle origin, so supported older housings retain their original placement.

Pass `--output <directory>` to compare donors without replacing the normal import
inputs. If an archived extraction contains only `mechs/timberwolf.pak`, explicitly
pass `--texture-game <complete-client-Game-folder>` to supply `mechs/generic.pak`
and `Textures.pak`. Geometry, attachment transforms, hardpoints and collision
always come from the selected donor, even when textures come from that other client.

Both supported donors export `Hitboxes.json`: the original 13 compiled body
proxies (1,209 triangles) plus the collision on 18 attached armor pieces (1,480
triangles), all with per-face armor labels. Attached collision uses the same joint as
its visible piece. The four removable shoulder and forearm covers keep theirs on the
cover joints, so a fitted weapon removes that collision along with the cover. These are separate from the
visible body mesh and are imported as the runtime native hit model.
The native exterior is selected only with its hit model installed. Live shots
and duel rewind use the same labeled collision data. `-TimberWolfHitsOnly`
updates just this data asset on an existing import.
Timber Wolf duel fits require the native body and hit asset on the host and each
client; a peer missing them refuses the fit instead of substituting authored
collision. Offline development can still use the authored fallback.

Run `python3 tests/test_timberwolf_hits.py <Game> [<other-Game>]` to check the
export against measured cockpit/chest and left calf/foot regression shots. In the game,
`-RangeSmoke -RangeNativeTimberWolfHits -SkipHangar` checks those shots on both
range and duel pawns, including the server rewind path.

To check the installed result, launch Canyon Network with `-game -RangeSmoke
-RangeNativeTimberWolf -SkipHangar -RangeShots=<capture-folder>` and a disposable
`-userdir=<test-profile>`. The check verifies the selected meshes and stock weapons,
fires lasers, walks, and captures the cockpit, front, rear, stride samples and MechLab.
Use `-RenderOffScreen -unattended -nosound` for background visual checks.

Use `-RangeNativeTimberWolfPods` instead of `-RangeNativeTimberWolf` for the focused
OmniPod check with the newer donor. It switches all 26 layouts in the live MechLab, checks native weapons
and missile sockets, applies and reads back saved fittings, then checks stacked Gauss
housings on both sides. Always use a disposable test profile for these fitting changes.

For a weapon-only update after the first import, add `-TimberWolfWeaponsOnly` to
the import commandlet. This reuses the installed body and materials.

`Config/DefaultGame.ini` cooks the complete native Timber Wolf directory, including
its dynamically loaded body, guns and hit model. After building and importing,
`python3 Scripts/VerifyNativeTimberWolfMac.py` creates a private Mac package under
`Saved`, ZIPs and extracts it, then runs the native-body, OmniPod and hit-model checks
from the extracted executable. This does not publish a release.
