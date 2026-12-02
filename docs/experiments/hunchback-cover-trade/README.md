# Hunchback ground trades on Canyon Network

**Disposition.** Keep this as an opt-in training drill. The jetless HBK-4P Partyback can finish its laser burn, reverse into a position it has physically visited, let its grouped lasers recycle, and walk out on a fresh personal track. The fitted decision helped on some ridges. The default Wingmate also has a partner, an assigned job, and changing firing lines. Its ordinary skirmish opportunities were scarce and produced mixed trades.

## The matched experiment

The source snapshot comes from the published 0.8.0 / bd55a30ab5ae release. Both sides use Elite aim, normal 30 Hz drive and weapon physics, the retail Canyon terrain, and fitted body and mount geometry. The main matchup is an eight-medium-laser Hunchback against a three-UAC/5 JagerMech. The 1v1 panel uses the regular V2 teacher with the steady-fire doctrine on both sides.

An independent ground survey selected 36 physical locations at least 220 m apart. At the start, terrain screens both fitted cockpits. A short walkable line leads to a position where both cockpit rays, at least five Hunchback muzzle rays, and at least two Jager muzzle rays can reach the opposing fitted hull. A preliminary one-way survey produced firing lips that gave the planted Jager zero return damage. Requiring reciprocal mounted rays addressed that fixture error.

At each accepted start the Hunchback physically walks out and acquires the opponent through its own cockpit samples. The ready condition begins with cold guns. The other two conditions begin after eight or 24 real medium-laser starts, once the last burn finishes. Its arsenal supplies its actual heat and per-mount readiness. The main preparation keeps the Jager’s guns quiet until commitment. A separate pressure panel lets it fire throughout. Every arm at a given start copies the same simulator state and RNG state. The 12-second continuation ends early when combat ends. The opponent either holds its feet or runs its regular locomotion.

The standard motor, standing at the firing spot, reversing into the visited pocket indefinitely, and repeatedly traversing the preset survey path provide controls. Two additional arms must recover the pocket themselves. They sample their own ground positions at intervals of at least 1.1 m and use a recent personal sighting and terrain to check previous footfalls. The motor changes drive and steer. The command layer retains both laser banks, aim, reaction delay, cooldown, heat and line-of-fire checks. One arm repeats the cycle while eligible. The other gives control back after its first return volley and subsequent reverse.

Fit a decision stump on 22 physically admitted training sites out of 24, three seeds, three gun states, and both defender duties. Each physical site gets equal weight. Candidates are the regular motor, a remembered cycle, and a single cycle. Inputs are reported target range, own heat and ready fraction, and distance to a remembered pocket. The score is enemy HP dealt minus own HP taken minus seconds with an enemy terrain sightline. A split needs six sites on each side and a two-point improvement over the best constant. The fitted rule uses the remembered cycle when its pocket is more than 15 m behind the Hunchback and otherwise keeps the regular motor. The rule was saved before running the reserved sites. It achieved +9.00 points in leave-one-site-out training refits.

## Twelve reserved sites

All 12 sites admitted starts. Three seeds, three gun states and both defender duties gave 216 matched decisions, including two seeds unseen during fitting. Damage numbers are mean physical HP per decision. Visibility is geometric exposure to a live opponent. Survival is measured at each continuation’s end.

| Choice | Dealt | Taken | Exposed (s) | Alive at end | Hidden while recycling (s) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Regular motor | 51.05 | 99.46 | 5.83 | 40% | 0.78 |
| Stand at the firing spot | 41.06 | 96.03 | 6.22 | 26% | 0.28 |
| Reverse and stay in cover | 21.04 | 44.71 | 2.71 | 86% | 2.00 |
| Repeat the preset survey path | 48.81 | 82.18 | 5.05 | 85% | 2.74 |
| Repeat a remembered cycle | 51.49 | 92.77 | 5.89 | 68% | 3.21 |
| One remembered cycle | 55.83 | 101.83 | 6.38 | 62% | 2.47 |
| Fitted choice | 53.76 | 94.65 | 6.48 | 53% | 1.66 |

