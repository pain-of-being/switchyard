# Choosing a Victor ridge maneuver

The experimental pilot flies a Victor Dragon Slayer with a Gauss rifle and two PPCs. Its decision at a covered start is to hold, attempt one short ridge volley, or drive up and trade. The existing motor controller executes the maneuver. Performance measures concern this single commitment and its consequences during the trial window.

## Protocol fixed before running the trials

Each matched set uses the same simulator state and Elite aim for all three choices. The defender can return fire. Cross fresh and stale target information with a covering or withdrawing wingmate and ready or recycling weapons. Exchange team assignments. Keep all three alternatives and both assignments of each site together in its original split.

The site list was selected from the baked Canyon map with a fixed survey seed of 9027767, independent of pilot behavior. Shooter starts are at least 185 m apart. The Victor's eye starts behind cover from the primary enemy's hull and cockpit, and its hull is screened from the enemy's eye. Raising all three muzzles by 11 m opens a terrain line to that hull. A walkable forward segment of at most 34 m also opens a ground firing lane. The accompanying wingmate starts with a terrain sightline. Execution under fire can still fail. Every third accepted site is held out, yielding 12 training sites and six evaluation sites.

The training score assigns one point to each HP of enemy damage from the Victor up to one nominal 35 HP volley. Own and partner damage taken each cost one point per HP. Each second with an open enemy sightline costs three points and each ridge-clipped precision bolt costs two. Finishing exposed costs six points. A same-frame release of Gauss and both PPCs earns five points if the Victor also dealt enemy damage during the window. These weights express a preference for a short effective trade and for protecting the wingmate. Report the raw outcomes alongside the score. Win and controller identity are excluded from the score.

Fit separate shallow decision trees to the differences in score between each active maneuver and holding at the same start. Use only information available at commitment to the Victor. Choose hold unless a candidate predicts a gain of more than two points. Compare with always holding, always peeking, always trading, the best constant choice on training sites, and the hindsight best of the three on each held-out start. Hindsight is an upper bound. Review anonymous held-out alternatives without showing the winner, score or model selection.

The exposure term describes physical visibility to a living enemy. Actual detection by the opposing cockpits is recorded separately. The score caps the Victor's damage and values having its partner survive. Raw team damage and sensitivity to the wingmate and exposure weights are diagnostics for that choice of priorities. A trial that ends exposed is marked at the horizon, regardless of what might happen later.

## Outcome on November 26, 2026

The trial used a Victor and a Locust against two Atlas defenders. A training-only selector chose among the three recorded continuations from a single covered start. It learned from 960 starts on 12 ridges. On the six reserved ridges, 400 starts passed the physical checks. At ridges 09 and 12 the Locust could not find a walkable withdrawal route away from its report, so all 80 withdrawal starts at those sites were excluded. All 4,080 executed continuations have 30 Hz traces and weapon events. Each runs up to ten seconds and can end earlier if combat ends.

