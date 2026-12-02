# First Canyon pilot training experiments

The current simulator restricts visual tracks to the cockpit and separates them from radar, radio and remembered sightings. The team critic receives the public scoreboard and its own radio telemetry. Earlier benchmarks below used the previous observation rules. Compare future pilot decisions on matched replays under the new rules.

The starting point is the shipped generalist in `Content/CanyonAI/pilot.bin`. The large-team experiment trains the existing shared feed-forward pilot on both sides of headless 8v8 and 12v12 matches. The separate 2v2 study uses recordings of the Wingmate controller. Watch mode still runs its existing pilots.

## Large-team pilot

The actor gets 99 local inputs. The critic gets those inputs plus 16 team-context slots computed by the native trainer's own helper. Both networks have two 128-unit tanh layers. Training samples four Gaussian controls clamped to the game limits and three categorical decisions for targeting, aim and fire. PPO scores a control at either limit using the probability of all samples clipped to that limit. The simulator owns physics, Elite aim, rewards and match outcomes. Python batches network evaluation across matches and uses TorchRL for advantage estimation and clipped PPO.

The run continued one stock checkpoint for eight updates with four concurrent matches, 192 steps per match per update, two optimization passes and minibatches of 256. Both sides used the learning pilot. The collector carries live matches across updates, bootstraps at collection boundaries, and ends a pilot's return at death or match end. Open and close spawns alternate on reset. Training used CPU and seed 73191.

| TorchRL run | Measured result |
|---|---:|
| Live pilot decisions | 85,609 |
| Completed matches across the eight updates | Four 8v8 and three 12v12 |
| Collecting on CPU | 9.36 s |
| Optimizing on CPU | 1.42 s |
| Total collection and optimization throughput | 7,941 live decisions/s |

A second run produced a byte-identical final checkpoint. For both the original and trained checkpoints, Torch and C++ selected the same three discrete actions on 1,024 live-simulator rows in 8v8 and 1,536 in 12v12 per checkpoint. Maximum absolute differences across the two checkpoints were 0.0000115 for a raw actor output, 0.0000020 for a movement control and 0.00000085 for a critic value. Both checkpoints round-tripped byte for byte through the Python writer. The exported checkpoint and per-update counts are in the [experiment files](experiments/canyon-training-20261126/).

### Match results

Each policy played the same 384 games against the frozen v1 teacher. Four seed groups cover open, ridge and full-map starts, four focal roles, parent and reserved variant fits, and both map sides. Each cell contains 96 games. Score counts a win as 1 and a draw as ½.

| Policy | 8v8 parent | 8v8 held-out fit | 12v12 parent | 12v12 held-out fit |
|---|---:|---:|---:|---:|
| Original generalist | 47.9% | 44.8% | 42.7% | 45.3% |
| TorchRL, update 8 | 46.9% | 40.6% | 47.9% | 47.4% |
| C++ MAPPO, update 8 | 47.9% | 45.8% | 47.9% | 39.6% |
| C++ MAPPO, validation-selected update 1 | 46.9% | 43.8% | 50.0% | 44.8% |

For the TorchRL pilot against the original on reserved fits, the paired seed-bootstrap 95% intervals for the score difference were −13.5 to +5.2 percentage points in 8v8 and −5.2 to +9.4 in 12v12. Four seed groups and one training seed per recipe leave substantial uncertainty. These scores alone do not establish which pilot plays more convincingly. The per-game CSVs preserve both lineups, the seed, side, result, friendly fire, support and precision-volley measurements for each comparison.

The C++ control used the same initial checkpoint and eight updates, collecting 128,461 live decisions in 16 complete matches with its usual self-play, league and teacher mixture. It uses three optimization passes, a KL threshold to stop actor updates and validation to admit policies to the league. TorchRL used shorter rollouts, pure self-play and two passes. Timed separately, the native control took 18.66 seconds for collection and 8.16 seconds for optimization, or 4,790 live decisions/s. Validation and testing took another 121.97 seconds. Both native checkpoints matched the original run byte for byte after timing instrumentation. These timings exclude the external 384-game panel and reflect different batch sizes, update schedules, thread counts and background CPU load. This measures each training recipe on the same external benchmark. A library-only speed or strength comparison would require both optimizers to train on identical collected transitions.

### Selecting for believable play

