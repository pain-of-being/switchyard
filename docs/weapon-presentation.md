# Switchyard weapon presentation

Open the Mech Lab with **L** to fit weapons in a new pilot's empty mounts. In the armed Timber Wolf Prime reference configuration, **1** fires both arm-mounted ER larges, **2** the paired ER mediums, **3** the left-torso pulse, **4** the machine guns and **5** both shoulder launchers. Backslash fires the alpha strike. **F6** repairs and rearms the current fit.

| Stable ID | Availability | Cockpit cue |
| --- | --- | --- |
| `ERLargeLaser` | Playable, Clan | Long fluted barrel, blue-white 1.25 s burn and a wide cut that cools on the struck plate or rock. |
| `ERMediumLaser` | Playable, Clan | Shorter green cutter with a narrower trace and a higher cutting voice. Paired arm recordings retain their own oscillator phase. |
| `ISSmallLaser`, `ISMediumLaser`, `ISLargeLaser` | Playable, Inner Sphere | The Standard profile gives the small a high electrical sizzle, the medium a cutting buzz and the large a low transformer thrum. Each has two spatial voices and a release following its 0.75, 0.90 or 1.00 s burn. |
| `MediumPulseLaser` | Playable, Clan | Compact stepped head with twin windings. The green pulse and softer return follow the attacks in the original recording. |
| `ClanLargePulseLaser` | Timber Wolf with the local large pulse pack | The 1.09 s burn uses a green beam. The authored recording accelerates through six pulses. |
| `LargePulseLaser` | Victor with the local large pulse pack | The 0.67 s burn uses a blue beam. The authored recording has four evenly spaced pulses. |
| `MachineGun` | Playable, Clan | Three-barrel cluster, bolt and feed noise on each round, amber tracers and small contact sparks. |
| `LRM20` | Playable, Clan | Two missiles per volley, each with its own tube, igniter, wake and arrival. The shoulder has 20 mouths. A 15- or six-mouth donor cassette cycles its available tubes through the full salvo. |
| `GaussRifle` | Playable, Timber Wolf | Six illuminated coil stations, a 0.75 s rising charge, a sustained bank tone and a blue-white tracer behind the metal slug. A cancelled charge vents. Armor rings and throws hot spall. Stone produces a lower crack, chips and dust. |
| `PPC` | Playable, Dragon Slayer | A blue electrical bolt, a single discharge and a branching armor strike. Earth throws a shorter flash and dust. The coils discharge at the barrel with a blue-white flash, arc tongues and sparks, and a blue light pulse. The shot is a hard arc crack and a falling electrical rip, with no kick. |
| `ISERPPC` | Playable, Inner Sphere energy mounts | Uses the standard PPC discharge, bolt and impact. The 1.4.343.0 ER model fires at 2,400 m/s and deals 10 damage from the muzzle through 810 m, falling linearly to zero at 1,620 m. |
| `ISGaussRifle` | Playable, Dragon Slayer | The gauge below the sight tracks winding, full charge and the remaining hold window. A bright tip and expanding shock front outline the slug. |
| `ISMediumPulseLaser` | Playable, Dragon Slayer | Each burn has three visible green pulses and three resonant attacks. The stock right torso fires a pair. |
| `ISSRM6` | Playable, Dragon Slayer | Individual launches from the six left-torso tubes. |
| `AutoCannon5` | Playable, Dragon Slayer | 5-inch cannon report with breech cycling, forward blast and muzzle-brake flash, cordite smoke, and a bright amber-white tracer behind the shell. Firing kicks the cockpit in proportion to the shell's impulse. The shell has its own armor and ground strikes. |
| `AutoCannon10` | Playable, Centurion stock and compatible ballistic mounts | A deep report, spent case and powered rammer accompany a broad tracer and cockpit recoil. On the final shell the breech stays open. Armor rings and sheds fragments, while ground strikes throw dirt and stones. |
| `UltraAutoCannon10` | Clan UAC/10 | Long slotted shroud and side feed. The mounted mesh uses the donor exit. Each trigger fires three shells 0.11 seconds apart. |

The dorsal AMS on the TBR-C left torso intercepts missiles automatically. The Timber Wolf and Victor use their respective Clan and Inner Sphere weapon profiles. The HUD confirms hits visually. PPC, Gauss and missile impact sounds originate on the surface struck. Beam intensity falls with distance along the traced segment, using the fitted weapon’s optimal and maximum ranges.

