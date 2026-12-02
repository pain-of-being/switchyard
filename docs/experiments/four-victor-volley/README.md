# Four-Victor ridge training, November 27

All four seats use VTR-DS with a Gauss rifle and two PPCs. Only the focal pilot changes motors. One wingmate covers or withdraws and the two defenders hold position and can fire under Elite cockpit-sight and reaction rules. Each ten-second decision starts with a fresh or stale report and ready or recycling weapons. Both sides and both motors use seed 20261127, two repetitions, and the same 18 sites as the previous study. Six sites were reserved during fitting. They have appeared in earlier research.

For the new motor, the experiment assigns an already-arrived ridge episode in the game’s wingmate controller. The controller owns precharge, lift, grouped release, drop and landing. The headless gunner supplies the aim command, current visual confirmation gates live barrel queries, and the headless arsenal applies the Windows all-mount veto. The simulator still uses its own physics, collision and gunner selection. These trials bypass approach and are separate from complete launcher matches.

Both motors passed the fixture determinism check. The starting records were byte-identical across motors. There were 544 admitted starts, with 32 rejected, and 1,632 continuations per motor. Hold and walk-out decision rows matched across motors. No focal precision release failed the personal-sight and reaction check in either run.

| Held-out assigned peeks | Previous training motor | Coordinated motor |
| --- | ---: | ---: |
| Starts | 160 | 160 |
| Launched | 156 | 88 |
| Fired a full volley within one frame | 0 | 22 |
| Fired and returned to cover | 156 | 22 |
| Mean exposure per assigned peek | 2.46 s | 2.00 s |
| Mean damage dealt by focal pilot | 31.06 | 4.81 |
| Mean damage taken by focal pilot | 3.00 | 4.84 |

The old motor released the three weapons a median of 13 frames apart. All 66 coordinated rounds came in 22 same-frame airborne volleys. The 138 other assigned peeks ended with 66 empty peeks after liftoff, 38 losses of cover, 20 exposed approaches, and 14 expired tracks. The first two exposure checks are against the pilot’s reported target and known threats. An admitted physical start can still fail them.

In all 66 empty peeks, the gunner had at least one observed airborne window with charge, both PPCs ready, clear terrain lanes and a completed reaction to a **different** enemy. None had that combination on the committed opponent during lift. On ridge 03, side 0, fresh report, covering wing, ready guns, repetition 0, the pilot lifted for target 2 at 0.77 s. It saw target 3 at 1.23 s and had clear lanes to it at 1.57 s. Its charge expired and it landed empty at 5.30 s. These command inputs describe a potential visible shot. Final authorization also checks aim, friendlies, heat and the physical barrels after movement. [Paired trace excerpts](paired-examples.jsonl.gz) · [Control excerpts](control-examples.jsonl.gz)

A new shallow selector trained on 384 starts and was evaluated on 160. Inputs were contact age, reported range, wingmate duty, own weapon readiness, heat and fuel. The selector receives no surveyed rise, hypothetical ground lane, or enemy state. Terrain queries still assist maneuver execution. It chose 96 holds and 64 peeks. Mean exposure fell from 2.00 s for always peeking to 1.15 s, with the same 4.81 HP mean enemy damage and own damage falling from 4.84 to 1.00. Mean wingmate damage taken rose from 111.69 to 113.09. The trained model remains a research checkpoint. The next comparison is to hold the target on sight, abort early, or deliberately switch to the newly seen enemy while preserving the personal reaction and native all-mount gates. [Policy](policy.json) · [Results by site](results.json)

## Reproduce

Use the simulator build command in the prior Victor experiment, and run once per motor with the following arguments. Use an empty output directory for each run. Add `--coordinated` for the new motor. The fixture uses two repetitions and a ten-second horizon.

```sh
"$bin" --sites=docs/experiments/victor-ridge-choice/sites.csv --out="$run" \
  --wing='VTR-DS 2xPPC + Gauss' --enemy='VTR-DS 2xPPC + Gauss' --enemy2='VTR-DS 2xPPC + Gauss' \
  --split=all --allow-test --seed=20261127 --reps=2 --window=10 --threads=7 --selftest
python tools/mech-ai/train_victor_ridge_choice.py fit "$coordinated/decisions.csv" --cockpit-only --out "$model"
```

Full run records are in `Saved/Training/four-victors-POyget5a` in the training checkout. The archived [coordinated decisions](paired-decisions.csv.gz) and [original-motor decisions](control-decisions.csv.gz) retain all three alternatives at each admitted start.