The fitted pilot used its remembered cover on 90 decisions across five sites. It kept the regular motor on the other 126. Its site-balanced score gain was +6.87, with a descriptive 95% interval of +0.67 to +15.79 from resampling the 12 sites. Against the planted defender the gain was +14.87. Against the mobile defender it was −1.13, with a site interval of −5.80 to +4.06. The fitted pilot survived longer on some starts, giving it more time to take or deal damage. Its mean fraction of live trial time exposed was 76%, versus 87% for the regular motor. Indefinite retreat scored highest while dealing just 21 HP.

All 3,691 selected laser starts had direct personal sight, a recent sample and a completed reaction delay. The initial fitted beam ray intersected the target on 2,867 of them. The others include legal misses and clipped lines. The two laser banks often started separately. Up to six mounts started in one frame, and the first activations of the two banks were 0.67 seconds apart on average when both fired. Mean peak heat was 41% of capacity. The 1v1 panel has no friendly in the firing lane.

## Changes of opponent and pressure

A second survey used a fresh seed, skipped locations within 165 m of the first survey, and kept its own 220 m minimum spacing. The original fitted rule and thresholds stayed fixed.

* On twelve new locations, against a mobile UAC Jager, the unmodified personal-track rule gained 7.18 score points over the regular motor. An added exit after two personally sampled target movements above 4 m/s gained 1.06. Neither exit supplied a consistent advantage across the two geographic panels.
* Against a twin-AC/20 Jager over 24 seconds on the new sites, the rule dealt 2.70 more and took 17.75 less HP against planted defenders. Against moving defenders it dealt 1.08 less and took 8.04 less. Its probability of surviving that moving-defender window fell eight percentage points.
* With incoming fire enabled during the actual walk and warm-up, 188 of 192 starts had already taken damage before commitment. The Hunchback had taken an average of 39.17 HP on cold-gun starts and 57.19 after one eight-laser warm-up. Against the stationary Jager, the fitted choice dealt 0.21 less and took 3.26 less HP. Against the mobile Jager it dealt 1.77 more and took 1.53 less. End-of-window survival changed little.
* In the crossing-ally check, a live Hunchback teammate drives perpendicularly through the firing line while holding its own fire. Ten reserved sites had a traversable crossing. Across 120 matched starts the regular pilot dealt 99.44 total friendly HP and the fitted choice dealt 41.67. Mean enemy damage fell from 75.27 to 69.10 and incoming damage fell from 84.23 to 72.83. Direct sight and the reaction gate passed on all 2,367 selected starts. Friendly damage can still occur as a teammate crosses an active burn.

## Default Wingmate and radio correction

The transfer check uses the published Wingmate engagement intent, option shaping, maneuver steering, V1 command translation and callouts on both teams. A scripted physical approach establishes the controlled four-seat encounters. After commitment all four seats make their own Wingmate decisions. Existing Wingmate movement has priority. The natural panel instead starts at the official mixed 8v8 drops, uses the regular balanced roster, and substitutes the Hunchback for one medium on the treated side. Both sides fly Elite. Roster swaps put the same focal lineup at the opposite drop. The study harness uses the baked collision and drive simulation and omits Unreal-specific startup, recovery and aerial-assist behavior.

An early natural-match version checked the age of the normal target track while the Hunchback was hidden. A wingmate radio update could refresh that timer. The corrected mover keeps the timestamp and position of the latest personal cockpit sample. A callout or battlegrid position cannot refresh either field. It gives back control after eight seconds without a personal sample. The guarded variant also exits an exposed pocket, leaves a solo trade when a second enemy appears, and cancels a planned re-peek after two observed target movements above 4 m/s or 3.5 seconds without fresh personal sight at the pocket. Existing Wingmate movement can preempt it at any time. The study perturbs hidden enemy pose, heat, shot timing and radio positions and verifies the emitted locomotion remains identical. The checked cold and recycling starts’ physical outcomes reproduced across all 3,672 primary continuations after the correction.

Across 56 eligible matched four-seat starts on ten held-out sites, the guarded candidate took control on 24. Wingmate reclaimed locomotion 14 times, target movement ended eight maneuvers, and stale personal sight ended two. The Hunchback physically returned to cover and re-peeked eight times. Regular Wingmate dealt 78.03 HP, took 64.07 and remained exposed for 9.53 seconds on average. The candidate dealt 78.40, took 61.30 and remained exposed for 9.50 seconds. Mean friendly damage was 0.16 in each arm. Survival rose from 49/56 to 52/56. All 1,240 candidate laser starts passed the cockpit sight and reaction checks.