Prefer the pilot whose choices make sense from its seat, even when it loses more often. Compare the same fits, opponents, aim settings and starts from both sides. Review the recordings with controller identity and winner hidden until after judging the decisions. At each peek, record what the pilot could see, the source and age of its last contact, whether its wingmate could cover it, when the enemy first acquired it, and whether the pilot charged, released and returned to cover. Keep win rate alongside these observations as a measure of competitive cost.

In an initial comparison using fixture seed 902711, the original and TorchRL pilots each played one 8v8 and one 12v12 fixture from both sides against the same teacher. The original had 52 unsupported advance samples out of 506, and TorchRL had 44 out of 470. Among non-light mechs, time without recorded activity beyond the 15-second allowance accounted for 442 of 3,537 combat seat-seconds for the original and 501 of 3,104 for TorchRL. These two fixtures give concrete moments to inspect. Neither measure by itself establishes a human preference.

### Reproduce the training and evaluation

Run from the training checkout on Linux. These commands use the CPU wheels from the measured run.

```bash
mkdir -p Saved/Training
uv venv --python 3.12 Saved/Training/venv
uv pip install --python Saved/Training/venv/bin/python torch==2.15.0 --index-url https://download.pytorch.org/whl/cpu
uv pip install --python Saved/Training/venv/bin/python -r tools/mech-ai/requirements-torchrl.txt
g++ -std=c++17 -O3 -fPIC -shared -ISource/MechPrototype \
  tools/mech-ai/canyon_gym_c_api.cpp Source/MechPrototype/ChassisModel.cpp \
  -o Saved/Training/libmech_canyon_gym.so
Saved/Training/venv/bin/python tests/canyon_torchrl_parity.py --library Saved/Training/libmech_canyon_gym.so
Saved/Training/venv/bin/python tools/mech-ai/canyon_torchrl.py --library Saved/Training/libmech_canyon_gym.so \
  --updates 8 --horizon 192 --out Saved/Training/torch-pilot.bin > Saved/Training/torch.jsonl
Saved/Training/venv/bin/python tests/canyon_torchrl_parity.py --library Saved/Training/libmech_canyon_gym.so \
  --checkpoint Saved/Training/torch-pilot.bin
g++ -std=c++17 -O2 -pthread -ISource/MechPrototype tools/mech-ai/eval_canyon.cpp \
  Source/MechPrototype/ChassisModel.cpp -o Saved/Training/eval_canyon
g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype tools/mech-ai/train_canyon_mappo.cpp \
  Source/MechPrototype/ChassisModel.cpp -o Saved/Training/train_canyon_mappo
Saved/Training/train_canyon_mappo --output-dir=Saved/Training/native-control --init=Content/CanyonAI/pilot.bin \
  --bc-episodes=0 --iters=8 --episodes-per-iter=2 --team-size=mixed --threads=16 --seed=20171019 \
  --eval-every=1 --val-pairs=8 --test-pairs=16 --geometry=Content/CanyonAI/canyon_geometry.bin
for arm in stock torch native native-selected; do
  case "$arm" in
    stock) weights=Content/CanyonAI/pilot.bin ;;
    torch) weights=Saved/Training/torch-pilot.bin ;;
    native) weights=Saved/Training/native-control/canyon_pilot_last.bin ;;
    native-selected) weights=Saved/Training/native-control/canyon_pilot_candidate.bin ;;
  esac
  Saved/Training/eval_canyon "$weights" Content/CanyonAI/canyon_tactical_map.bin \
    4 812731 4 teams Content/CanyonAI/canyon_geometry.bin > "Saved/Training/$arm-4.csv"
done
python3 tools/mech-ai/canyon_ai.py compare Saved/Training/stock-4.csv Saved/Training/torch-4.csv --by team_size
```

