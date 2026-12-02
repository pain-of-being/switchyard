# Forest Colony ground materials

The seven terrain layers use Forest Colony’s archived colour cover and diffuse maps. Four photographic scans provide surface normals and roughness for sand, soil and rock. Both grass layers use the client’s detail maps. Each layer keeps its own material instance.

## Rebuild

The normal Forest Colony preparation and Unreal import run both tools. To regenerate the textures alone from an existing prepared world, run the following command at the project root with NumPy and Pillow available.

```text
python ArtSource/Maps/forest_ground.py "<client>/Game" Saved/NativeMaps2017/ForestColony2017
```

Preparation writes `Textures/T_FG_<Set>_NR.png` and `ForestGround.json` under that world. Downloaded scans and previews live under `Saved/ForestColonyArt/Scans` and `Saved/ForestColonyArt/Previews`. Use `--offline` to read the cache. When a scan is unavailable, the tool uses the client’s maps and records the reason. Add `--require-scans` to require every pinned input. The `--pin` command refreshes the source manifest from Poly Haven.

Each linear texture stores DirectX tangent normal X and Y in red and green, and roughness in blue. The material projects the scan at its measured real-world size. Roughness is centred on the donor layer’s shininess. Relief strength is scaled to keep boundaries between terrain layers subtle.

| Layer | Donor surface | Detail source | Tile width | RMS slope | Mean roughness |
| --- | --- | --- | ---: | ---: | ---: |
| Ground00 | forestcolony_beachsand_c | Aerial Beach 02 | 20 m | 0.13 | 0.89 |
| Ground01 | fc_grass_b | Client bump map | 25 m | 0.12 | 0.94 |
| Ground02 | forestcolony_soilwet_a | Coast Land Rocks 01 | 20 m | 0.20 | 0.83 |
| Ground03 | fc_grass_a | Client bump and specular maps | 13.3 m | 0.15 | 0.95 |
| Ground04 | fc_cliff_walls_a | Marble Cliff 03 | 5.75 m | 0.33 | 0.84 |
| Ground05 | fc_beachrock_a | Aerial Rocks 02 | 50 m | 0.30 | 0.79 |
| Ground06 | fc_biolum_sand_a | Aerial Beach 02 | 20 m | 0.13 | 0.89 |

The client assigns Ground06 a distinct gameplay surface and uses the same beach-sand artwork as Ground00. Low shading quality uses vertex normals and mean roughness. Medium samples the dominant projection. High and Epic blend three projections. Scan detail fades from 60 to 500 m from the eye. The coarser client maps fade from 40 to 220 m.

## Credits

The scans use the CC0 licence. The source manifest records asset dimensions, download locations and checksums. [Licence](https://polyhaven.com/license) · [Source manifest](Sources.json)

- Rob Tuytel photographed Aerial Beach 02 and Aerial Rocks 02. [Aerial Beach 02](https://polyhaven.com/a/aerial_beach_02) · [Aerial Rocks 02](https://polyhaven.com/a/aerial_rocks_02)
- Rob Tuytel photographed and processed Coast Land Rocks 01. Rico Cilliers tiled and adjusted it. [Coast Land Rocks 01](https://polyhaven.com/a/coast_land_rocks_01)
- Amal Kumar created Marble Cliff 03. [Marble Cliff 03](https://polyhaven.com/a/marble_cliff_03)
