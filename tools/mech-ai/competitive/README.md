# Competitive Canyon training

The team movement teacher derives a pilot’s engagement distance from the sustained damage and optimal ranges of its working, loaded mounts. Friendly builds reported over radio influence its desired distance. A short-range group can close together before any member has a shot, or cross under a ranged teammate’s covering fire. A pilot without either can regroup. A ranged pilot can hold a usable firing lane. A hot or recycling pilot samples walkable pockets, tests whether terrain blocks the estimated enemy eye, and can step back toward its last firing position when ready. Existing beam burns and charges retain priority.

The optional coach supplies movement and fire-discipline examples to the existing behavior-cloning trainer. The saved actor still has the ordinary dimensions and input contract. It must learn the cover direction indirectly from terrain sensors. The evaluator can separately measure the effect of running the geometric cover controller at decision time.

## Learning from the broadcast

[approaches.csv](approaches.csv) contains intervals from two actual Canyon drops. Two pre-action cues can be read from an observer broadcast: whether a companion is in position and whether a firing lane has already been established. The target is whether the group or pilot then closes, as judged from the observer camera and commentary. A blank cue is unknown. Each sequence contributes once irrespective of duration. Kill notices, team outcome, body damage and spectators’ hidden contacts are excluded from the fit.

[fit_approach.py](fit_approach.py) fits a regularized logistic model to the 228–EON intervals. The JGx–RJFS drop is reserved for evaluation. The model makes a small adjustment to the brawler's commit distance and forward command and to the trader's upper forward command. The requirement for an available wingman, the range bands and the cover search are authored coaching rules. Human examples do not specify exact throttle, meter distances, cooldowns or aim. The eight human intervals stay eight intervals no matter how many simulated decisions the coach labels.

[228 vs. EON, 2017](https://www.youtube.com/watch?v=QKszl4S_pP0&t=125s) · [JGx vs. RJFS, 2017](https://www.youtube.com/watch?v=G-yzk7CuirM&t=218s)

## Run

From the project root, pick a fresh local study directory. The trainer accepts the usual fixed runtime inputs and writes an experimental pilot there.

```bash
study=Saved/CanyonAI2017/experiments/my-competitive-canyon
parent=Saved/CanyonAI2017/experiments/20261124-overnight-ew8mabfD/final/native-generalist/pilot.bin
python3 tools/mech-ai/competitive/fit_approach.py "$study"
python3 tools/mech-ai/canyon_ai.py train --team-size=8 --team-doctrine="$study/approach.prior" \
    --init="$parent" --output-dir="$study/regroup" --bc-relabel --bc-episodes=6 \
    --bc-epochs=1 --iters=0 --val-pairs=1 --test-pairs=1 --threads=4 --seed=26112471
g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype \
    tools/mech-ai/competitive/eval_doctrine.cpp Source/MechPrototype/ChassisModel.cpp -o "$study/evaluate"
"$study/evaluate" Saved/ClassicCanyon2017/canyon_tactical_map.bin Saved/CanyonAI2017/canyon_geometry.bin \
    "$parent" "$study/regroup/canyon_pilot_candidate.bin" 8 "$study/approach.prior" > "$study/regroup-matches.csv"
```

Every evaluation seed is played from both sides. The lineup, spawn, map, opponent and seed are paired across the parent, the learned candidate and the candidate with geometric cover assistance. One-second tactical samples within a match are correlated. The evaluation records sample counts, match outcomes and damage so that merely becoming more cautious is distinguishable from winning. A cover opportunity requires high heat, an open line from a currently observed enemy and a reachable terrain pocket. Success requires that the mech break that original line within five seconds. The measurement tests one threat at a time.

The focused [four-case drill](check_roles.cpp) supplies matched sensor pictures for an unsupported Hunchback, a second brawler on the same radio track, a ranged pilot covering the crossing, and a Warhawk at its preferred 810 m. These are controlled simulator conditions. The archived broadcast intervals are separately identified in the CSV.
