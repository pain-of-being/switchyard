# Which enemy should a Victor aim at during a jump?

**Keeping the original target while it is personally visible recovered every empty launch on the six reserved sites.** The gunner now has an optional airborne target request. It applies only during the committed lift and only against a personally visible enemy. A pilot still waits out its sight reaction, moves its weapons onto a legal firing line and requests a synchronized volley. An ongoing beam keeps its original target. A new victim gets a fresh aim-section choice.

| Reserved-site outcomes per 160 assigned peeks | Original seed, baseline → committed target | Fresh seed, baseline → committed target |
|---|---:|---:|
| Launches | 88 → 88 | 90 → 90 |
| Same-frame Gauss + two PPCs followed by a covered return | 22 → 88 | 18 → 90 |
| Mean exposure per assignment | 2.00 → 1.82 s | 2.10 → 1.89 s |
| Mean focal damage dealt | 4.81 → 18.78 | 3.94 → 19.34 |
| Mean focal damage taken | 4.84 → 4.34 | 5.66 → 5.03 |
| Mean wingmate damage taken | 111.69 → 111.72 | 111.45 → 111.82 |
| Terrain-clipped rounds | 0 of 66 → 6 of 264 | 0 of 54 → 4 of 270 |

The comparable training-site result was 177 → 251 volleys followed by covered returns on 251 launches from 384 assignments. Both comparisons used the same compiled binary and byte-identical starting records. All emitted focal rounds passed the personal-sight and reaction check. The focal pilot dealt zero friendly damage. The terrain-clipping measure flags a world impact before 90% of the range to the nearest opponent. These trials prescribe one maneuver from an already-arrived pocket, so their success rate describes the motor after arrival.

For example, on ridge 03, side 0, fresh report, covering wing, ready guns, repetition 0, the baseline launched against seat 2 at 0.77 s, selected seat 3 in the air, then landed empty at 5.30 s. With target commitment, all three weapons discharged against the pilot's personally visible seat 2 on frame 49 at 1.63 s. It stopped the attack on the following control sample and recorded a covered landing at 4.90 s.

## Comparison with a shot at a second enemy

The coordinated four-Victor trial had 66 empty launches on the six reserved ridge sites. In each, the gunner saw a different enemy while the ridge controller wanted the original one. We compared an optional change that allows a shot at the newly seen enemy only while the original is obscured. The Victor must already be airborne and have completed its own sight reaction. The candidate keeps the charge, expected mounts, heat, aim, friendly-fire and barrel-clearance rules of the existing volley controller. It uses the original target and other known threats to assess its landing. Each trial begins at an assigned ridge pocket with Elite aim.

| Assigned peeks | Training sites, original seed | Reserved sites, original seed | Reserved sites, fresh seed |
|---|---:|---:|---:|
| Admitted starts | 384 | 160 | 160 |
| Launched, baseline and candidate | 251 | 88 | 90 |
| Complete volley and covered return, baseline → candidate | 177 → 199 | 22 → 22 | 18 → 18 |
| Mean seconds exposed per assignment | 2.23 → 2.22 | 2.00 → 2.00 | 2.10 → 2.10 |
| Mean damage dealt per assignment | 14.36 → 14.71 | 4.81 → 4.81 | 3.94 → 3.94 |
| Mean damage taken per assignment | 5.83 → 5.73 | 4.84 → 4.84 | 5.66 → 5.66 |

The extra 22 volleys all came from ridge 11. In one, seat 0 prepared a jump against seat 2, saw seat 3, and discharged all three guns at it on the same simulation frame. Its confirmed drop at 1.60 s recorded the actual shot target as seat 3 and its landing at 4.90 s was covered. Across 544 original-seed assignments, every one of the 221 confirmed volleys matched all three observed emissions in target and frame. Every round had personal sight and a completed reaction. No prior successful volley was lost. The 1,088 hold and walk-out control outcomes and all starting records matched the archived baseline exactly.

The reserved sites exposed a different error. During the 66 empty jumps, the gunner had 2,379 airborne frames with a charged Gauss, both PPCs ready, clear barrel-to-hull or cockpit rays and a completed reaction to its chosen alternate enemy. At *every one* of those command samples the assigned target was also personally visible. The fallback correctly retained its original commitment, but the gunner had aimed elsewhere. The eligible window alone does not imply that a shot would pass fine aim or the joint weapon check. Ridge 03, side 0, fresh report, covering wing, ready guns, repetition 0 shows this at 1.57 s. The gunner had selected seat 3 while the pilot had committed to seat 2.

The seeds were 20261127 and 27112830, with two repetitions and ten-second outcomes. The six reserved locations were already used in previous studies. The fresh seed changes aim and simulation randomness at the same locations. The headless simulator models its own jump physics. Full-game evidence is recorded separately by the Windows team.

## Refitting the decision to peek

Two shallow decision trees were fit on the improved motor's 384 training starts and three matched continuations per start. Inputs were report age, reported range, wingmate support, weapon readiness, heat and fuel. The fitted trees were then frozen for both evaluations. In each reserved-site sample, the [research selector](research-policy.json) chose 144 peeks and 16 holds. The prior cockpit-only research selector chose 64 peeks and 96 holds.

| Selector on the committed-target motor | Covered volley returns | Mean exposure | Mean damage dealt | Mean damage taken |
|---|---:|---:|---:|---:|
| Prior, original seed | 54/160 | 1.07 s | 11.53 | 1.00 |
| Refit, original seed | 88/160 | 1.82 s | 18.78 | 4.34 |
| Prior, fresh seed | 50/160 | 1.00 s | 10.66 | 1.00 |
| Refit, fresh seed | 90/160 | 1.89 s | 19.34 | 5.03 |

The refit made more damaging peeks and took more return fire. On these starts its outcomes matched always asking for a peek: the 16 holds it chose were starts where the motor would have declined to launch. That gives little evidence of tactical timing on a moving battlefield. This selector remains an offline research artifact. [Full scores and the fixed-action comparisons](selector-transfer.json)

## Reproduce the comparisons

Build the trial using the command in the [previous experiment](../victor-ridge-choice/README.md). Run it with a different output directory for each arm. Add `--prefer-primary` for target commitment, or `--airborne-fallback` to test the obscured-target alternative. Both options together produced the same volley counts as commitment alone. Adding the fallback reduced mean training-site damage from 21.11 to 19.45 and had no effect on the reserved sites. For the fresh sample, use `--seed=27112830 --split=test --arms=ridge`.

```bash
"$bin" --sites=docs/experiments/victor-ridge-choice/sites.csv --out="$run" \
  --wing='VTR-DS 2xPPC + Gauss' --enemy='VTR-DS 2xPPC + Gauss' --enemy2='VTR-DS 2xPPC + Gauss' \
  --coordinated --reps=2 --window=10 --threads=7 --seed=20261127 --selftest --split=all --allow-test
```

The native-style volley command and per-barrel emissions are separate events. The controller records a fallback request, followed by the confirmed shot target after all expected mounts have emitted. Raw start records, outcomes, movement samples and events are in `Saved/Training/airborne-fallback-dv5B2r5a`. The original coordinated baseline is in `Saved/Training/four-victors-POyget5a/paired`.

To reproduce the fit, use all three arms with the committed target and the original seed. Then run `python tools/mech-ai/train_victor_ridge_choice.py fit "$run/decisions.csv" --cockpit-only --out "$model"` in the training Python environment.
