# Import an authored map

The authored map importer builds a local Testing Grounds level from GLB 2.0 files and a JSON recipe. It imports static geometry with embedded materials and textures, places cover, and creates the pilot and training-target spawn points. Existing world lighting supplies sun, sky and haze. Imported terrain is a static mesh.

## Prepare the files

Export your terrain from Blender or another glTF authoring tool as a binary GLB in metres, with textures embedded. Keep its origin at the intended world origin. Each GLB becomes one static mesh, with its node transforms baked in. Split the terrain and props into separate GLBs when you want independent placement or collision.

Put the recipe beside the GLBs. Recipe positions are Unreal world centimetres, with +X forward, +Y right and +Z up. At zero yaw the pilot faces +X. Put pilot and target markers at foot level on clear, walkable ground. Give the mechs room to stand and turn.

```json
{
  "version": 1,
  "name": "FoundryRange",
  "terrain": "FoundryGround.glb",
  "pilot": {"at_cm": [0, 0, 0], "yaw_deg": 0},
  "targets": [
    {"at_cm": [6500, 0, 0], "yaw_deg": 180},
    {"at_cm": [9500, 3000, 150], "yaw_deg": 200}
  ],
  "props": [
    {"name": "SteelBarricade", "file": "Barricade.glb", "at_cm": [3500, -900, 0], "yaw_deg": 15},
    {"name": "Fence", "file": "Fence.glb", "collision": "visual"},
    {"name": "FenceProxy", "file": "FenceProxy.glb", "collision": "collision"}
  ]
}
```

Use 1–32 targets. Prop placement defaults to the origin with zero yaw. The `solid` mode is the default. It provides visible triangle collision for movement and shots. Use `visual` for scenery that should let both pass, or `collision` for an invisible blocking mesh. Terrain is always solid.

## Import and verify

Build the Switchyard Editor target first. Close the editor before running the commandlet. Run these commands from the project root in PowerShell.

```powershell
python .\Scripts\ImportAuthoredMap.py .\MyMaps\FoundryRange.json
.\Scripts\Invoke-AuthoredMap.ps1 Import .\MyMaps\FoundryRange.json
.\Scripts\Invoke-AuthoredMap.ps1 Verify .\MyMaps\FoundryRange.json
```

Python checks the recipe and GLB headers without opening Unreal. Import checks ground contact at the spawn points before saving. Verify loads the saved level in a fresh editor process and checks the mesh collision, placement, and spawn sockets again. The wrapper prints the log path on failure.

The importer saves `Content/LocalPlaytests/FoundryRange.umap` and its assets under `Content/LocalPlaytests/AuthoredMaps/FoundryRange`. A name already in use is refused. Give a new import a different name to keep both revisions, or remove the old map and its asset folder through Unreal's Content Browser before importing over that name.

Choose **Home → Location → Foundry Range**, then **Testing Grounds**, in a build containing the map. The usual Windows build cooks maps from this folder.
