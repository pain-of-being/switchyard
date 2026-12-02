# Canyon DX12 and Shader Model 6 implementation plan

**Status on November 22, 2026.** The ordinary full Canyon build uses DX12/SM6 on supported PCs with software Lumen, virtual shadows, the scanned western cliff and the detailed riverbank. DX11 recovery and Vulkan remain available. Canyon's lake, river and oil now use revised ripple patterns. The remaining release work is to measure the desktop tiers below and confirm frame time and target readability during a live fight. [Current game status](development-status.md) · [Master TODO](../MASTER_TODO.MD.txt)

The numbered steps below record the original rollout, its measurements and the desktop qualification criteria. The [illustrated visual roadmap](canyon-visual-roadmap.pdf) preserves the November 21 reference views.

The project pins Unreal Engine 5.8.4. Before this migration the Windows build defaulted to DX11, a forced DX12 launch selected the engine’s inherited `PCD3D_SM5` target, and the menu probed only SM5 support. The comparison uses the original Canyon lighting and geometry. [Engine configuration](../Config/DefaultEngine.ini) · [Renderer selection](../Source/MechPrototype/RangeVideoSettings.cpp)

**Private candidate, November 21, 2026.** The packaged Canyon build `Canyon-SM6-20261121T192021Z` reached the cockpit on D3D12/SM6, D3D12/SM5, D3D11/SM5 and Vulkan/SM5 on an Intel Arc B390. All four passed the cockpit and laser checks. The image suite passed 60 captures at 1600×900 and 30 matched D3D11/SM5 and D3D12/SM6 captures at 2560×1440. Nineteen settings checks covered saved choices, explicit overrides and a package with only SM5 data. A separate five-launch test verified normal SM6 startup, a profile lock held by a simulated concurrent launch, a one-time DX11 override, recovery from a simulated interrupted startup and a subsequent DX11 restart. The private candidate offers **DirectX 12 (SM6)** in Graphics. The desktop RTX targets remain performance measurements for the Balanced, High and Max presets. [Packaged renderer tests](../Scripts/Test-CanyonRenderers.ps1) · [Startup recovery test](../Scripts/Test-RendererRecovery.ps1)

## 1. Prove SM6 in an isolated Windows package

- Add `+D3D12TargetedShaderFormats=PCD3D_SM6` under Windows target settings. Keep D3D12/SM5 for the comparison cook and retain the existing DX11 and Vulkan targets. Use the current lighting, shadows, geometry, TAA and fixed exposure.
- Have the primary Cook package into `Saved/DX12Candidates` using `Scripts/Windows.ps1 -Action Package -ArtifactDirectory .\Saved\DX12Candidates`. Launch the extracted candidate through `Scripts/Launch-Playtest.ps1 -ExecutablePath` with its exact executable and pass flags via `-ArgumentLine`. The ordinary launcher discovers packages under `Artifacts` and can fall back to the editor. Record the executable path and manifest build ID with each result. [Packaging](../Scripts/Windows.ps1) · [Playtest launcher](../Scripts/Launch-Playtest.ps1)
- Run the same package with `-d3d11 -sm5`, `-d3d12 -sm5`, `-d3d12 -sm6` and `-vulkan`. The first pair isolates the API change. The two DX12 runs isolate the shader model change. Add a packaged smoke check that opens Canyon and asserts both the active API and actual shader platform. The DX12/SM6 run must report **D3D12 and `PCD3D_SM6`**, enter the cockpit and render terrain, water, HUD and weapon effects correctly. [Graphics fixture](../Source/MechPrototype/RangeGraphicsFixture.cpp)

## 2. Make the normal launch and recovery work

