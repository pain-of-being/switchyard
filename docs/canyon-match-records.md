# Canyon match JSON Lines, version 1

Each line is one JSON object. Every record has `type` and `t` (seconds from match start). Team and seat IDs are zero-based arena positions. `a_slot` names the team flown by controller A. A missing target is -1. New visual contact may precede the delayed sensor sample, so its range and age can still be null. Distances and positions below are in metres. All event sources are observational. Request a complete match with `--record-dir=NEW_DIR`; select fixture indices with `--fixture-start=K` and the positional fixture count. Files are named `SIZEvSIZE-fFIXTURE-aSLOT.jsonl`.

- `match`: schema=1, size, fixture, seed (decimal string), base_seed (string), a_slot, start (`skirmish`, `close`, or `drop`), time_limit_s, elite, spec_a, spec_b, replay_argv (array), cwd, assets (path/fingerprint descriptors).
- `spawn`: seat, team, fit (display name), fit_id, class (light/medium/heavy/assault), pilot (scripted_v1/scripted_v2/neural), jets (bool capability), pos (xyz), yaw_deg, weapons (mount and weapon).
- `decision`: seat, target (personally visible firing focus), navigation_contact (personal or reported cue used for movement), pos, range_m (null without track), direct (own sight of focus), spotted (ally R spot), track_age_s (null when unknown), direct_seats and spotted_seats (arrays), ready_guns and clear_guns (arrays of mount IDs; unguided, operational, in range, ready and terrain-clear for the latter), covering_allies (count), nearby_allies_150m, nearest_ally_m, heat_frac, grounded, jets_active, fuel, floor_m, team_alive and enemy_alive (public scoreboard), reason (scripted V2 or null), request ({forward,strafe,twist,jet,target_choice,aim_choice,fire_choice}), motor ({drive,steer,yaw_deg,pitch_deg,twisting,jets,trigger,tapped}). First command of the 6 Hz decision is sampled at least once per second, plus target/LOS/readiness/category changes. All observations here describe the individual pilot except clear_guns (terrain referee diagnostic gated on direct sight).
- A neural pilot can borrow individual V2 tactical choices. For example, `netm[target+strafe]=PATH` borrows target choice and lateral stick. Every sampled hybrid decision carries the original seven-field `actor_request`, the final `request`, the names of every script-controlled field in `scripted_heads`, and `teacher_reason`. `actor_selected_target` and `request_selected_target` resolve the two target selectors on the same pre-command pilot state. `target` is the eventual motor focus. `motor` is the translated command. Every jump request comes from the actor. Guidance choices are `target`, `aim`, `fire` (fire choice and torso twist), `forward`, `strafe`, and `move` (both movement axes). Selecting `exposed` in place of `target` takes a visible target only when the actor's selected target is hidden and the pilot has a loaded, in-range direct-fire weapon. On other decisions `scripted_heads` excludes the target field. `teacher_reason` is null when all heads stay with the actor. The script evaluates the actor's chosen target when guiding other fields. A UE network pilot accepts the same list via `-CanyonGuidance=target+strafe`. Specify `-CanyonTactics=2` and the same doctrine file to reproduce an arena `netm` configuration. Set `bMotorJink` explicitly in that file, since bare `netm` uses the arena default of 1 and the UE network pilot defaults to 0.
- `fire`: seat, target (selected R contact or -1), mount, weapon, rounds, missiles, beam_damage (emitted, before impact), airborne. Per weapon physics tick; sustained beams produce repeated ticks, not separate volleys.
- `hit`: seat (shooter), victim, region (name), damage (actual armor + structure removed), friendly. Directly linked damage event, including beam ticks.
- `death`: seat (victim), killer, friendly; destruction during a hit.
- `takeoff`, `land`, `air_shot`, `height_shot`, `covered_shot`, `covered_return`: seat, target. Takeoff is powered. A height shot clears a muzzle lane blocked at ground height. A covered shot additionally started with that target hidden. A covered return is verified against the existing strict Canyon jump collector (target loses sight for nine physics ticks after height gain and descent). Land is an actual grounded transition after powered takeoff.
- `seat_result`: seat, team, alive, kills, damage, friendly_damage, spot_damage, takeoffs, air_shots, height_shots, covered_shots, covered_returns.
- `result`: winner_team (-1 draw), winner (A/B/draw), timeout, alive (two team totals), damage, friendly_damage, spot_damage (arrays in arena team order).

The detailed recorder adds fields to schema 1. Consumers should accept the initial smoke files without these optional fields.

