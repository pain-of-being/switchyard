# Forest Colony (2017)

The local port uses the combat level in the October 19, 2017 Windows client. Its native terrain, roads, conifers, colony structures, vehicle-sized culverts, flowing water sheets and mission placements use one coordinate frame. The original heightfield covers 8,192 m per side on a 2 m grid. In Unreal centimetres the frame is `100 × (north − 4096, east − 4096, height − 133)`.

Forest Colony is playable from the hangar's Location menu when the port is installed. The hosted playtest uses October Canyon. The remaining decal and shoreline work below is deferred with map expansion. [Development status](../../docs/development-status.md) · [Master TODO](../../MASTER_TODO.MD.txt)

## Build the local world

In a PowerShell session at the project root, point `$game` to the preserved client’s `Game` folder. Build the project’s UE 5.8.4 Editor target so its arena can serialize per-map settings, then prepare, import and verify the world.

```powershell
$game = "$env:USERPROFILE\Downloads\Canyon-Network-2017\2017\Game"
uv run --python 3.11 --with numpy --with pillow python ArtSource/Maps/prepare.py $game forestcolony
.\Scripts\Invoke-2017Map.ps1 -Action Import -World ForestColony2017
.\Scripts\Invoke-2017Map.ps1 -Action Verify -World ForestColony2017
```

Preparation checks the level against [the October catalogue](October2017.json). Source geometry, textures and the survey go under `Saved/NativeMaps2017/ForestColony2017`. Unreal writes `Content/LocalPlaytests/ForestColony2017.umap` and its dependencies under `Content/LocalPlaytests/Maps2017/ForestColony2017`. Original client assets stay in these local, ignored directories. Ground scan sources and credits are in [ForestGround/Sources.json](ForestGround/Sources.json).

The 64 terrain tiles use Nanite with a full-triangle fallback for collision and SM5. The survey checks all 152 team landings, eight training targets, original object transforms, the river crossing and three firing lanes from the Timber Wolf eye. Eleven Incursion insertion markers sit below the original ground. Their original transforms are retained as `Source_` sockets, and the deployment sockets sit on the surface. The highest marker is 101.4 m above its landing, so the deployment trace extends to the surveyed lower bound. At three locations, a standing Timber Wolf overlaps a tree trunk. Nine team markers share those locations. Their separate `Landing_` sockets move the standing position 20 cm, 102 cm or 171 cm sideways, while retaining each source heading. The seven ground materials retain the original cover colours. The 09:48 mission supplies the sunlight, fog and beach light probe.

The native road ribbons span 36.5 km. The importer places 431 visible deferred decals using their archived colour and alpha. Fifteen forward-rendered decal cards, one terrain projector and the decal detail normals still need matching. Water and waterfall sheets use the source flow rates. The waterfall mist and splashes use the original three sprite atlases and placement data. A material draws up to eight live sprites per emitter layer. Water still needs the donor’s painted edge blend on the three main rivers and six waterfall triangles. The local material uses white vertex alpha where the exported meshes lack that channel. The trees use their intact poses and source collision proxies. Those hidden proxies omit mesh distance fields and Lumen cards. The local training session uses the archived drop points and targets.

Planted feet select sand, soil, rock or water. The crossing uses the actual surface elevation, so the concrete deck sounds dry while the riverbed underneath sounds wet.

After changing scenery, `-Action Import -Stage scenery` reuses the saved terrain meshes. `-Stage collision` rebuilds the separated proxy files. Use the full import for changes to the terrain geometry.

## Water surfaces

The seven sheltered water areas and the open coast use Forest Colony’s original depth, tint and light. Their surface mixes the original wave normal with the authored Canyon lake ripple pattern. The pattern repeats every 45 m in shelter and 105 m on the coast. The dominant crests are roughly 1.5 m and 3.4 m apart. Surface motion follows the mission wind and softens where the actual riverbed or shore is close to the surface. The Forest importer reads the existing source image into its own texture package. [Editable ripple source](../Canyon/lake_ripples.py)

The five river and waterfall materials sample their original surface normals at the same coordinates and time as their foam. Painted whitewater and steep faces have rougher, less reflective highlights. The original foam coverage and mist placement still define the shape of each fall.

From an existing Forest import, rebuild the water surfaces with the following command.

```powershell
.\Scripts\Invoke-2017Map.ps1 -Action Import -World ForestColony2017 -Stage forest-water
```

## Conifers and exposed rock

The conifer materials keep the 2017 needle masks and add two-sided light transmission. Branch motion fades out between 85 and 180 m and stays anchored at each species’ trunk. A 2 m pine-bark scan adds close-up relief to the original painted trunks. Four scenery slots cover the dry, mossy and wet cliff walls and the boulders. They combine the original crack normals or gloss with a 5.748 m rock scan. These finishes are assigned to the existing meshes. [Tree material sources](ForestFoliage/Sources.json) · [Rock material sources](ForestCliffs/Sources.json)

The 16 visible conifer components reuse their shadow maps while their needles sway. The cached shadows follow the trees’ fixed forms. This keeps small needle movements from redrawing distant forest shadows every frame.

For a material-only iteration on an already imported world, regenerate the two texture sets from the same local client and update the existing slots. The preset also imports any changed packed textures.

```powershell
$world = 'Saved/NativeMaps2017/ForestColony2017'
uv run --python 3.11 --with numpy --with pillow python ArtSource/Maps/forest_foliage.py $game $world
uv run --python 3.11 --with numpy --with pillow python ArtSource/Maps/forest_cliffs.py $game $world
.\Scripts\Invoke-2017Map.ps1 -Action Import -World ForestColony2017 -Stage forest-details
```

## Play

Run `Launch-Playtest.cmd`, open **Home → Location**, choose **Forest Colony (2017)**, and press **Testing Grounds**. The standard Win64 cook includes the installed Forest Colony world alongside Canyon Network. The project launcher can also open Forest Colony directly in that build.

```powershell
.\Scripts\Launch-Playtest.ps1 -ExecutablePath $gameExe -ArgumentLine '/Game/LocalPlaytests/ForestColony2017 -SkipHangar'
```

## Cargo wreck

The wreck has a 2K painted hull atlas with staggered steel plates, welds, a chipped shipyard stripe and rust runoff. Cargo finishes preserve the container stencils and lift the faded colours so loose containers read separately from the hold. Doors, torn interior panels and cargo ribs use the archived tangent normals. Both halves of the ship and their debris reuse the existing meshes and collision.

To refresh just the wreck in an installed Forest Colony world, use the same client folder as the full import.

```powershell
uv run --python 3.11 --with numpy --with pillow python ArtSource/Maps/forest_wreck.py $game Saved/NativeMaps2017/ForestColony2017
.\Scripts\Invoke-2017Map.ps1 -Action Import -World ForestColony2017 -Stage forest-wreck
```
