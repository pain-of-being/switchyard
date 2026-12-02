# Custom map studies

**Iron Works** is a 1,200 × 880 m original freight yard with an open rail spine, staggered freight cover, two gantries and routes around the assembly sheds. The solid geometry uses mech-scale silhouettes. Track ties, road paint and facade trim are scenery.

**Ash Basin** is a 1,300 × 1,300 m field study built from public elevation data near Mount St. Helens. The terrain keeps the channels and ridges from the elevation crop. Three graded access roads and four leveled pads establish mech routes. The relay buildings serve as cover.

The build generates editable GLBs and the placement recipes in `Saved/CustomMapStudies`. To rebuild the GLBs, run these commands from the project root.

```powershell
python .\ArtSource\Maps\Custom\fetch.py
uv run --python 3.11 --with numpy --with pillow python .\ArtSource\Maps\Custom\build.py
```

Use the [authored map importer](../AuthoredMaps.md) with `Saved/CustomMapStudies/IronWorks/IronWorks.json` and `Saved/CustomMapStudies/AshBasin/AshBasin.json`. In the hangar, select **Iron Works** or **Ash Basin** under **Location**. Both levels use the existing arena lighting and training enemies.

The verified native study maps and dependencies follow the `Content/LocalPlaytests` directory layout under `Saved/CustomMapStudies/Native/LocalPlaytests`.

## Source credits

- Map services and data available from U.S. Geological Survey, National Geospatial Program. [3DEP bare-earth elevation service](https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer)
- CC0 scanned surface textures from Poly Haven. [Concrete](https://polyhaven.com/a/concrete) · [Rusty Metal Sheet](https://polyhaven.com/a/rusty_metal_sheet) · [Rocky Terrain](https://polyhaven.com/a/rocky_terrain)