- On neural seat decisions, `observation` contains the actual 99 floats supplied to the actor on that decision. The V2 scripted reason comes from its decision branch. The V1 and neural pilot have a null reason. `radio_only` and `track_pos` distinguish a reported estimate from direct sight.
- `motor_mode` is the v2 fight/ducking/covered/repeek/search mode. `leg_yaw_deg` is absolute. `torso_yaw_deg` and `weapon_yaw_deg` are relative to the legs, as is motor.yaw_deg. The pitch fields distinguish requested and achieved pitch. `traffic_yield_s`, `lane_hold_s`, `spot_damage` and `high_route_legs` are cumulative for that pilot.
- `fire_control` is sampled from the actual command translator. `gate` is one of reactor_offline, no_fresh_track, hold, escape, twisting, heat_ceiling, visual_reaction or checked_mounts. The visual reaction gate waits for the pilot to react to a newly exposed target. `effective_fire_choice` is the post-assist choice or -1 if the reactor was offline. `heat_limit_frac` appears when the translator evaluated its heat ceiling, otherwise null. When it reached mount checks, `arm_error_deg` and `torso_error_deg` compare actual optical axes with its led target sightline. `aim_tolerance_deg` is the ordinary mount threshold. Gauss has its own charge/release thresholds. `ally_across_arm` and `ally_across_torso` mirror the original interlocks. `ally_blocked_mounts` and `aim_rejected_mounts` are mount indices that reached and failed those specific gates. The group bit masks `pre_lane_groups`, `post_lane_groups` and `post_heat_budget_groups` bracket the V2 teammate etiquette check and the volley-heat/ghost-heat budget respectively. A bit is weapon group n-1; mounts can share a group. `charged_release_mounts` records explicit Gauss trigger-up releases. Fields for gates the translator never evaluated are absent.
- For a powered flight's `land`, `air_shot_targets` are the contacts aimed at by unguided weapons actually started and emitted in that flight. `screened_from_shot_targets` are surviving contacts in that list whose eyes no longer have terrain LOS to the lander's hull at touchdown. Both are referee measures. Per-seat `landings` and `screened_landings` count those events. A strict covered return can happen during descent, earlier than touchdown.
- Position, firing, health, and outcome records are chronological. A fire row records one emitting mount on one 30 Hz physics tick. `starts` is new cycles. A beam contributes multiple ticks during one burn. Several ballistic pellets or tube emissions can appear on one tick. A hit can occur later and hit someone other than the shooter's selected contact. Snapshot `ready_guns` uses operational grouped, loaded, can-start unguided mounts within the horizontal range of the known track. `clear_guns` additionally tests terrain LOS from that gun's muzzle to the directly visible target's actual commanded aim region, independent of friendly obstruction and motor alignment.
- The file contains no weights. Relative spec paths resolve in the recorded working directory. `assets` fingerprints the original executable, map, collision geometry, checkpoint(s), and doctrine files with size and portable FNV-1a-64. The executable fingerprint identifies the compiled roster and controllers. Replay with `python3 tools/mech-ai/replay_canyon_match.py ARENA RECORD.jsonl`; this checks the fingerprints, regenerates that fixture's pair and verifies the chosen side's entire event stream byte for byte. Gzipped records work as input too.


## Typical study run

Keep a unique private executable for each experiment so old records can be replayed. The recorder writes one file per match and renames it from .partial only after writing the result. The output directory must be new. Use --record-count to collect detailed traces for a small prefix while scoring a larger schedule. For example, this runs 16 paired fixtures per size and records the first two per size, including both sides.

```bash
g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype -Itools/mech-ai \
    tools/mech-ai/teacher_arena.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-session-arena
/tmp/canyon-session-arena Content/CanyonAI/canyon_tactical_map.bin Content/CanyonAI/canyon_geometry.bin \
    8,12 16 785001 4 v2 netm=Content/CanyonAI/pilot.bin --seconds=600 --behavior \
    --record-dir=Saved/canyon-session-records --record-count=2 --csv=Saved/canyon-session-scores.csv
python3 tools/mech-ai/replay_canyon_match.py /tmp/canyon-session-arena Saved/canyon-session-records/8v8-f0-a1.jsonl
```

The enhanced 8v8 and 12v12 pilot study traces occupied roughly 10–20 MB per uncompressed match. For durable storage, gzip completed JSONL files losslessly. Raw decision snapshot counts over-represent changing states because a decision is written on important changes plus a periodic sample. Use windows with timestamps, or compare measured durations, when estimating how often pilots experience a condition.

## Read a match and check an incident

Generate a short Markdown account of a trace or a directory of accounts. The overview keeps supported engagements and ordinary intervals alongside incidents. Each finding includes the pilot, timestamp and raw source line. Use the optional JSON incident list for cross-match queries.