| Choice on held-out starts | Mean score | Victor enemy damage | Victor damage taken | Wingmate damage taken | Wingmate enemy damage | Open enemy line (s) | Actually seen by enemy (s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hold every time | −39.39 | 0.04 | 0.00 | 36.86 | 17.43 | 0.78 | 0.29 |
| Peek every time | −31.10 | 30.20 | 14.50 | 37.05 | 17.75 | 3.00 | 2.40 |
| Walk out and trade every time | −123.24 | 37.77 | 88.03 | 36.04 | 18.85 | 6.85 | 6.69 |
| Learned choice | −29.70 | 25.49 | 10.30 | 36.87 | 17.39 | 2.53 | 1.93 |
| Best choice with outcomes visible | −22.87 | 23.43 | 1.73 | 36.88 | 17.41 | 2.40 | 1.82 |

The selector chose 322 peeks, 78 holds and zero walk-outs. Always peeking was the best constant choice on the training ridges. The selector gained 1.40 points per held-out start over that baseline, with lower damage both dealt and taken. It improved on two ridges, matched on three and lost on one. A descriptive 95% interval from resampling six sites with replacement ran from −2.44 to +5.63 points (30,000 draws, seed 20261126, weighting by the number of admitted starts). This is a small geographic sample. Doubling or halving the fixed policy's exposure and wingmate cost one at a time left the pooled gain positive. The experiment provides little evidence of better wingmate protection. A walk-out stayed at the firing lane once it arrived. A brief ground peek followed by a retreat is a different maneuver.

The largest decision split was estimated rise to clear all three muzzles, around 7.9 m. On higher crests the selector also used the wingmate's radio duty and distance to a walking lane. Contact age and weapon readiness appeared in gain estimates, but neither feature alone changed the chosen maneuver when geometry and wing duty were fixed. Distance and rise are precise estimates from the baked terrain queried against the pilot's report. Their precision is an advantage over human visual estimation. Current unseen enemy coordinates are excluded from selector inputs.

**Volley timing.** Of 400 assigned peeks, 393 launched, released one Gauss round and both PPCs in the air, and returned to cover. All 393 had a release spread of at least one 30 Hz frame. The median spread was 13 frames (0.43 s), and 89 were within three frames (0.10 s). Gauss tied for or was the last release 380 times. More broadly, all 9,061 recorded precision releases across both splits had personal sight of the selected enemy and passed its reaction timer. The aim and reaction profile was held fixed across arms. The trial uses the headless poptart assist for execution. The Windows pilot can also call the wingmate volley coordinator and uses different jump physics. This trial measures the training motor on these starts.

**Reading the traces.** Decision 9, run C shows the reported behavior. Both PPCs fired at 0.63 s, then the Gauss fired at 1.37 s. The shots dealt 35 HP without return damage to the Victor, so the score rewards a useful peek despite the long gap. Decision 3 shows a poor commitment. Run A, the selected peek, dealt 35 HP and took 61.08 HP while the withdrawing Locust took zero. Holding would have kept both undamaged in the window. The shots were legal and well grouped there. The decision to expose was the error.

**Reproduction.** From the ai-training checkout with the Canyon map assets and Python environment (NumPy and scikit-learn 1.9.1), use a fresh output directory.

```bash
run=$(mktemp -d)
g++ -std=c++17 -O3 -march=native -pthread -Wall -Wextra -Werror -pedantic \
  -ISource/MechPrototype -Itools/mech-ai tools/mech-ai/victor_ridge_trials.cpp \
  Source/MechPrototype/ChassisModel.cpp -o "$run/victor_ridge_trials"
"$run/victor_ridge_trials" --sites=docs/experiments/victor-ridge-choice/sites.csv \
  --split=all --allow-test --reps=5 --window=10 --threads=12 --seed=20261126 \
  --selftest --out="$run/trials"
python tools/mech-ai/train_victor_ridge_choice.py fit "$run/trials/decisions.csv" --out "$run/model"
python tools/mech-ai/review_victor_ridge_choice.py "$run/trials" "$run/model" "$run/review"
```

The exported trees reproduced scikit-learn's predictions on every held-out start. Rebuilding produced the same binary. Independently repeating 48 continuations on ridge 03 with three threads reproduced the start records, outcomes, events and ticks byte for byte. The archive includes the records, source dependency snapshot, site list, map hashes and portable policy.

## Independent trace review

Gemini reviewed twelve anonymized three-way comparisons, selected by starting conditions before considering outcomes. It saw the time of releases, terrain strikes, sightings, recovery and incoming hits. The file withheld damage magnitudes, scores, selector predictions and maneuver labels. The reviewer picked the same alternative as the selector in seven of ten decisions where it expressed a preference. It left decisions 3 and 4 indeterminate because the hit times alone could not establish the cost of taking fire. This is an AI review. A human judgment about how convincing these choices feel remains open.

| Decision | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Blind preference | C | C | ? | ? | B | C | B | B | C | C | A | B |
| Learned choice | C | C | A | B | A | B | B | B | C | C | C | B |

Decision 11 illustrates a genuine preference difference. The reviewer preferred the ground maneuver, which dealt 25 HP while exposed for 0.13 s. The selector chose the peek, which dealt 35 HP while exposed for 1.70 s. The Victor took zero in both. This is a useful case to judge in the viewer before revealing the scores.

The next experiment should put the live pilot's coordinated release and the training motor through identical starts. Record when the Gauss is charged, both PPCs are ready, all three barrels have a lane, and the sight reaction completes. Then compare the first legal release frame and actual release frames. Test clean short volleys, honest aborts and time exposed before fitting the choice policy again.