- Make the menu distinguish DX12 availability from the SM6 shader format and adapter support. Report the active API and shader model after restart. Check Nanite and virtual shadow map requirements, including SM6.6 atomics, before offering those features. Probe hardware ray tracing separately. [Epic’s rendering feature requirements](https://dev.epicgames.com/documentation/en-us/unreal-engine/hardware-and-software-specifications-for-unreal-engine)
- Extend the existing settings test with fresh profiles and saved DX11, DX12 and Vulkan choices, including a saved `PreferredFeatureLevel=sm5`. On a supported PC, select the modern path, quit, then launch without flags and verify `PCD3D_SM6`. Honor explicit renderer overrides for that run and preserve other preferences and loadouts. [Video settings tests](../Scripts/Test-VideoSettings.ps1)
- Exercise recovery before the menu opens. Simulate an unsupported or failed SM6 startup and verify that the next safe launch reaches Canyon on DX11/SM5 without repeating the failure. Test a manual `-d3d11 -sm5` rescue too. After using a modern preset, restart on each legacy backend and verify its shadows, reflections and saved settings.

## 3. Establish the visual and performance baseline

Keep the existing 1600×900 cockpit, close and medium captures. Add 2560×1440 by scaling the landmark rectangles with the viewport. At 07:15 with a fixed lens and exposure, compare the bridge silhouette, terrain normals, lake sheen, cockpit glass, HUD and thermal view across the four runs. Apply the existing image comparisons to matched feature settings. [Canyon graphics checks](../Scripts/Test-CanyonGraphics.py)

For timing, drive the same uncapped route from the western cliff, under the bridge and along the river in cockpit and chase views. Watch the arch’s reflection as the arch leaves the camera frame, then track a target against the bank. Include a moving ’Mech shadow and the first firing of each equipped weapon. For each configuration, run once with cold pipeline caches and three times warm. Disable VSync, frame generation, fixed stepping and screenshot capture. Log the build, GPU, driver, internal and output resolutions, and reconstruction mode. Record game-thread, render-thread and GPU times, median, p95 and p99 frame time, worst hitch, and video memory use versus budget. Trace repeatable spikes over 33.3 ms and check pipeline state object (PSO) precaching on the first shot. [Epic’s PSO precaching guide](https://dev.epicgames.com/documentation/en-us/unreal-engine/pso-precaching-for-unreal-engine)

| Desktop test card | Proposed preset | Working acceptance target |
| --- | --- | --- |
| RTX 5060 | Balanced | 1440p output, 60 rendered fps, p95 frame time ≤16.67 ms |
| RTX 5070 | High | Same target with the higher-quality features that pass the route tests |
| RTX 5080-class | Max candidate | Same target with the full selected feature set. Qualify on hardware before naming a minimum card. |

The Arc B390 covers compatibility. In the private SM6 build, a 20-second stationary capture at 2560×1440 returned GPU times for all 681 measured frames. The engine confirmed the requested Skirmish B Bravo 4 drop, about 450 m from the western bridge. Use the same drop for the desktop drives. The frame-time collector stores the game log, raw CSV, and median and tail timings alongside each run. The 5060, 5070 and Max targets still need desktop measurements. [Canyon frame-time collector](../Scripts/Measure-CanyonFrameTimes.ps1)

For the private Windows Development package, `Measure-Canyon-RTX.cmd` starts the desktop series with a new game profile and reuses it for three repeat drives. Two actual packaged Arc launches verified that the portable collector kept separate captures for successive runs on the same profile. Each report includes per-frame timing, local video memory use and budget, and available PSO events. Record the driver cache state as unknown. The Arc log loaded the cooked SM6 shaders and found no bundled stable PSO cache. All 32 first-encounter PSO events in the 20-second stationary test occurred during startup. First firing and traversal still need a driven measurement.

The default launcher opens the full game in the hangar. It selects the highest-fidelity complete Canyon build under `Artifacts`, then uses the embedded build time to choose between builds with the same lighting, shadows and terrain detail. New Windows profiles use DX12/SM6 on supported PCs. A saved renderer choice or command-line override takes precedence. [Default launcher](../Launch-Playtest.cmd)

On November 21, 2026, the no-argument launcher opened build `0.8.0 / 05bd2845b117` on the Arc B390 using DX12/SM6. Canyon ran with software Lumen lighting and reflections, virtual shadow maps, the scanned western cliff and the 19.2 m riverbank. The packaged drive verified all 128 team spawns. An interrupted first launch recovered on DX11, and a separate test confirmed automatic DX11 selection when the adapter rejected DX12. [Renderer recovery check](../Scripts/Test-RendererRecovery.ps1) · [Launcher selection check](../Scripts/Test-PlaytestLauncher.ps1)

### November 22 playtest on the Arc B390

Build `0eba1478e4aa` ran Canyon at 2560×1600 using DX12/SM6, TAA, software Lumen and Epic textures. The six-view route averaged 32.1 FPS on Epic at native resolution, 33.2 with High shadows alone and 40.8 with High shadows and 75% render scale (1920×1200 internally). At the western bridge, the median GPU frame took 28.9 ms and the game thread took 2.7 ms.

From the parked Timber Wolf at Skirmish B Bravo 4, changing only reflections from Epic to High raised native-resolution performance from 26.3 to 32.4 FPS. Lumen reflections fell from 6.5 to 2.1 ms. High shadows and 75% scale averaged 44.2 FPS with a 23.9 ms p95 frame time. A separate native-resolution trial excluding non-Nanite meshes from coarse shadow pages averaged 32.3 FPS and still logged a shadow marking queue overflow.

The instrumented runs wrote their results and reported a shutdown error. An ordinary Epic benchmark repeat exited cleanly at 31.7 FPS. Full per-view results and logs are local under `Saved/CanyonBenchmarks/PerfReview-49341241`.

### Gameplay reflection budget

High and Epic trace Lumen reflections at half the width and height of the main view on supported renderers. Epic retains its five-sample reconstruction. Cinematic traces at full resolution for close water and reflective surfaces. World resolution and HUD resolution are independent of this change. [Project scalability settings](../Config/DefaultScalability.ini)

At 2560×1600 on the Arc B390, alternating only the reflection trace resolution in one running scene reduced median GPU time from 31.8 to 30.6 ms in the cockpit and from 32.8 to 30.1 ms at Kappa Lake. The close dry-ground view gained about 0.2 ms. In matched frames, the main visible difference was softer ripple highlights. Fewer than 0.1% of cockpit pixels and 3.5% of lake-view pixels changed by at least eight brightness levels out of 255. Raw timings and the three paired shots are under `Saved/CanyonBenchmarks/GameplayRendering`.

The 4.4× cockpit scope renders its second camera while the optic panel is visible. Opening Help or the battle grid, or hiding the HUD, suspends that camera. Bringing the panel back refreshes the scope immediately. The handling check exercises those transitions and both main zoom levels.

The next rendering test is a moving two-player fight at native resolution. Track a mech across the riverbank, record the first volley and inspect individual shadow casters where the virtual-shadow queue overflows. Compare tail frame times and server hit confirmations on the same exchange.

## 4. Decide which features pay off in Canyon

Use the western-bridge cliff and a roughly 20 m riverbank section for each comparison. The existing 29,564-triangle rock scan improved the cliff silhouette in an editor trial. The wet-material trial left a straight shoreline visible. Put that cliff, an irregular bank edge and a shallow shelf in the test package before judging rendering features. Keep conventional mesh LODs for comparison and fallback.

| Trial order | What decides it |
| --- | --- |
| 1. Nanite and virtual shadow maps | Capture the same geometry with each feature off and on independently, then together. Inspect the cliff in motion, contact under the arch and shadow cost as a ’Mech crosses it. Repeat the cliff’s 63-ray collision grid, compare simple and triangle hits with the visible surface, and drive the Timber Wolf and Victor through the route. |
| 2. Lumen GI, then reflections | First test software Lumen with mesh distance fields. Judge bounce under the arch and target readability against the bank. Then add reflections and pan past the lake. The water material already adds probe reflections through emissive. Compare that contribution on and off to avoid doubling the sheen. Trial hardware ray tracing separately on High and Max. [Water material importer](../Scripts/ImportRetailWater.py) · [Epic’s Lumen performance guide](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-performance-guide-for-unreal-engine) |
| 3. Surface detail, effects and reconstruction | Add wetness by bank height, exposed gravel and seated rubble. Then test dust, wet footfalls and jet wash against target visibility and first-use hitches. Compare TSR with a compatible DLSS Super Resolution integration at matched internal and output resolutions. Review cockpit HUD and reticle clarity in motion. |

**Western cliff result.** The private build initially fell back to a conventional mesh because the rock material lacked its Nanite usage permutation. After the material fix, the two Nanite runs used the mesh’s 478-cluster Nanite resource. Each of the four runs logged the shadow method used by the morning sun. Camera positions and all 63 collision rays matched. Across nine cockpit frames, switching the same 29,564-triangle rock to Nanite changed fewer than 0.5% of pixels by at least eight levels in any color channel. Switching to virtual shadows changed 3.7–4.7% by that measure. Keep the conventional mesh as a reference. Test denser authored geometry and moving shadows under the arch before choosing a preset.

**Bridge and lake lighting result.** Sixteen packaged SM6 captures compared the two views. The lighting trial used software Lumen with mesh distance fields and kept hardware ray tracing off. Building distance fields also activated distance-field ambient occlusion in the initial non-Lumen control, which darkened the canyon floor. With that occlusion off to match the shipped settings, switching on Lumen GI changed 38.4% of the bridge frame and 37.6% of the lake frame by more than eight luminance levels. Adding Lumen reflections on top of GI at the bridge made little visible difference. On the lake, adding reflections changed 23.4% of the image by that measure and brought the cliffs into the water. Removing the material’s existing reflection probe then changed 51.0%. Compare the water with that probe disabled during the desktop drive, including as the arch leaves the screen.

**Riverbank result.** The 19.2 m pilot breaks up the repeated triangular edge of the foreground spit while using the existing Canyon ground material. The packaged before-and-after drive produced 48 positions at 2560×1440 with zero camera or chassis drift. All 6,205 physics rays agreed between simple and triangle collision, and separate game simulations carried the Timber Wolf and Victor across the waterline. The original bank outside this short section still shows its stepped contour.

## 5. Ship the measured presets and expand the art pass

For each desktop tier, keep the features that deliver a visible gain on the route within its measured budget. Save one matched before-and-after clip and one timing table per qualified tier. If a tier misses, use the individual trial timings to reduce its most expensive feature and rerun the same route. A card without a hardware run retains candidate status.

Have the primary Cook ship the qualified presets. Repeat the default-launch and legacy recovery checks with the new content installed. Then expand the approved cliff, shore, lighting and effects work to the rest of Canyon.
