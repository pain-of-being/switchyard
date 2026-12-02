# Forest Colony conifers

Run the map preparation first, then build the tree textures from its survey and the October 2017 client. Python requires NumPy and Pillow.

```powershell
python ArtSource/Maps/forest_foliage.py "$env:USERPROFILE\Downloads\Canyon-Network-2017\2017\Game" Saved/NativeMaps2017/ForestColony2017
```

The script writes `ForestFoliage.json` and seven `Textures/T_FF_*.png` files beside the prepared survey. It verifies the scan against `Sources.json` and reuses the files in `Saved/ForestColonyScenery/Foliage/Scans`. Use `--cache` for an alternative scan directory. `Scripts/ForestColonyFoliage.py` applies the finish to the existing 18 named tree material instances during the normal Forest material import.

The archived diffuse images, tints, cutout thresholds and UVs supply the visible needles and the colour of each tree. Six linear RGBA textures store the native tangent normal in RG, the gloss mask in B and the specular mask in A. Missing mask channels are neutral. The shared photographic bark tile stores normal XY, roughness and local luminance contrast. The scan repeats at approximately two metres on the large trunks. The narrower pine bark tiles fit one time around the donor UV patch.

Needles use the two-sided foliage shading model and each source material’s backlight colour. Needles use two texture samples and bark uses three. The photographic detail fades between 36 and 140 m. Native normal relief fades between 140 and 360 m. The wind uses each mesh’s local vertex position and its family’s radial anchor. Living needle tips can travel up to 3.2 cm, dead tips up to 1.4 cm, and movement fades between 85 and 180 m. Bark, low roots and the broken megatrees stay fixed.

## Credits

The *Pine Bark* scan is by Dimitrios Savva, published by Poly Haven under CC0. The 1K DirectX normal, roughness and diffuse images and their checksums are listed in `Sources.json`. [Pine Bark](https://polyhaven.com/a/pine_bark) · [CC0 license](https://polyhaven.com/license)

The native CGFs, needle atlases, bark maps and their original material attributes come from the privately installed October 2017 MechWarrior Online client. Prepared donor-derived maps live with the private playtest assets.