The Python loader expects a v3 feed-forward checkpoint. The loss and value estimator come from TorchRL. [ClipPPOLoss reference](https://docs.pytorch.org/rl/stable/reference/generated/torchrl.objectives.ClipPPOLoss.html)

### Watching a decision in the record

We also recorded two side-swapped 8v8 matches and two side-swapped 12v12 matches using the exported TorchRL pilot against the scripted team. These use separate fixtures from the scorecard. In one 12v12 win, the Gauss and twin-ERPPC Cataphract in seat 7 went 52.5 seconds without firing or earning spotting credit while moving 797 m. From 160.8 s to the end it spent another 29.1 seconds without direct sight or a fresh track. A teammate could see an enemy for 85% of that latter window. These incidents suggest a concrete test of using a wingmate's contact to rejoin the fight. Replaying from the fixture reproduced all 48,889 events byte for byte. [Seat-by-seat match account](experiments/canyon-training-20261126/12v12-f0-a0.md) · [Full event log, gzipped JSONL](experiments/canyon-training-20261126/12v12-f0-a0.jsonl.gz)

To record fresh matches, use a new directory name for each run. The account generator also accepts the archived compressed trace directly.

```bash
g++ -std=c++17 -O3 -pthread -ISource/MechPrototype tools/mech-ai/teacher_arena.cpp \
  Source/MechPrototype/ChassisModel.cpp -o Saved/Training/teacher_arena
Saved/Training/teacher_arena Content/CanyonAI/canyon_tactical_map.bin Content/CanyonAI/canyon_geometry.bin \
  8,12 1 902711 2 net=docs/experiments/canyon-training-20261126/torch-last.bin v1 \
  --record-count=1 --record-dir=Saved/Training/recorded-pilot --csv=Saved/Training/recorded-matches.csv --behavior
python3 tools/mech-ai/canyon_match_account.py Saved/Training/recorded-pilot/*.jsonl --out-dir Saved/Training/pilot-accounts --per 2
python3 tools/mech-ai/replay_canyon_match.py Saved/Training/teacher_arena Saved/Training/recorded-pilot/12v12-f0-a0.jsonl
```

## 2v2 Wingmate decisions

These are 32 archived Elite-aim game logs (0.19 s reaction, 0.075° aim wander) from eight seeds, with both map sides in each of two controller configurations. We trained on five seed groups and tested on the other three, keeping both sides of each seed together. The public-panel controller started 101 ridge approaches in its 16 matches. Of those, 45 aborted because the approach was exposed, 38 reached lift, 21 emitted the planned volley, and 13 finished back in cover. The counts follow the stage of each individual maneuver. Some attempts that fired subsequently failed to return safely. Across those ridge windows, 20 of 21 Gauss firing frames also released both PPCs. By fit this was 12/12 for the Victor, 5/5 for the Cataphract and 3/4 for the Timber Wolf.

| Held-out prediction | Training-set average | Model using information available at commitment |
|---|---:|---:|
| Four-second team damage margin, 113 decisions, RMSE in HP | 37.37 | 37.51 |
| Whether the ridge maneuver fired the volley, 35 attempts and 6 releases, Brier score | 0.145 | 0.156 |

Lower is better for both measures. The return model used local context and the selected maneuver. The release model also used the geometry of the selected ridge plan. Neither improved its held-out prediction over the corresponding training-set average. The game logger distinguishes seeking cover to cool, holding a late lead, trading, and attempting a ridge volley. A hot pilot moving to cover is a poor substitute for the counterfactual of a cool, ready pilot choosing to wait behind the same ridge. Thirty-two of 199 trades in the public arm were interrupted by a ridge attempt. Whole-cycle damage and the four-second horizon answer different questions.

The next 2v2 test should start from the same covered position, fit, target contact, charge state and wingmate action. When multiple options are feasible, assign hold, ridge volley or trade across matched repetitions and swap sides. Record time exposed, whether Gauss and both PPCs released together, damage to both teammates, and whether the shooter returned to cover. That directly tests the decision the current recordings cannot identify. The large-team neural policy and the 2v2 Wingmate controller are separate experiments.

The decision table contains the replay filename, seed, side, seat, maneuver ID, original option, eligibility flags, pre-commit features, exposure samples, damage to the pilot and partner, firing events, availability of fixed-horizon outcomes and the reason each maneuver ended. [Decision table](experiments/canyon-training-20261126/peek-decisions.csv.gz) · [Study results and seed split](experiments/canyon-training-20261126/peek-report.json)

```bash
# Repeat both fitted models using only the data in this checkout.
Saved/Training/venv/bin/python tools/mech-ai/canyon_peek_experiment.py \
  --refit-csv docs/experiments/canyon-training-20261126/peek-decisions.csv.gz

# Rebuild the decision table and full study from the original Windows logs.
Saved/Training/venv/bin/python tools/mech-ai/canyon_peek_experiment.py \
  --input-dir Saved/CanyonAI2017/experiments/wingmate-alpha \
  --output-dir Saved/Training/canyon-peek-pilot
```
