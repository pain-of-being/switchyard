# Atlas AS7-D Reaper study

The current Reaper uses the 34 LOD0 exterior pieces from the October 2017 AS7-D stock fit. The fists, skull, reactor housing, doors, panel relief, legs, and weapon housings follow the original Atlas geometry. The Reaper adds swept shoulder mantles, brow and jaw guards, a gorget, and layered gauntlet and shin armor. Its paint uses the original UV layout, substrate, wear masks and normals, with separate scuffed enamel for the new armor.

The local refit has 59,781 visual triangles. Damage uses the separate native body and attachment proxies. All 21 muzzle helpers retain their measured positions. Three missile nose caps are recessed 3.5 cm at their centers for visual clearance.

## Rebuild

From the project root, run the build with the installed October client, NumPy and Pillow. The optional editable scene also requires Blender's bpy module.

```sh
python ArtSource/Chassis/AtlasReaper/build.py "/path/to/October-2017/Game" --blend
```

Outputs are private to the project under `Saved/AtlasReaper/`. Open `SK_AtlasReaper.blend` there for the rigged, textured refit. The GLB carries the geometry and UVs. The Unreal importer assigns the matching textures using `AtlasReaper.json`. The earlier hand-built silhouette study is archived in the ArtSource directory.

Run the Unreal Python commandlet with absolute project and script paths. A second process can verify the saved assets.

```text
UnrealEditor-Cmd.exe MechPrototype.uproject -run=pythonscript -script=Scripts/ImportAtlasReaper.py -nullrhi -unattended
UnrealEditor-Cmd.exe MechPrototype.uproject -run=pythonscript -script=Scripts/ImportAtlasReaper.py -VerifyAtlasReaper -nullrhi -unattended
```

`-AtlasStudy` selects the moving AS7-D target in a local Canyon Network session. `-AtlasStudyCheck` verifies pose, contact and armor facings.

## Concept variants

Deathbringer, Hellforged and Harbinger are cosmetic AS7-D target studies. All three keep the factory castings, rig, weapons, damage regions and Reaper collision. Deathbringer carries a riveted shoulder carriage, hooked blades and a close-fitting plated hood. Hellforged has a shuttered iron firebox and four jacketed flues. Harbinger’s shoulder canopies have open bronze arcades with recessed radiator louvers. All three have articulated finger armor and individually weathered paint, metal and skull finishes. The variant importer assigns the metal response of each finish and reads its roughness map.

Build their independent GLBs, material inputs, and optional packed Blender scenes with the same client as the Reaper.

```sh
python ArtSource/Chassis/AtlasReaper/build_concepts.py "/path/to/October-2017/Game" --blend
```

The outputs live under `Saved/AtlasVariants/<Name>/`. Use `--variant <Name>` to rebuild one. After importing the base Reaper, run the editor commandlet with `Scripts/ImportAtlasVariants.py` to install the three appearances. Load the standalone Canyon study with `-AtlasStudy -AtlasVariant=Deathbringer`, `Hellforged`, or `Harbinger` as the value of `-AtlasVariant`. An unqualified `-AtlasStudy` loads the original Reaper refit.