On October 2017 Canyon Network, `-RangeSmoke -RangeBeamSides` fires the two stock arm pairs at terrain and at a selected mech. With `-RangeShots=<directory>`, it saves the clear and firing views for each pair. The Windows package check compares the pixels along each arm’s projected beam path.

## Replaying the take

Run this from the extracted Windows build with a Windows audio output device active.

```powershell
.\MechPrototype.exe -RangeWeaponShowcase -AudioMixer -AllowAudio -windowed -ForceRes -ResX=1280 -ResY=720
```

The preview opens the Lab, fits a single Clan ER large on the left arm, then moves it to the outer high shoulder of the right TBR-M three-energy pod. It returns to the armed Prime reference fit for grouped fire, locks the 300 m target for the alpha strike, and fits the Gauss preview to an empty right ballistic arm. The showcase uses an isolated in-memory fit and exits after the final contact. The recording retains the pilot’s listening position through the exterior camera cuts. The armor shot uses a quarter-speed tracking camera during the Gauss flight. The second discharge into the canyon plays at normal speed.

To capture the same take, add `-RangeWeaponFrames -RangeShots="C:\Captures\Switchyard-Take"`. The game writes the rendered frames, their timestamps, and its simultaneous 48 kHz stereo master. Run `python Scripts/EncodeWeaponShowcase.py <take-directory> <output.mp4>` with FFmpeg and libass available.

## Sources and mounting

| Editable source | Contents |
| --- | --- |
| `ArtSource/Weapons/build_weapons.py`, `ArtSource/Weapons/Weapons.glb` | Blender authoring and glTF for the five playable models, donor rack faces, Gauss, autocannon and AMS. |
| `ArtSource/Chassis/TimberWolf.blend`, `ArtSource/Chassis/timberwolf_upper.py` | Chassis, arm sleeves and upper housings. `build_chassis.py` assembles the rig and `export_layout.cpp` supplies the physical port coordinates. |
| `ArtSource/Audio/generate.py` | Original laser, pulse, MG, launcher and impact synthesis. Use `--lasers-only` or `--ordnance-only` for a partial render. |
| `ArtSource/Audio/gauss_audio.py` | Original Gauss charge, periodic one-second hold and fizzle. The rendered weapon sources in this directory are mono PCM at 48 kHz. |
| `Scripts/ImportWeaponMeshes.py`, `Scripts/ImportRangeArt.py` | Native mesh and sound import. The range art importer accepts `-OrdnanceAudioOnly`. Runtime assets live in `Content/Switchyard/Weapons` and `Content/Switchyard/Audio`. |
| `ArtSource/Audio/presentation_weapons.py` | Seven original mono voices for PPC, IS medium pulse, and Gauss fire and contact. |
| `ArtSource/Audio/ac5_audio.py` | The AC/5 report and its armor and ground strikes. The default `punch` voice and the optional `--voice heavy` variant both include the breech cycle. Reimport these three waves with `-OrdnanceAudioOnly -AC5Only`. |
| `ArtSource/Audio/ac10_audio.py`, `is_lasers_audio.py` | Generate the four AC/10 sounds and six standard IS laser sounds. `Scripts/ImportWeaponAudio.py` imports these one-shots. `ArtSource/Audio/listen_cut.py` makes the stereo comparison. |
| `ArtSource/Audio/presentation_large_pulse.py` | Synthesizes both large pulse recordings at 48 kHz. Use `-LaserAudioOnly` to import them and `-AuthoredAudio` to hear them in the cockpit. Normal play uses the October recordings. |
| `ArtSource/Audio/mix_classic_weapons.py`, `mix_classic_footsteps.py` | Local 2017 mixes. The former renders to `Saved/ClassicWeapons2017/Waves`. The latter makes sand and rock variants in `Saved/PresentationAudio2017/Waves` from the shipped soft ground contacts. Each bank records sources in `Voices.json`. Use `-PresentationAudioOnly` to import this set. |
| `Scripts/ImportImpactFX.py` | The beam-core material, cooling surface marks, and instanced projectile and impact sprites. |
| `Source/MechPrototype/WeaponDefinitions.h` | Stable IDs, faction profiles, geometry, sound names, beam widths, pulse cadence and mark lifetimes. |
| `Source/MechPrototype/TimberWolfBallisticFits.h` | Weapon-specific offsets from the machine-gun tip on each arm and torso ballistic station. |

