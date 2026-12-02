# Cataphract CTF-3D field refit

`SK_Cataphract3D.blend` contains 197 editable castings, joints, glazing and fittings. The neutral stance measures 15.55 metres from the tread to the crown. Each object is rigidly weighted to the joint that moves it. A recessed amber sight sits under the center brow. The overlapping shoulder castings, deep shin plates, replaceable treads and recessed rear grilles use petrol-blue armor over dark machinery. The left shoulder carries a sand-colored replacement plate and the left forearm shield carries a faded copper stripe.

`SK_Cataphract3D.glb` contains a single 19,936-triangle skeletal mesh. UV channel 1 assigns the eight damage regions. The 28 joints include the chassis pose hierarchy, both hands, the pilot eye and the three fitted muzzle helpers. The fit uses a standard PPC on each side torso and an AC/5 on the right forearm. The left forearm shield has its own left-arm damage surface. The two jump-jet bells follow the original exhaust locators. Chassis space uses centimetres, with X forward, Y to the pilot's right, and Z up.

## Play

Run `.\Scripts\Try-Cataphract3D.ps1` from the project root. It opens the study on October 2017 Canyon through the ordinary launcher, which picks its usual build. The main Win64 cook includes the imported study.

## Rebuild the trial assets

From the project root, run the builder with Python and NumPy. Add `--blend` with a Python installation that provides Blender's `bpy` module to regenerate the editable scene.

```sh
python ArtSource/Chassis/Cataphract3D/build.py "/path/to/October-2017/Game" --blend
```

`donor.py` validates the selected PPC and AC/5 attachments against the October 2017 CTF-3D hardpoints and reads their fire helpers. It also reads the bind joints, CHR collision and fitted CGF physical proxies. `model.py` authors the visible geometry and the new shield surface. The local hit manifest lands in `Saved/CataphractStudy/Cataphract3D.json`.

Run the import in the project's Unreal Editor with absolute project and script paths.

```text
UnrealEditor-Cmd.exe MechPrototype.uproject -run=pythonscript -script=Scripts/ImportCataphract3D.py -nullrhi -unattended
UnrealEditor-Cmd.exe MechPrototype.uproject -run=pythonscript -script=Scripts/ImportCataphract3D.py -VerifyCataphract3D -nullrhi -unattended
```

The commandlet writes the skeletal mesh, skeleton, finishes and `DA_Cataphract3DHits` under `/Game/LocalPlaytests/CataphractStudy`. A separate verification run checks the saved triangle count, joint positions and parents, material assignments, all 93 collision groups and eight target centers. The hit data includes 920 CHR triangles, 1,158 fitted attachment triangles and 60 shield triangles.

For a visual revision on an already imported trial, `-CataphractVisualOnly` reuses the existing skeleton and finishes and writes the skeletal mesh package.
