# Canyon Network 2017 AI Pilot & Team Training

Switchyard's tactical AI pilot (`CanyonAI2017`) trains a single loadout- and lance-conditioned policy (`MLP` actor + centralized value critic) over humanized pilot controls (`MechBot::FCommand`) scoped to **October 2017 Canyon Network**.

The training branch includes a comparison of TorchRL and native feed-forward pilots against the same scripted opponents, a replayable match, and a 2v2 study of when pilots attempt a ridge volley. [Experiment results and reproduction commands](canyon-torchrl-training.md)

## Playing a Canyon team battle

Open `Launch-Playtest.cmd` and find **Canyon Skirmish** on the hangar Home page. Choose **Play 2v2** or **Play 8v8** to deploy in your selected bay mech with its saved loadout and weapon groups. **Watch 2v2** and **Watch 8v8** put every seat under AI control and start you in the free camera.

Both team sizes use the same pilot controller on both sides. The 2v2 AI seats fly Dragon Slayers with a Gauss rifle and two PPCs. The 8v8 draws a mixed roster, with two of each weight class per side before the player takes a seat. Eligible Victors use the learned hold, peek or trade decision at covered positions. Each team starts at its own authored Canyon Skirmish drop markers. The seed selects a lance for 2v2 or two lances for 8v8. **Repeat last 2v2 seed** repeats the starting draw. Elimination ends a match early. At ten minutes, survivors decide the result, then enemy damage with a 15-point draw margin.

**Match Recordings** opens the saved matches. Open **Review.html**, choose a recording and select a pilot to inspect its decisions and weapon releases. In free flight, use the mouse to look, **WASD** to fly, **E/Q** to rise or descend, and **Shift** to boost. **Esc** returns to the hangar. The free camera remains usable when the match ends.

While watching, every mech carries a marker in its team's colour (blue for team A, red for team B) with its seat, variant and remaining health. The two rosters sit in the top corners beside the match clock.

| Key | Action |
|---|---|
| Left click | Select the mech under the crosshair. Its panel shows team, build, health, heat, speed, current target, damage dealt, armour by section and weapons. Clicking empty ground clears the selection. |
| **Tab** / **Shift+Tab** | Select the next or previous living mech. |
| **F** | Watch from the selected mech's cockpit, with its own instruments. **F** again returns to the free camera behind it. **Tab** moves to the next cockpit. |
| **P** | Release the pointer to click any mech or roster row; **P** again recaptures it. |
| **F7** | Hide or show the spectator display. |

`-CanyonSpectatorCheck` runs a scripted pass over these controls and logs `CanyonSpectatorCheck PASS` or `FAIL`. Add `-CanyonSpectatorShots=<directory>` to save a picture of each view.

To launch the free camera directly on a repeatable seed:

```cmd
Launch-Playtest.cmd -ArgumentLine "-CanyonBattle=8v8 -CanyonBattleSeed=36109 -CanyonBattleFreeFly"
```

For automatic third-person camera coverage, launch from the project directory on Windows:

```cmd
Launch-Playtest.cmd -ArgumentLine "-CanyonBattle=8v8 -CanyonBattleSeed=36109 -CanyonBattleSpectate"
```

Switch to `-CanyonBattle=2v2` for the jump engagement. Add `-CanyonBattleFrames=C:\Temp\CanyonFrames -CanyonBattleFormat=jpg -CanyonBattleFPS=24 -usefixedtimestep -fps=24 -AudioMixer -DeterministicAudio -CanyonBattleExit` for an unattended recording. Use a new frame directory for every run. Encode the viewport recording with `python Scripts/Encode-CanyonBattle.py C:\Temp\CanyonFrames Canyon.mp4` and FFmpeg on PATH.

### How pilots choose where to fight

Pilots share enemy sightings and target information. Each pilot controls its own movement. In a grounded firefight, the controller uses the optimal ranges of the guns that still work and have ammunition. The roster also gives each build a positioning style. For example, the twin ER large laser Raven can give ground earlier and work farther from a wingmate. The large pulse Raven seeks a closer skirmish. The medium pulse Firestarter closes more aggressively and moves farther sideways to open a second angle.

When a shooter gets separated, it can route toward a nearby living teammate while tracking its own target. A teammate's reverse throttle never becomes a squad retreat order. The pilot can still break contact, cool, search for a lost target, or execute a jump shot. Slight variations of a fit inherit its style and use the ranges of their actual weapons.

### Finding the fight from the canyon floor

After two seconds without direct sight, a grounded pilot can use a squad sighting or its own last sighting to find a firing angle.
It checks whether both the cockpit and a usable weapon could see the reported position from reachable terrain. Without a report,
after sixteen seconds it can follow a waypoint based on its own team's start or sweep around the public Theta objective.
It needs personal sight to select a target, scan it, or start a shot. Seeing an enemy returns movement to the pilot immediately.
Cooling, holding cover, and escaping a known threat still take precedence.

