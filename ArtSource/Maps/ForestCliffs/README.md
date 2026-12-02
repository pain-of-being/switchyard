# Forest Colony cliff materials

The four original scenery slots cover the dry, mossy and wet `fc_cliff_walls_a` faces and the `fc_cliff_boulder` family. The packaged static meshes reference these slots for every instance of a given rock.

## Rebuild

Run the commands in the [Forest Colony guide](../ForestColony.md) to prepare the map from the October 2017 client. To refresh only the cliff inputs, run the following from the project root.

```powershell
uv run --python 3.11 --with numpy --with pillow python ArtSource/Maps/forest_cliffs.py $game Saved/NativeMaps2017/ForestColony2017
```

The script writes `ForestCliffs.json` and three `Textures/T_FC_Cliff*.png` files beside the map survey. The manifest records each material slot, the archive paths and hashes for its inputs, and the settings for the Unreal material instance. Use `--offline` for a populated local scan cache. The optional `--cameras` switch also measures texel density and traces review sightlines, then writes them to `Saved/ForestColonyArt/Cliffs/Evidence.json`.

The `forest-details` Unreal import stage assigns `M_ForestCliff` to dry rock, wet rock and boulders, and `M_ForestCliffMoss` to the moss slot. The terrain tiles have their own materials. [Ground sources](../ForestGround/Sources.json)

## Surface treatment

The 512-pixel native normal map follows the cracks painted into the source diffuse texture. A 2K scan supplies smaller relief at its photographed size of 5.748 m per tile. It projects in world space so stretching or rotating a cliff instance preserves the scale of the detail. The bedding stays level.

Original diffuse alpha supplies gloss. The material converts the native shininess to average roughness values of 0.83 for dry rock and boulders, 0.69 for moss and 0.60 for wet stone. The relief and roughness variation fade between 80 and 600 m. The moss slot blends the native moss texture onto upward-facing rock using the donor’s falloff and factor. This approximates the original shader. The other three slots retain the moss painted into their diffuse maps. Their additional donor blend would require vertex colours.

Low shading quality uses the vertex normal and the original gloss. Medium adds the native normal and one projection of the scan. High and Epic blend three projections. The wet and dry slots share the same master material.

| Generated texture | Contents |
| --- | --- |
| `T_FC_CliffRock_NR` | Linear DirectX normal XY and roughness variation from the physical scan |
| `T_FC_CliffStrata_NR` | Linear normal XY from the original cliff |
| `T_FC_CliffMoss_C` | Native sRGB moss colour and gloss alpha |

The external scan is *Marble Cliff 03* by Amal Kumar, published by Poly Haven under CC0. The pinned downloads and checksums are in the sources file. [Scan](https://polyhaven.com/a/marble_cliff_03) · [License](https://polyhaven.com/license) · [Sources](Sources.json)
