# Pier 70 / Dogpatch

A terrain and street-layout prototype covering the San Francisco waterfront, Dogpatch, and part of Potrero Hill. The first playtest scales both horizontal axes by 1.18 and keeps all heights and mech dimensions at 1.00. The crop spans about 1.98 × 1.51 km at that scale. It uses 4 m terrain samples, 2,453 solid building shells, and five training targets.

Measured roof heights establish the solid shells. The street centerlines define surface ribbons. The bare-earth terrain beneath them supplies movement collision and grades. The first facade pass treats the machine shop and historic offices on 20th Street, adjacent shipyard sheds, and houses near Minnesota, Tennessee and 22nd Streets. Brick arches, sash windows, loading bays, painted siding, window bays, the machine-shop gable and road paint are visual geometry. Original solid shells still define cover. Piers, freeway decks, and street furniture remain future work. `Survey.json` records building clearances and which footprints received the facade kit.

## Rebuild and vary scale

Run these commands from the project root. The source snapshot and generated files stay under `Saved/Pier70`.

```powershell
uv run --python 3.11 --with pyproj python ArtSource/Maps/Pier70/fetch.py
uv run --python 3.11 --with numpy --with pillow --with pyproj --with 'shapely>=2.1' python ArtSource/Maps/Pier70/build.py --scale 1.18
.\Scripts\Invoke-AuthoredMap.ps1 -Action Import -Recipe .\Saved\Pier70\Prepared\Pier70.json
.\Scripts\Invoke-AuthoredMap.ps1 -Action Verify -Recipe .\Saved\Pier70\Prepared\Pier70.json
```

Use `--scale 1.0` for real horizontal dimensions. To keep both bakes in one project, give the generated recipe a distinct `name` before importing the second scale. The [authored map importer](../AuthoredMaps.md) checks for a clear landing before saving the level.

Use `fetch.py --surfaces-only` to add the scanned textures to a previously downloaded survey without refreshing the terrain or footprints. Bake an existing map revision in an otherwise empty Unreal project first. The importer checks that its destination is vacant.

## Source credits

- Map services and data available from U.S. Geological Survey, National Geospatial Program. [3DEP bare-earth elevation service](https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer)
- City and County of San Francisco. [Building footprints and height statistics](https://data.sf.gov/Geographic-Locations-and-Boundaries/Building-Footprints/ynuv-fyni) · [Street centerlines](https://data.sf.gov/Geographic-Locations-and-Boundaries/Streets-Active-and-Retired/3psu-pn9h/data)
- Facade references from the Port of San Francisco [Pier 70 preferred master plan](https://www.sfport.com/sites/default/files/FileCenter/Documents/120-8-6pier70summaryplan_export_web.pdf) and SF Planning [Dogpatch walking tour](https://default.sfplanning.org/Preservation/walking_tours/Walking_Tour_DOGPATCH.pdf).
- Poly Haven [CC0 textures](https://polyhaven.com/license). [Concrete](https://polyhaven.com/a/concrete), [Red Brick 03](https://polyhaven.com/a/red_brick_03), [Corrugated Iron 03](https://polyhaven.com/a/corrugated_iron_03), [Weathered Plank Siding](https://polyhaven.com/a/weathered_plank_siding), [Painted Plaster Wall](https://polyhaven.com/a/painted_plaster_wall), and [Asphalt 03](https://polyhaven.com/a/asphalt_03).