All native meshes use centimeters, +X forward and +Z up. The local origin is the attachment seat. The chassis resolver returns a reference firing **tip**, or the mouth-grid center on a rack. The shared fitting transform adds the current weapon’s tip offset in the posed station basis and subtracts the mesh’s native `Exit` once. Beams, their voices, MG tracers and Gauss slugs start at `Exit`. Individual missiles and their launches use `Tube_00` onward. A mark on a moving part retains the struck component and joint. A refit clears marks from exchanged modules.

The eight rack faces carry separate left and right launch sequences for the shoulder, 15-tube, side six-tube and inner six-tube stations. Their 94 mouths follow the individual native firing helpers. The flight model uses the 1.62 m length measured on the original LRM projectile. Its fins open clear of the tube.

### Heavy ballistic fitting

The donor’s `timberwolf-hardpoints.xml` assigns each named arm and lower-torso gun its own firing helper. On the upper TBR-N torso port it assigns `lbx5_bh2` to Gauss and `uac5_bh2` to UAC/10. The chin uses the generic ballistic helper. The table gives forward reach beyond the machine gun in Switchyard centimeters. The fitting data also includes the measured lateral and vertical shifts for each side.

| Station | Gauss | UAC/10 |
| --- | ---: | ---: |
| Forward forearm | +141.47 cm | +258.77 cm |
| Lower side torso | +157.88 cm | +233.52 cm |
| Upper side torso | +95.94 cm | +242.94 cm |

The collars and keyed sleeves seat in the arm and torso housings. The smallest vertical gap between complete meshes is 11.72 cm with UAC/10 below Gauss. The Gauss capacitors and UAC feed sit alongside the bore.

To reproduce the fitting inspection in a Windows build, use an empty folder for the isolated pilot profile and an existing folder for the screenshots.

```powershell
.\MechPrototype.exe -RangeMechLabSmoke -UseFixedTimeStep -fps=60 -windowed -ResX=1280 -ResY=720 "-userdir=C:\Captures\HeavyFitProfile" "-RangeShots=C:\Captures\HeavyFit"
```

The inspection fits both forearms and both TBR-N torso pairs. It checks matching heavy pairs, both mixed orders, and each heavy above and below an MG. Each shot origin must clear the chassis. `HeavyFit-GaussLower.png` and `HeavyFit-GaussUpper.png` record the right torso from the same camera.

## Clan Gauss fitting and firing

`RangeGaussPreview.cpp` exercises charge, full-charge hold, accepted release and cancellation. It sweeps each flight segment to its first real contact and sends it to `RangeImpactFXComponent.cpp`. The preview owns no damage, ammunition or heat.

The Dragon Slayer’s playable Inner Sphere Gauss uses its installed arsenal charge, hold, release and cancellation events. An accepted release starts a swept projectile at the fitted muzzle. Its first contact drives damage, sound and the visible strike. The Timber Wolf uses the same charge controls at its fitted ballistic hardpoints. The 12-ton Clan rifle takes one round per charged release from a 10-round, one-ton Clan bin. It deals 15 damage through 660 m and falls linearly to zero at 1,320 m. Its projectile travels at 2,000 m/s. Hold for 0.75 s, then release within two seconds. Fast Fire reduces its five-second base recycle to 4.75 s.

## Donald Trump weapon audio

The 30 October roster additions have 14 firing voices and two short contact sounds on the Donald Trump track. The light and heavy machine guns use clipped vocal attacks. The RAC/2 and RAC/5 play short “bing” and “bong” syllables at the gun's firing cadence. LB-X 2/5/10/20 use “Nope,” “Wrong,” “Large” and “Yuge.” TAG says “Excuse me,” and a NARC launch says “I’ve been watching you.” Artemis LRMs, Artemis SRMs, ATMs and the MRM 40 each speak once per rack discharge.

Run `ArtSource/Audio/trump_sound_pack.py --october-only` with the existing recordings in `Saved/TrumpSoundPack/Sources` to produce the WAVs, source-cut manifest and `OctoberWeapons-Preview.wav`. The Unreal import accepts `-TrumpOctoberOnly` to update these cues independently.

## Credits

Switchyard weapon geometry, synthesis, procedural effects and authored laser recordings are original to the project. The shared chassis finish uses **Rusty Metal 02** by Rob Tuytel, released under CC0. Terrain photography visible in the take is credited with its authors, source URLs and licenses in `ArtSource/Range/Sources.json` and in the package’s `ArtCredits.txt`. [Rusty Metal 02](https://polyhaven.com/a/rusty_metal_02)