A fresh set of ten mixed 8v8 seeds (47501–47510), each played at both drops for up to 180 seconds, produced 3,392 focal pilot-seconds and 766 laser starts. Twenty-six checks reached a remembered pocket deeper than 15 m. Wingmate already owned the feet on ten, and the Hunchback was moving too quickly on the other 16. The conservative rule took over zero times, and the matched combat outcomes were identical. This limits the case for enabling it in the normal roster.

**A comparable natural window.** On mixed 8v8 seed 90303, side 0, the first legal start came at 89.07 seconds. The Hunchback remembered a point 20.53 m behind it, had 7.7% heat, and had taken no damage. The corrected maneuver expired 8.47 seconds later when personal sight went stale. In the first 12 seconds from that shared starting state, regular Wingmate dealt 19.65 HP and took zero. The candidate dealt 10.93 and took 0.79. It started eight lasers versus 14 for the control. At a later event, Wingmate reclaimed the feet 2.93 seconds after the maneuver began. Later combat states had diverged. At the 180-second sample boundary the regular pilot had dealt 330.52 HP and died after taking 149.18. The corrected pilot dealt 322.11, took 90.17 and survived until its match ended at 176.4 seconds. The initial revision had instead spent 30.67 seconds in the maneuver and dealt 195.27 HP. The matched first window gives a direct example of stepping away from a promising lane without current incoming damage.

**A reproducible crest.** At `ground_03`, seed 91347, one warm bank cycle, the Hunchback had 23.35% heat, a loaded bank still recycling and a 37.01 m previously visited pocket. Against the planted Jager, the regular motor dealt/took 38.68/105.00 HP and died. The remembered cycle dealt/took 39.69/80.00, completed a return and re-peek, and survived. Against the mobile Jager, both died. The cycle dealt/took 60.39/101.00 and the regular motor 55.63/105.00.

## Reproduction

From the training checkout, point `frozen` at the released source snapshot. The source receipt in the evidence folder checks the portable gameplay headers against the publisher's file digests. The data archive contains matched continuation CSVs, exclusions, normal-match episode events, binaries, the fitted rule and the source used for these tests.

```bash
frozen=Saved/CanyonAI2017/experiments/pilot-final-DKJ2md7/runtime-snapshot/Source/MechPrototype
run=$(mktemp -d)
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -I"$frozen" \
  tools/mech-ai/hunchback_trade_trials.cpp "$frozen/ChassisModel.cpp" -o "$run/trials"
g++ -std=c++17 -O2 -Wall -Wextra -Werror -pedantic -I"$frozen" \
  tools/mech-ai/hunchback_trade_matches.cpp "$frozen/ChassisModel.cpp" -o "$run/matches"

python3 tools/mech-ai/study_hunchback_trade.py run --bin "$run/trials" --split train \
  --seeds 7231 19203 65839 --out "$run/train"
python3 tools/mech-ai/study_hunchback_trade.py fit "$run/train" "$run/policy.json" "$run/train.json"
HUNCHBACK_AUDIT_INPUTS=1 python3 tools/mech-ai/study_hunchback_trade.py run \
  --bin "$run/trials" --split test --seeds 7231 91347 247711 --out "$run/test"
python3 tools/mech-ai/study_hunchback_trade.py eval "$run/test" "$run/policy.json" "$run/test.json"

HUNCHBACK_MATCH_EVENTS="$run/90303-events.csv" "$run/matches" 90303 1 8 180 "$run/90303.csv"
python3 tools/mech-ai/study_hunchback_trade.py natural --events "$run/90303-events.csv" --out "$run/90303-window.json"
```

`--survey` reproduces the principal site list. `--survey 5827764 docs/experiments/hunchback-cover-trade/sites.csv` reproduces the second survey. The optional `HUNCHBACK_PREP_UNDER_FIRE=1` allows return fire during setup. Use `--wings 1` for the crossing-ally exercise. Adding `HUNCHBACK_WINGMATE_INTENT=1` and `--mobility mobile` switches the four-seat fixture to the ordinary Wingmate on all seats. `HUNCHBACK_RELOCATION_GUARD=1` enables the stricter target-motion and stale re-peek exits. Natural matches may also use `HUNCHBACK_SINGLE_CYCLE=1` to end after one full cycle. Each optional environment flag is enabled by its presence.