Both the headless gym and the Windows game use this controller. Add `-CanyonPilotLog` to a battle command to see each seat's
direct sightings, ally spots, and movement mode (`search off`, `search angle`, or `search waypoint`).
[Paired Windows replays and lost-contact drill](../Saved/CanyonAI2017/experiments/20261124-canyon-floor-UpRjanzq/REPORT.md)

The native Latest Timber Wolf body supplies the side-torso OmniPods for the Gauss/PPC fit. Use the Latest body in chassis settings if you previously selected another body. On a fresh development machine, generate and import the packages using the [Timber Wolf native import instructions](../ArtSource/Chassis/TimberWolf/README.md).

In 2v2, jump-capable Gauss and PPC pilots can initiate a peek if they have a recent contact and a ready gun can clear the ridge within the available fuel and heat. Before first contact they can also make a short search hop. In ordinary team battles the policy chooses when to jump. A pilot already ascending can extend the burn to clear a ready weapon station. The height check uses the pilot’s predicted aim point, cockpit and individual weapon mounts. Set `-CanyonPoptartAssist=0` to disable assisted jumps.

Gauss and PPC pilots wait for at least 45% fuel before initiating another combat jump. Faster-burning fits may need more. For a covered target within combat range, the Windows pilot checks whether its cockpit and a ready muzzle can clear the ridge with fuel left over. If the check fails, it continues its ground movement and can recharge while supported.

Canyon bots check the actual firing line from each direct-fire mount before starting a new shot. Exposed mounts in a shared group can fire independently. A Gauss rifle can charge behind cover and hold within its normal charge window. For a matched comparison, `-CanyonLegacyPeek` restores the earlier jump and release behavior on the same executable.

Every seat in Canyon uses Elite gunnery, including private pilots, teachers and opponents in a newly built training or evaluation arena. A fresh personal sightline needs 0.19 seconds before the bot can start a shot. A sight break longer than 0.12 seconds starts that timer again when the enemy reappears. Existing beams and projectiles continue through their normal physics. Steady aim wanders by 0.075 degrees per axis, and motion prediction applies 94% of the estimated lead. The match log records the profile at startup.

Personal sight follows the pilot's cockpit yaw and pitch and needs an unobstructed ray to the hull or cockpit. The default pilot view is 60° vertically at 16:9. A HUD radar marker or a wingmate's R spot can turn the pilot toward a contact. It supplies a horizontal track. A voice callout supplies a coarse position at the time of the report. When updates stop, the last observation ages in place. Confirming the target in the cockpit starts the visual reaction timer for direct fire. In a recorded run with `-CanyonPilotLog`, each seat logs its navigation target, cue source and sample age in seconds.

Training uses the same contact rules. The team critic receives the public survivor counts, match clock and its own radio-reported hull and heat. Reserved inputs for enemy hull, enemy heat and the damage margin are zero. Historical scores in this document used the observation rules in effect at the time.

In a paired Windows check at 406 m (seed 655824167, 1v1, comms off), the forward-facing defender acquired at 0.05 s and first fired at 0.25 s in both builds. When it spawned facing away, first contact moved from 0.05 s to 3.35 s and first fire from 0.97 s to 4.40 s. The opposing pilot still acquired at 0.05 s in that run. These are timestamps from one matched start.

The loose files under `Content/CanyonAI` contain the shared actor, Canyon tactical map and geometry bake. Match logs include the seed, fits, airborne releases and damage against opponents. At match end, `CanyonBattle bolt accuracy` reports live-enemy hits per projectile for PPC, Gauss, pellets and other bolts, split by team and grounded or airborne at launch. `near_world` counts world impacts at least four metres short of the intended range. A missed enemy can also have terrain behind it. `CanyonBattle beam tracking` reports the fraction of the emitted laser damage budget that intersected an enemy before range falloff. Missiles and machine guns use separate delivery paths and are outside these accuracy counters.

### Live traversal

From a standstill, hold **Space** at neutral throttle for a vertical jump. Apply forward throttle during the burn to travel toward the direction the legs face. For an uphill jump, ignite before the slope scrubs off your approach speed. While the jets lift the feet along an incline, the chassis carries its incoming momentum. Contact with a perpendicular wall still stops forward travel. After jet cutoff the chassis coasts on its current heading. The October 2017 donor lists `boost_fwd="4.1"` for all five standard jet classes. The remake uses 4.1 m/s² at full throttle. The XML leaves the units unspecified. Release the jets on a ledge or a rock crease that supports the chassis to refill the tank. A jetless chassis can drive out along the same crease.

A live bot monitors the distance its chassis actually travels while asking for throttle. If it cannot make progress, it checks nearby ground for a supported detour. A bot also releases the throttle for one tick after a shutdown, so it can drive again as soon as its reactor restarts. Add `-CanyonBattleMoveLog` to record per-seat position, yaw, throttle, speed, ground contact and survival at four samples per second.

Canyon’s breakable plants use seven instanced meshes. A walker can tip one plant without moving the rest of its scenery tile. Plants with donor trunk collision retain it for shots and sight traces as they fall. The server records fallen plants for the duration of the match. The player-input regression can be run on Canyon with `-RangeSmoke -RangeMovementSmoke -RangeCanyonBrushCheck -SkipHangar`. The default `-RangeMovementSmoke` course checks rocks and slopes as well as ledges, blockers and head clearance.

