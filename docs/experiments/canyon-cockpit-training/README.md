# Canyon cockpit and movement trials

On November 27 we compared target commitment, contact knowledge, and movement at the ordinary Elite settings. The pilot's first-shot reaction was 190 ms and its steady tracking wander was 0.075 degrees. Training and evaluation used the C++ simulator. The Windows captures supplied actual trigger requests, emissions, hits, movement and qualified ridge returns.

## Replaying a firing decision

Open a match in the Wingmate review, select a pilot, and seek to its shot. The map shows the referee's positions. The cockpit snapshot shows seats in the observer's sight, personal radar returns, allied R spots, the selected HUD target and scan fraction. The ready, charging, charged and firing lists use zero-based mount indices. A player seat in a new recording has a quarter-second cockpit stream. Four-mech recordings use that cadence on every seat. Large-team bot motor samples include the same fields once a second.

A gun's target and HUD selection can differ during the R switch cooldown. A target-change event includes remaining reaction time and the first later trigger request. For actual shot time use the walker's per-mount fire event. A ground trace with no personal sight can demonstrate precharging before acquisition. To confirm a covered return, check the landing and the coordinator's line-of-sight test against the reported target.

From the training checkout, compare recordings with the actual mounted fit and source lines retained.

```bash
python3 tools/mech-ai/canyon_trade_reference.py first-match.log second-match.log --json trade-windows.json
```

On two archived human Victor rounds, 10 of 14 Gauss releases were grouped within 100 ms of both PPCs. In those same rounds, the other two pilots with that exact fit grouped 2 of 14. This small reference describes those people and matches.

## Target commitment in a crowd

With two opponents in sight, the initial gunner frequently changed to B and back to A before pressing the trigger on B. The revised rule waits one existing reaction interval for an incidental new preference to persist while the current opponent remains personally visible. A teammate designation, loss of sight, or a committed beam or jump keeps its own targeting rules. After choosing a new opponent, the usual aim and trigger gates still apply.

| Held-out mixed teams | Original unfired returns within 250 ms | Narrow fallback-only rule | Persistent incidental choice |
| --- | ---: | ---: | ---: |
| 12 8v8 drops | 1,641 | 1,852 | 913 |
| 10 12v12 drops | 3,229 | — | 1,081 |

These were 150-second skirmishes with identical seeds across arms. The first three development seeds were excluded from the table. A return means a pilot chose A, then B, then A again before requesting a shot at B. In 8v8, enemy damage moved from 33,187 to 33,978 and friendly damage from 822 to 753. In 12v12, enemy damage moved from 45,183 to 42,565 and friendly damage from 1,123 to 1,017. A movement or visibility change can alter the rest of the match. The paired tests in `tests/canyon_gunnery_tests.cpp` isolate a disappearing target, a brief alternative, a lasting preference and a team designation.

## Training on what the pilot can observe

The eight-update feed-forward TorchRL trial collected 82,711 living-seat transitions. C++ and Torch agreed on the exported policy's discrete choices on 1,024 8v8 and 1,536 12v12 observations. We evaluated 32 held-out official-drop games at each size against the same scripted opponents, swapping the side for the matched fixtures. An unsupported advance means requesting more than .25 forward outside escape mode, with no reported covering ally, at least two known local threats and more threats than nearby friends plus the pilot.

| Official drops | Stock pilot | First TorchRL experiment | TorchRL with .04 cost |
| --- | ---: | ---: | ---: |
| 8v8 unsupported advances / threat observations | 337 / 22,807 | 425 / 23,285 | 369 / 23,330 |
| 12v12 unsupported advances / threat observations | 540 / 37,565 | 804 / 36,410 | 479 / 37,683 |
| 8v8 wins / draws / losses | 9 / 0 / 23 | 12 / 1 / 19 | 10 / 0 / 22 |
| 12v12 wins / draws / losses | 16 / 0 / 16 | 14 / 0 / 18 | 14 / 0 / 18 |

The `teams-drop` evaluation suite selects the surveyed Canyon drop-start rows from the regular teams benchmark. The opt-in `--unsupported-advance-cost` training experiment charges exactly the forward decisions identifiable from the actor's capped counts of local threats and nearby allies and its reported support. Escape remains available. Cost zero reproduces the regular PPO objective.

All three pilots saw the same 64 held-out drops, teammates and opponents. The cost reduced unsupported forward decisions at both team sizes relative to the first PPO pilot. Against stock, it reduced the rate in 12v12 from 1.44% to 1.27%, and increased it in 8v8 from 1.48% to 1.58%. Both experimental checkpoints remain in training. The simulator and exported network agreed on 1,024 8v8 rows and 1,536 12v12 rows for the second checkpoint.

```bash
python tools/mech-ai/canyon_torchrl.py --library /path/to/libcanyon.so --updates 8 --horizon 192 --unsupported-advance-cost .04 --out /tmp/supported.bin
/path/to/eval_canyon /tmp/supported.bin Content/CanyonAI/canyon_tactical_map.bin 2 514731 4 teams-drop Content/CanyonAI/canyon_geometry.bin callouts
```

## Optical reactions and the next ridge trial

The training gunner records component pose in its personal optical sample. A pilot that first finds a target on radar waits for optical motion before leading a shot. In the controlled test an 85-degree torso and leg turn previously moved the immediate aim point 3.67 m. With delayed optical pose the immediate change was zero and the response still arrived after the reaction interval. Run the standalone regression from the repository root.

```bash
g++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_optical_pose_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-optical-pose
/tmp/canyon-optical-pose
```

Two launched-build Victor recordings had 24 Gauss releases each and every one grouped with both PPCs within 100 ms. The first seed had two deliberate ridge jumps and one covered landing. The second had none in 90 seconds, although ordinary jump behavior produced 12 airborne triples. The next training version retains the charge-expiry check and removes the second prelaunch muzzle projection. Personal sight, reaction time and airborne muzzle clearance still determine release. Evaluate covered returns, empty exposures and damage taken on the same seeds before choosing a public version.