```bash
python3 tools/mech-ai/canyon_match_account.py Saved/canyon-session-records/*.jsonl \
    --out-dir Saved/canyon-accounts --json
python3 tools/mech-ai/canyon_match_library.py Saved/canyon.sqlite index Saved/canyon-session-records
python3 tools/mech-ai/canyon_match_library.py Saved/canyon.sqlite list --fit JM6
```

Use a match ID from the listing to retrieve the original evidence around one decision. The index stores byte offsets into the original uncompressed JSONL and validates the file fingerprint when reading. Keep those files available with the index. The account generator and replay tool can also read gzip archives.

```bash
python3 tools/mech-ai/canyon_match_library.py Saved/canyon.sqlite window MATCH_ID \
    --seat 4 --from 115 --to 125 --limit 20
```

For a proposed change, locate an ordinary counterexample and a failed incident. Compare the pilot's personal contacts and request with the applied controls, actual weapon releases and later hits. Then evaluate the changed pilot on separate side-swapped fixtures. An incident documents one sequence of events. A tournament measures how often the change helps a team win.

For a larger tournament, `--seat-csv=PATH` exports one compact row per mech per game. It includes the exact fixture and side, controller, fit, weight class, jet and precision-jet eligibility, team result, kills, survival, enemy damage, spotting and friendly damage. Side swaps use identical physical fits and spawns. A team's win with a fit in its lineup measures association; a controlled substitution on the same fixture tests a roster change.

For precision-jump comparisons, `--precision-csv=PATH` records one row per team per game for jet-equipped PPC or Gauss fits. It works alongside both the seat export and the detailed recorder. The return counter requires a height-opened release, a measured drop, mutual cover and a grounded landing. The strict counter also requires mutual cover at takeoff. Compare raw counts and rates per takeoff or eligible pilot.

Current traces identify each damaging emission by firing seat, mount, weapon and release timestamp. Physical projectile and missile collisions with the map also produce `world_impact` events. Query `--kind world_impact` in the library and follow `released_at` to the corresponding `fire` row. Beams have a separate emission for each portion of the burn. The precision CSV distinguishes predicted early terrain interception along the release-time muzzle ray (`air_clip_bolts`) from collisions measured when the moving bolt actually stops (`actual_air_clip_bolts`). The latter require the terrain stop to be at least four metres short of the tracked target range at release. Airborne precision damage uses the exact source emission of each damaging hit. Older traces and CSVs retain their original schema and executable fingerprints.

## Native Windows matches

The Windows walker runs a different movement and collision implementation. With `-CanyonPilotLog`, the native engine records pilot requests, world stalls, detours, airborne releases and team results. Add `-CanyonBattleMoveLog` for quarter-second positions, throttle and grounded state. New records include vertical speed, fuel and the seconds whose end-of-frame state was supported or under jet power. Two additional optional fields integrate the actual support and thrust substeps since the previous sample. The support integral includes time in the fuel-recharge branch, even when horizontal motion lifts the capsule off its foothold before the frame ends. Read a completed private match with the same tool from either side of a swap.

```bash
python3 tools/mech-ai/canyon_native_match.py MATCH.log
python3 tools/mech-ai/canyon_native_match.py MATCH.log --jsonl --seat 3 --from 30 --to 40
```

Screen one or more native movement logs for sustained low displacement. The command emits one JSON object per match with living pilot-seconds, counts, and intervals keyed by seat and original log lines.

```bash
python3 tools/mech-ai/canyon_native_stalls.py MATCH.log.gz
python3 tools/mech-ai/canyon_native_stalls.py --seconds 5 matches/*.log.gz
```

The default ten-second window tests the full 3D path against a one-metre radius. `unsupported_1m` requires zero measured foot support and zero powered jet time. `driving_1m` and the wider `driving_4m` require absolute chassis throttle of at least 0.35 on 80% of samples. `low_throttle_1m` allows that much throttle on at most 20%. Categories overlap. Adjacent overlapping windows of the same kind and seat merge into one interval, which can extend beyond the original radius. Deaths and recording gaps break intervals. Older logs without physics substep totals report `null` for those durations and cannot establish unsupported hovering. Use the listed timestamps and a blocked-sweep replay to determine what stopped a pilot.


Add `-CanyonBattleEventLog` to capture each weapon release and each applied damage event, including the actual shooter, victim, mount, weapon, armor and structure loss, and whether the hit killed the victim. Native beam damage arrives in ticks. Multiple rounds can be airborne from the same mount. Native event time and mount identify the firing seat and weapon but cannot uniquely match every impact to a particular launch.