## Historical battle roster

The game and trainer instantiate the same recipes from `Source/MechPrototype/CanyonMetaRecipes.inl`. The [source ledger](canyon-meta-sources.csv) records each period source, build link, equipment list and what could be recovered. Where the old MechLab card is unavailable, the ledger identifies the reconstruction. The [fitted spreadsheet](canyon_ai_2017_build_pool.xlsx) reports what the simulator actually deploys, including section armor, weapon stations, groups, cooling and ammo. The larger [historical reference sheet](mwo_meta_pool_2014_2017.xlsx) also includes chassis outside the current training roster.

The active roster has 75 parents split into 10 lights, 15 mediums, 26 heavies and 24 assaults. Seventy-two trace to MetaMechs. The Catapult C1 fills the indirect-fire support role using the 2013 Grimm build with two Artemis LRM15s, three medium lasers and TAG. The original author omitted the active probe in coordinated teams. The remake carries the no-AMS variation that another pilot reported flying in the same thread. [Period Catapult build and discussion](https://mechspecs.com/threads/cplt-c1-grimm-variant-2x-lrm15-a-3x-mlas-tag-bap-ams-xl300.1039/)

Canyon requires at least one installed weapon to deal positive damage at 400 m on the game's range curve. A weapon in falloff or a ranged backup can qualify. The pool contains 75 parents, 314 training variants and 78 held-out variants. All 467 fits pass that check and have baked muzzle geometry across 63 chassis. The screen benched seven fits from the original 80-recipe pool. The two Canyon trial fits use chassis geometry already in the pool.

| Historical recipe number | Benched fit |
|---:|---|
| 3 | JR7-O Oxide 4xSRM4 |
| 5 | JR7-IIC-A 6xcSPL |
| 19 | ACH-Prime 6xcSPL |
| 26 | NVA-Prime 12xcSPL |
| 34 | LCT-1E 6xSPL Knife |
| 69 | JR7-IIC 2xcSRM6 + cSRM4 |
| 73 | CPLT-A1 4xSRM6 Splat |

The workbook and candidate sheet use the historical one-based recipe numbers. The active lineup indices are dense and specific to a frozen runtime. Match names or recipe numbers when comparing different rosters.

#### Tested Canyon fits

- Recipe 81 adds the four-ER-large Timber Wolf to the existing Timber Wolf fits. It uses the middle and outer high shoulder mounts on both sides, two jump jets, 26 double sinks and full armor. In 2,400 matched Elite games on the pre-migration runtime, it raised team score by 12.2 percentage points with the released generalist and 15.5 with scripted v2 against equally rotated heavy fits.
- Recipe 82 adds the three-Gauss, three-ER-large Dire Wolf S. It carries 50 rounds, 12 double sinks, full armor and zero jets. Group 6 pairs the right-arm and left-torso rifles. Group 5 fires the right-torso rifle. Group 1 pairs the torso lasers and Group 2 fires the cockpit laser. The corrected pre-migration tests recorded zero triple releases in 2,088 games. Team score versus equally rotated assaults rose 0.4 points with the generalist and 2.5 with scripted v2, with both intervals spanning zero.

To measure a potential cut, freeze the pilot and simulator, then run the two same-class builds in the same seat against the same enemy lineup. Each fixture plays from both map ends at 8v8 and 12v12. The output lists team wins and a conservative 95% Hoeffding interval for the change in win rate, using each four-game lineup as one observation within its format. Use fresh lineups to confirm a loss before retiring a build, especially when screening several candidates. Historical records use the roster and fit indices from their own frozen runtime. For example, the following command compares the assault-class Warhawk and Stalker without training either pilot.

```bash
python3 tools/mech-ai/canyon_ai.py eval --policy Content/CanyonAI/pilot.bin \
  --substitute 'WHK-Prime 4xcERPPC' 'STK-4N 6xLL' --seeds 32 --seed 2026112607 \
  --output Saved/CanyonAI2017/warhawk-stalker.csv
```

Upgradeable chassis use the remake’s XLR and double heat sinks. Fixed-engine chassis retain their engine. The fitter preserves requested guns, engine rating, jump jets and ammunition. It fills the head and all three torsos, with one point of rear armor per torso. If mass is tight, unarmed arms can donate armor before armed arms and legs. The game and trainer share the resulting armor layout. A recipe that cannot deploy reports an error.

Ghost heat uses the same half-second family window in the simulator and game arsenal. The pilot considers the combined heat of the requested guns, recent shots, and heat still due from active weapons. It can stagger same-family banks and release Gauss separately from lasers. A trained checkpoint from an older roster keeps the behavior it previously learned. New comparisons should record the corrected roster, geometry and controller together in a frozen runtime.

Run `python3 tests/test_canyon_meta_recipes.py` to compare the ledger with the actual parent loadouts. Older screened rosters can be evaluated through their saved runtime. [Earlier 46-parent frozen runtime](../Saved/CanyonAI2017/experiments/20261124-sourced-roster-zw7ZiN/release-runtime/runtime.json)

Thirty-four parents were added on November 25, 2026, from the March 2017 tier list, the January 2017 competitive list and the September 2014 list (numbers 47 to 80; earlier numbers did not move). The rule for an addition is about weapons: only weapons that existed when the Clans arrived. The hull can be any variant, because a stock export offers one weapon station per stock weapon and a period build often fits only on a champion or later variant of its chassis. The ledger names the carrying variant and says where a build carries fewer guns than its period card. Night Gyr, Summoner and Huntsman joined the chassis list. All art was already imported; the additions needed 27 more chassis in the simulator's hit geometry. Before the range screen, this expansion produced 333 single-change training fits and 86 held-out fits. All 499 parents and variants deployed, and the geometry check against 68 chassis exports passed 4,896 target rays. The frozen training runtime above and the deployed neural weights predate these additions. [Shortlist with what was added and what was left out](canyon-roster-candidates.csv)

Engine ratings were re-checked against the current engine rules on November 25. The fitter already spends free mass on armor and then heat sinks, so sinks follow an engine change without editing a recipe. Three re-engine plans were played against the unchanged roster with the same pilot on both sides (Elite gunnery, 300 paired fixtures per team size): larger engines scored 0.498 at 8v8 and 0.473 at 12v12, and smaller engines with more sinks scored 0.490 ± 0.016 and 0.497 ± 0.016 on a fresh seed. Ratings were left as they are. [Study folder](../Saved/CanyonAI2017/experiments/20261125-roster-fits-c2WkW7AJ)

On the 46-parent roster of November 24 the v2 scripted teacher beat the previously shipped neural actor 11–5 at 8v8 and 14–2 at 12v12. Each size used eight independently drawn fixtures, with the controllers swapping teams in the return game. The deployed neural weights predate this roster. [Per-match results](../Saved/CanyonAI2017/experiments/20261124-sourced-roster-zw7ZiN/teacher-vs-shipped.csv)

## Architecture

- **`tools/mech-ai/export_canyon_nav.py`**: Rasterizes the October 2017 Canyon Network ground (`Terrain0..7.glb`), CryEngine rock/bridge collision proxies (`Proxy.glb`), boundary blockers (`Blocker.glb`), and all team drop sites & objectives (`Survey.json`) into `Saved/ClassicCanyon2017/canyon_tactical_map.bin` (`768x768` at `4 m` resolution).
- **`Source/MechPrototype/CanyonTacticalGym.h`**: Engine-free C++17 Canyon match simulator supporting up to 12 pilots per side running Switchyard's exact `FDriveCalibration`, `FAimAxis`, `FCanyonNavigator` (8-neighbor weighted grid A* with wall penalty and clearance string-pulling), `FArsenal` (all live Switchyard weapons including continuous laser burns, ballistic velocity + gravity drop, `ISLB10X` pellet spread, `ISUltraAC5` jam-aware double-taps, `ERPPC`/`SnubPPC` splash, Gauss `0.75 s` charge-hold-release, SRMs, and parabolic indirect LRMs), `FChassisDamageModel::ApplyWeaponImpact`, and `FTargetScan`.
  - **Cockpit observation (`99` floats)**: Self kinematics/heat/8-region health, weapon-role readiness card, 8-ray local Canyon walkability & crest-cover lidar, allied lance block (relative position, allied hull health, firing-cone/reverse-lane obstruction, allied `R`-spot target), reaction-delayed enemy tracks and scanned paperdolls. Six additional inputs describe covering allies, known threats, nearby fighting allies and the bearing, distance and availability of a support anchor.
  - **Teammate Etiquette & Cooperation**: Canyon bots select and scan enemies only while they have personal sight. Allied `R` spots and last-known locations help bots find a sightline. The route search checks both cockpit and muzzle rays from reachable positions. A laser burn tracks its original enemy, keeping its last visible aim point if cover closes the shot. The gym includes focus-fire reward shaping, wingman echelon lane spacing, real friendly-fire ray/projectile occlusion penalties, and reverse-lane body-blocking tracking.
- **`Source/MechPrototype/MechNeuralPilot.h` & `tools/mech-ai/train_canyon_mappo.cpp`**: Zero-dependency C++17 neural policy (`99 -> 128 -> 128` tanh actor and a `115`-input centralized value critic) trained across up to 16 CPU threads by default via Behavior-Cloning warm-start followed by class-balanced `8v8` and `12v12` Multi-Agent PPO (`MAPPO`) with self-play league checkpoints. Trained weights export to `Saved/CanyonAI2017/canyon_pilot_v1.bin` and `Source/MechPrototype/CanyonTrainedWeights.h`.

## Commands

New training and evaluation use the Canyon map and collision geometry in `Content/CanyonAI`. Freeze the current checkout before a mixed-size study to pin the native tools, roster, geometry and released weights together. The regular game still uses the shared Elite actor plus the established fit profiles. The hybrid and the three learned specialists are opt-in with `-CanyonPilot=hybrid` or `-CanyonPilotProfiles=learned`.

Canyon 8v8 and 12v12 in Windows and the paired arena start at the surveyed **Skirmish** slots with their original headings. At 12v12, all three four-mech lances deploy on each side. At 8v8, the seed chooses two whole lances per side. The game grounds the capsules on the native terrain at those coordinates, and the simulator uses its terrain height at the same coordinates. Arena CSVs and replays label these starts `skirmish`. Pass `--mixed-starts` to the Python arena wrapper or `--starts=mixed` to `teacher_arena` for the earlier close and mixed-mode fixtures. Named duels and the 2v2 jump drill retain their own starts.

Exact-fit team training uses Skirmish starts. The shared team trainer and standalone evaluator use Skirmish for their full-map fixtures and retain their close-start curriculum.

```bash
study=Saved/CanyonAI2017/experiments/current-study
python3 tools/mech-ai/canyon_ai.py freeze --output "$study/runtime"
python3 tools/mech-ai/canyon_ai.py arena --runtime "$study/runtime" --sizes 8,12 \
    --commander-a rally --output "$study/rally.csv" --record-dir "$study/events"
python3 tools/mech-ai/canyon_ai.py train-fit --runtime "$study/runtime" \
    --fit 'VTR-DS 2xPPC + Gauss' --output-dir "$study/dragon-slayer"
python3 tools/mech-ai/canyon_commander_study.py "$study/commander" --runtime "$study/runtime"
```

The shared trainer accepts `--init=current` to continue from the game checkpoint, and the evaluation defaults to that checkpoint. Continue to pass a path for an experimental checkpoint. Older frozen runtimes with no checkpoint in their manifest need an explicit path. The paired arena offers `--a current|hybrid|v1|v2` and the matching `--b` switch. [Duel and build-variation benchmark](canyon-duel-research.md) · [Match recording and evidence lookup](canyon-match-records.md)

Windows Canyon benchmarks support `-CanyonBattle=1v1|2v2|8v8|12v12`. For a native commander trial use `-CanyonCommanderTeam0=rally` or `-CanyonCommander=rally`. Both the global and per-team options also accept numeric settings, for example `-CanyonCommanderTeam0=.85,150,12,0` for the same rally preset. The `-CanyonPilotTeam0` and `-CanyonPilotTeam1` options can fly different pilots in the same match. Add `-CanyonBattleFreeFly` to spectate. The dedicated 1v1 accepts current roster names in `-CanyonDuelFit0` and `-CanyonDuelFit1`.

```bash
# 1. Bake the October 2017 Canyon Network tactical height/cover/spawn grid
python3 tools/mech-ai/canyon_ai.py nav

# Bake chassis collision, eyes, muzzles and missile tubes from the local client exports
python3 tools/mech-ai/canyon_ai.py geometry --export-legacy

# 2. Inspect or export the curated historical builds via the shared C ABI gym
python3 tools/mech-ai/canyon_ai.py roster
python3 tools/mech-ai/canyon_ai.py spreadsheet

# 3. Train one pilot on balanced 8v8 and 12v12 teams and save it in a study directory
python3 tools/mech-ai/canyon_ai.py train --team-size=mixed --bc-episodes=80 --iters=18 --episodes-per-iter=40 \
    --output-dir=Saved/CanyonAI2017/experiments/large-team-training

# 4. Run the portable Canyon AI test suite
c++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic \
    -ISource/MechPrototype tests/canyon_ai_tests.cpp Source/MechPrototype/ChassisModel.cpp \
    -o /tmp/canyon-ai-tests && /tmp/canyon-ai-tests
```


## Training team movement from competitive Canyon footage

The optional team coach trains range selection, supported pushes and terrain cover using the fitted weapons and team radio picture. The experiment includes timestamped broadcast annotations, a held-out drop, and a paired 8v8 behavioral evaluation. [Method and run commands](../tools/mech-ai/competitive/README.md)

## Training on the pilot’s own decisions

Use `--bc-relabel` to collect expert corrections with an existing pilot. In three out of every four pairs of mixed-size episodes, the frozen student controls one side. The teacher supplies a training label for every live pilot’s current observation. The critic learns from what actually happened in the match. The remaining pairs supply teacher demonstrations. The actor uses a learning rate of 0.0003. Set `--variant-percent` to include training fits in these rollouts. Start a later round from the previous checkpoint to collect fresh student trajectories.

```bash
python3 tools/mech-ai/canyon_ai.py train --init="$PILOT" --team-size=mixed \
    --bc-relabel --bc-episodes=12 --bc-epochs=1 --variant-percent=25 --iters=0 \
    --seed=5621927 --output-dir=Saved/CanyonAI2017/experiments/student-corrections
```

## Chassis geometry

The gym loads `Content/CanyonAI/canyon_geometry.bin` once per training process by default. A frozen runtime supplies its own bake. The bake selects the shipped collision export by chassis ID and selects housings, blanks, muzzle helpers and missile tubes by the installed items and OmniPod presets. It uses the Latest Timber Wolf and the dedicated Dragon Slayer assets. The four stock ports that need fresh exports can be regenerated with `geometry --export-legacy`. The coverage report beside the binary lists the source and collision count for each chassis and flags fitted stations without a measured muzzle. Point `--game` and `--victor-game` at the corresponding local Game directories when rebuilding on another machine.

Rays test the closest labeled triangle on the segment. The torso and arms follow torso yaw about the chassis pivot. Legs stay in the chassis rest pose. Each active piece has its own bounds and triangle tree. An unrepresented chassis uses the existing tonnage-scaled boxes. Replacement weapons use the collision and socket choices of the local game assets. The game explicitly mounts archived AC/10 and LRM15 proxies on some refits. The two Victor AC/10 proxies have 12 and 28 faces in the installed assets, compared with 28 and 20 in the raw 1.4.343.0 archive. The first bake on a machine with the optional large-pulse assets reads their collision LOD using the Unreal editor and caches it under `Saved/CanyonAI2017/donors`.

Run the donor parity check and the per-step budget from the project root before retraining.

```bash
c++ -std=c++17 -O2 -ISource/MechPrototype tests/canyon_geometry_probe.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-geometry-probe
python3 tests/test_canyon_geometry_parity.py --probe /tmp/canyon-geometry-probe

c++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype tests/canyon_geometry_budget.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-geometry-budget
/tmp/canyon-geometry-budget Content/CanyonAI/canyon_tactical_map.bin Content/CanyonAI/canyon_geometry.bin
```

The budget times complete simulator steps on identical seeds and rosters in 1v1, 2v2 and 4v4 matches. Five paired runs alternate which geometry goes first. The permitted median cost is 1.50 times the generic-box cost.

## Fixed-armor transfer experiment

The simulator shares one policy across the roster. The actor sees its current fit, teammates, contact tracks, and the tonnage of an identified primary contact. The teacher derives its preferred distance from working weapons and available ammunition. The fifth firing mode holds fire during a forward escape. Normal retreat can keep front armor toward the opponent.

The fit pool copies the live historical parents with their complete armor allocations. Equipment trials change one gun with the same mount and ammunition family, five engine rating points, or one heat sink. Training and held-out variants use the parent armor, and the generator rebuilds groups and checks for duplicate fits across splits.

### Train matched policies

Run from the project root with the baked Canyon map and chassis geometry. Freeze the runtime once per study so concurrent MechLab edits cannot change the roster split between training and evaluation. The snapshot includes the headless sources, native tools, map, chassis geometry, published checkpoints and their SHA-256 hashes. Version 1 runtimes replay their original generic geometry. Evaluations record the geometry hash in every match row. Use a new directory for each experiment. These commands save candidates, summaries, and the final iteration under each named directory. The trainer selects the best iteration on the same side-swapped close and full-map validation cases each time. A separate seed stream supplies the final trainer test.

```bash
study=Saved/CanyonAI2017/experiments/my-run
python3 tools/mech-ai/canyon_ai.py freeze --output "$study/runtime"
python3 tools/mech-ai/canyon_ai.py train --runtime "$study/runtime" --output-dir="$study/shared" --seed=20171019 \
    --bc-episodes=96 --bc-epochs=6 --iters=0 --val-pairs=16 --test-pairs=16

for percent in 0 20; do
    python3 tools/mech-ai/canyon_ai.py train --runtime "$study/runtime" --output-dir="$study/mix-$percent" \
        --init="$study/shared/canyon_pilot_bc.bin" --bc-episodes=0 --seed=82541 \
        --iters=8 --episodes-per-iter=40 --variant-percent="$percent" --eval-every=2 --val-pairs=24 --test-pairs=24
done
```

Each mixed 2v2 episode substitutes one legal training variant on each side. Parent draws and drop seeds are paired across arms. Every transition belongs to a pilot that acted on that step. Death and a scored match ending both stop the return calculation. Resuming from `--init` loads the policy and starts a fresh optimizer and opponent league. Frozen legacy checkpoints preserve their four firing choices during playback. When training resumes from one of them, the fifth choice starts at one tenth of the hold-fire odds.

### Evaluate a frozen pilot

The **focus** suite runs the medium-laser Locust, ER-large-laser Raven, AC/20 Atlas, and quad-ER-PPC Warhawk in 1v1 and mixed 2v2 matches. It reserves one specific weapon swap per focus build. The **roster** suite runs 2v2s across the parent roster and rotates through available held-out fits with the seed index. Both replay from both sides against the same teacher. Starts cover open approaches, a terrain ridge between the reference start positions, and full-map drops. Pass `--policy teacher` for a scripted control.

```bash
for percent in 0 20; do
    python3 tools/mech-ai/canyon_ai.py eval --runtime "$study/runtime" --policy "$study/mix-$percent/canyon_pilot_candidate.bin" \
        --suite focus --seed 90241283 --seeds 12 --output "$study/focus-$percent.csv"
done
python3 tools/mech-ai/canyon_ai.py compare "$study/focus-0.csv" "$study/focus-20.csv" --by parent
```

The CSV includes each exact matchup, seed, side, and result. `damage_metres / focal_damage` gives the focal pilot’s damage-weighted separation from its victim at impact, in metres. `spot_assist_damage` credits the focal pilot when it holds a genuine R return on an enemy a teammate damages. Older frozen runtimes used the broader visual cue. A retreat counts when a pilot begins moving away or selects escape with a visible enemy. A safe break counts if that pilot remains alive and loses direct sight for a continuous second within ten seconds of starting the retreat, during play. The comparison awards one point for a win and half for a draw and resamples whole seed groups for its paired interval.

Existing C ABI callers can keep using `canyon_gym_reset` and `canyon_gym_step` with 92 floats per mech. Version 2 retains its 93-float stride. Both older ABIs support up to four pilots per side. Version 3 exposes 99 observations and up to 12 pilots per side. Query `canyon_gym_obs_dim_v3` and `canyon_gym_max_team_size_v3`. Pass the total capacity in pilots (24 for a 12v12) as the last argument to `canyon_gym_reset_v3` and `canyon_gym_step_v3`. A negative result signals an invalid call. Old 92- and 93-input checkpoints load with zero weights for the additional observations. The centralized critic keeps its original global feature weights.

The focused suites build on Linux/WSL with C++17.

```bash
g++ -std=c++17 -O2 -pthread -Wall -Wextra -Werror -pedantic -ISource/MechPrototype \
    tests/canyon_trainer_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-trainer-tests
/tmp/canyon-trainer-tests
```


### November 23 controlled run

Six training runs used two matched build mixtures and a fixed rear allocation. On fresh 2v2 Canyon matchups, continuing the previous pilot on parent fits scored 32.9% on the 62 parent builds and 33.1% on 108 held-out edits. The previous checkpoint scored 28.1% and 28.8%. Continuing it with variants in 20% of training matches scored 30.3% and 30.5%. The broad confirmation used eight fresh seed groups and both starting sides. In the original two-seed trial, the 20% mixture changed full-roster held-out scores by −0.4 and −0.5 percentage points, with both paired intervals spanning zero. On the four reserved weapon swaps, the parent-only continuation’s duel score fell from 56.8% to 51.8%.

The working 2v2 candidate is `legacy-parent/canyon_pilot_candidate.bin` in the study directory. These historical duel and 2v2 results are useful for isolated mechanics. Current pilot selection uses the balanced team trials below. The playable range uses its existing controller. [Run report, checkpoint links, and match files](../Saved/CanyonAI2017/experiments/20261123-fixed-armor-WB5Exq/README.md)

### Retraining on chassis collision

Both continuations started with the previous shared 2v2 checkpoint. The first trained for 240 parent-build 2v2 matches. The second trained for 112 duels with a legal build edit on each team in 23 matches. On fresh Canyon 2v2 seeds, the second pilot scored 47.9% on parents and 47.9% on all 108 held-out edits. The prior pilot scored 45.2% and 44.3% respectively. Both roster-wide paired 95% intervals include zero.

On held-out 2v2 assault builds, the duel-trained pilot rose from 29.5% to 38.5%. Lights moved from 85.6% to 83.4%. The four focused held-out weapon swaps scored 57.1% in duels, compared with the prior pilot’s 58.5%. The duel-trained pilot is available as an experimental checkpoint, with the prior one retained as the reference. [Geometry checks, paired results by class and both checkpoints](../Saved/CanyonAI2017/experiments/20261123-chassis-geometry-ZHaL1f/README.md)

### Selective jump shots

The jump curriculum tunes the shared actor's jet output on the Dragon Slayer, Cataphract 3D and Gauss/PPC Timber Wolf. A completed firing window needs a fresh shot made possible by the jump and a return to cover from the same enemy. The objective weighs these windows, team results, damage trades and wasted launches. `eval --suite jumps` measures the target fits and all other jet-equipped fits on reserved matchups. [Checkpoint, three-build results and transfer to other builds](../Saved/CanyonAI2017/experiments/20261123-selective-jumps-lUQVY2uW/README.md)

```bash
python3 tools/mech-ai/canyon_ai.py freeze --output "$STUDY/runtime"
python3 tools/mech-ai/canyon_ai.py train-jumps --runtime "$STUDY/runtime" --init "$PILOT" --output-dir "$STUDY/jets"
python3 tools/mech-ai/canyon_ai.py eval --runtime "$STUDY/runtime" --policy "$STUDY/jets/canyon_pilot_candidate.bin" --suite jumps --output "$STUDY/jumps.csv"
```

### Canyon team fundamentals

The actor chooses movement relative to a contact or Theta, a target, an aim mode and a fire mode. The command layer routes approaches around Canyon terrain, replans stalled routes, steers out of friendly lanes, and resolves component aim against the information on the pilot's HUD. The pilot sees nearby terrain samples, the objective bearing, allies and known enemy tracks. Choosing a ridge for its lines of fire, maintaining mutual support and deciding whether to push an enemy group remain tactical decisions.

By default each team can share R spots and location calls. A wingman's own selected sensor return can give an operational teammate a live R contact. The receiver's own scan must progress before it sees component damage. A location call gives a teammate an approximate last-known position from personal sight, usable immediately for movement and pre-aim. It cannot grant missile lock, component health or the target's current velocity. A remembered track ages out when fresh sightings stop.

`eval --suite fundamentals` uses the same side-swapped 2v2 cases as `roster`. It records whether a live wingman can engage a threatening opponent, whether the pilot orders forward when neither of two threatening enemies is covered, how often a fully scanned open side torso attracts a weak-side aim command, and time spent obstructing a reversing ally. The support check accounts for gun range, ammunition, functioning mounts, terrain, and a held indirect missile lock. Cooldown and reticle alignment can delay the actual shot. A light scouting a flank can intentionally accept a short interval without support. [Paired team and component results](../Saved/CanyonAI2017/experiments/20261123-team-comms-gAlaefjt/README.md)

```bash
for mode in off r-only callouts; do
    python3 tools/mech-ai/canyon_ai.py eval --runtime "$STUDY/runtime" --policy "$PILOT" \
        --suite fundamentals --comms "$mode" --seed 188876271 --seeds 6 --output "$STUDY/$mode.csv"
done
```

The communication switch applies to the team being evaluated. Its opponent keeps full communications. The two extra contact-time columns measure the focal pilot's selected target at each decision while its personal view is blocked. `ally_r_only_seconds` counts a live allied spot and `callout_only_seconds` counts an actionable teammate location report.

### Balanced team trials and component gunnery

The default trainer alternates 8v8 and 12v12. Each side fields two lights, two mediums, two heavies and two assaults at 8v8, or three of each at 12v12. Drops sample parents without replacement within a class and shuffle their lance slots. A fit substitution keeps its parent's class and armor allocations. The team benchmark replays both lineups from opposite map ends and changes only the focal fit between its parent and reserved variant. The same pilot controls every mech on its side.

The actor receives six squad inputs. They describe how many teammates can support a shot on its primary target, the local known threat count, the number of nearby fighting allies, and the bearing, distance and availability of an ally to regroup on. The teacher demonstrates giving ground under local numerical disadvantage while still firing through a safe lane. During imitation, uncovered withdrawals and covered decisions are sampled in equal extra numbers. The full roster continues to practice approaches and fighting under both conditions. Large-team PPO uses a smaller actor update and stops updating the actor from a rollout when a minibatch's estimated policy divergence exceeds 0.02. The critic continues fitting the returns from that rollout.

The actor chooses a target, aim mode and fire discipline. During a laser burn the gunner can track the same exposed section through target motion. A mixed build uses hitscan tracking while the laser is burning. If a ridge or the target's turn hides the chosen section, the gunner can shoot an exposed one. The Gauss/PPC controller can hold a fully charged Gauss for up to 0.30 s for a nearly ready PPC on a steady, clear lane. A fleeting shot or an unavailable partner weapon takes the normal firing path.

All enemy damage still earns its usual reward. In 8v8 and 12v12, direct laser, Gauss and PPC damage actually removed from the intended enemy section gets a small additional reward per point. The benchmark records those hits separately from other enemy damage, adjacent PPC splash and friendly damage. Same-tick Gauss/PPC releases count physical discharges. Flights can land at different times and on different sections.

```bash
python3 tools/mech-ai/canyon_ai.py eval --runtime "$STUDY/runtime" --suite teams --policy "$PILOT" \
    --seed 98149231 --seeds 4 --output "$STUDY/precision.csv"
python3 tools/mech-ai/canyon_ai.py eval --runtime "$STUDY/runtime" --suite teams --policy "$PILOT" \
    --seed 98149231 --seeds 4 --legacy-gunnery --output "$STUDY/legacy.csv"
python3 tools/mech-ai/canyon_ai.py compare "$STUDY/legacy.csv" "$STUDY/precision.csv" --by team_size
```

Each group contains 96 matches across two team sizes, four focal builds, two loadouts, three starts and both sides. The gunnery switch applies only to the evaluated side. The opponent and both team compositions stay fixed.

In the November 23–24 run, the precision gunner put a larger share of laser and Gauss/PPC damage on the selected section and dealt more enemy damage per match in both formats. Using the same trained weights, wins changed from 74 to 76 in 8v8 and from 69 to 57 in 12v12 over 192 matches per format. The checkpoint is experimental. [Balanced team results, per-match data and checkpoint](../Saved/CanyonAI2017/experiments/20261123-balanced-teams-MMgqnyIY/README.md)

### November 24 mixed-team training

A 16-unit recurrent pilot and a stock-format shared pilot both improved over the previous checkpoint on 768 reserved battles against the scripted team. The previous pilot scored 36.1% in 8v8 and 38.7% in 12v12. The recurrent pilot scored 40.5% and 45.8%, and the feed-forward pilot scored 40.9% and 45.8%. Each score gives half credit for a draw.

The stock-format pilot loads in the existing headless evaluator. The recurrent checkpoint uses the study evaluator, which keeps an independent history for each mech. The study replay command accepts either checkpoint. [Training report, pilot files and replay commands](../Saved/CanyonAI2017/experiments/20261124-overnight-ew8mabfD/README.md)