The native reader retains engine log line numbers and identifies the evidence available for each incident. Native streams have their own format. The gym's exact per-hit provenance and terrain visibility probes come from the arena recorder.

### Native scripted versus neural seats

For a private mixed match, `-CanyonPilotTeam0=v2 -CanyonPilotTeam1=network` selects the tactical decision source for each side. Both sides inherit the command layer and doctrine defaults chosen with `-CanyonPilot` and `-CanyonTactics`; the two doctrine files can override each team's settings. The study uses `-CanyonPilot=v2 -CanyonTactics=2` and the same steady-fire doctrine on both teams for its matched comparison. Exchange the team selectors and keep the seed fixed for the return leg. Without team selectors the usual single pilot applies to both teams.

The network uses the packaged generalist unless `-CanyonNetworkWeights=PATH` supplies a private checkpoint. Relative paths resolve against the experiment package's project directory. The recorder logs the selected decision source and any explicit checkpoint path. An external manifest stores the checkpoint hash for exact reruns.

### Native movement sweep contacts

Add `-CanyonSweepLog -CanyonSweepSeats=2,4,7 -CanyonSweepFrom=90 -CanyonSweepTo=101` to a private native Canyon match to log the blocking results returned by the actual walker movement sweeps. The time window uses inclusive match-clock seconds. Without selectors, the flag observes every seat from 0 through 10 s. Without the flag, movement and combat samples retain their usual format.

Each `blocked_sweep` record gives the seat making the move, the movement phase, attempted world-space XYZ displacement in centimeters, the swept capsule normal, the impacted surface normal, the engine-reported fraction of the attempted move, and whether the capsule started penetrating. Blockers have a category, world-relative component path when available, and a roster seat if the actor is a participating walker. A blocking step attempt can subsequently be reverted. Multiple returns in one physics frame share the same match timestamp and preserve original log order. `phase chassis` is the initial drive attempt. Vertical support and slide movement have their own phases. Visibility, weapon traces, steering probes and support queries are outside this stream. A window with zero returned hits does not rule out a steep slope, speed loss, a controller stop or an unswept constraint.

```bash
python3 tools/mech-ai/canyon_native_match.py MATCH.log.gz --jsonl --kind blocked_sweep --involves 7 --from 94.75 --to 98
```

The optional native pilot can yield after sustained reciprocal chassis contact. Set `-CanyonMutualYieldMask=1` for team A, `2` for team B or `3` for both. The default mask is zero. With `-CanyonPilotLog`, the match account reports unsuccessful exit checks, which pilot took a clear lane and how far it moved from its starting position by the end of the yield. Either pilot can be selected with `--involves`.

```bash
python3 tools/mech-ai/canyon_native_match.py MATCH.log.gz --jsonl --involves 1 --kind mutual_yield --kind mutual_yield_no_exit --kind mutual_yield_end
```

## Reviewing a Canyon skirmish

On the hangar Home screen, **Play 2v2** and **Play 8v8** deploy your selected mech. **Watch 2v2** and **Watch 8v8** spectate the same pilot controller on both teams. All four buttons record the match from the Canyon Skirmish drops. **Repeat last 2v2 seed** repeats the starting draw. During a recorded match, the **Bookmark duel exchange** binding (default **U**) marks a moment for review. In the cockpit it marks your wingmate. In free flight it marks the selected seat, or the whole match when no seat is selected.

Choose **Match Recordings** in the hangar, open **Review.html** in that folder, and select a match log. Choose the seat and use **Jump to event** or scrub the time slider. The overhead view shows the spectator’s measured positions, including enemies hidden from the selected pilot. The contact and radio fields show what that pilot knew. The pilot's latest decision, information, and requested controls appear beside it. A dashed line indicates the maneuver destination when available. The survey describes ground relief. For a weapon obstruction, consult the recorded lane check. The timestamp and source line let you inspect the original evidence. The gunner check records the requested contact, selected shot target, aim or ally obstruction at each mount, and whether a charged Gauss was waiting for a PPC at the sampled instant. The exchange summary counts releases and impacts separately. A projectile can land after the maneuver that launched it ends. The four- and twelve-second windows describe later outcomes. They can include both pilots’ subsequent decisions.

Windows playtests save recordings under `%LOCALAPPDATA%/MechPrototype/Saved/CanyonWingmate/Matches` so successive builds open the same matches. Runs with `-USERDIR` and editor sessions use their own `Saved/CanyonWingmate/Matches` directory. Each match has its own file, including matches ended by returning to the hangar. On the command line, use `-CanyonBattle=2v2 -CanyonWingmateTeam=0` for team A, `=1` for team B, or `=both` for both teams. Use `-CanyonWingmateRecord` to record the original pilot. `-CanyonBattleSeed=N` keeps the physical fixture fixed for a comparison.

To generate a chronological text account or a portable review with a match already loaded, run these from the checkout.

```sh
python3 tools/mech-ai/canyon_wingmate_account.py MATCH.log --seat 1 -o wingmate.md
python3 tools/mech-ai/export_canyon_wingmate_review.py wingmate.html --log MATCH.log
```

For synchronized spectator footage, put the encoded native movie beside the exported HTML and add `--video MATCH.mp4 --camera FRAMES/FrameManifest.csv`. Use the log and movie from the same capture. The review clock then controls the camera, overhead map and evidence together.

In an 8v8 opening, a leading bot can ease off to keep its partner within supporting distance. A light mech can scout farther ahead. Look for `pace_wingmate` in the command overrides to distinguish a deliberate speed reduction from a mech losing speed on the terrain. The opening pace limit ends at first team contact.

### First 2v2 playtest

The experimental seats select their own target, firing approach and movement intent. A maneuver can commit a seat to a trade, find a short supporting angle, cool in cover, withdraw or rejoin its partner. A pair with a late numerical lead and no fresh contact can assign one seat to hold and one to return. A human can serve as the anchor. The pilot uses the native chassis and gunnery controllers. A sampled gunner check and an actual weapon release appear as distinct records.

On seed 2226726 with a 90-second clock, seat 0 held and seat 1 returned from 144.5 m away to 31.6 m. They dropped the order when contact returned at 55.2 s. On seed 942521, seat 1 selected a 15 m cover pocket at 24.23 s, then abandoned the move at 25.73 s after two checks found the pocket exposed. These are examples to inspect from both cockpits.

The November 26 Windows pilot won 20 of 48 games against the original pilot and 10 of 24 against scripted V2 on separate, side-swapped 180-second fixtures. At the cockpit’s 90-second clock, it won 23 of 48 against the original pilot. Six of those games recorded both an anchor and a returning pilot. One earlier 80-game comparison isolated braking as a source of lost matches. On the same short-flank policy, withholding the brake whenever support was absent won 27, while braking on every in-place trade won 37. The playable version preserves an existing retreat order when an unsupported trade would expose the pilot. Keep the ridge fixtures and inspect cover mistakes and missed releases before generalizing the pilot to larger teams.

The native evaluation schedules, full logs and score summaries for this pass are in `Saved/CanyonAI2017/experiments/wingmate-ridge-v1`. The reproducible scenario and observation regressions are `tests/canyon_wingmate_maneuver_tests.cpp` and `tests/canyon_wingmate_tests.cpp`. Both run from the project root against the shipped Canyon survey and fitted geometry.

### Covered Gauss and PPC volleys

In a Canyon skirmish, a pilot with a usable Gauss and PPC fit can choose a nearby ridge, charge behind it, jump, release the ready guns together and drop. Open-lane trades can also synchronize the guns. In the viewer, select the wingmate and use **Jump to event** to inspect the charge, lift, drop and landing. The raw `ridge` records carry the maneuver episode, target, mount mask, charge state, fuel and planned rise. A drop marked `volley_emitted` means the expected mounts emitted. The individual `CanyonBattle fire` and `hit` records give the release times and what the shots hit. The landing check uses terrain and the threats the pilot knows about.

On a planned ridge jump, the gunner keeps the intended opponent in its sights while the pilot can personally see it. The normal visual reaction, weapon alignment and barrel checks still determine when it can release. Wing cover on the decision record requires a fresh ready-lane report from the paired pilot. In new recordings, the **Last ridge jump** entry shows why the pilot dropped, how many command frames tracked the planned opponent or another visible enemy, and whether the pilot requested the complete volley. Use the fire events to confirm which mounts actually discharged.

The Windows playtest `d6b06824d659` ran eight 90-second seeds on both sides with Elite aim. The same binary ran each fixture again with `-CanyonWingmateSeparateGuns`, which disables the ridge maneuver and coordinated trigger. With coordination, both fitted PPCs fired on the same native frame as 144 of 164 Gauss releases, including 42 airborne volleys. The comparison recorded 2 of 138, including one airborne volley. The coordinated pilots won five matches and the comparison pilots won six. Of 38 deliberate takeoffs, 21 emitted the full volley before dropping and 13 finished with a confirmed covered landing. The logs and side assignments are in `Saved/CanyonAI2017/experiments/wingmate-alpha`.
