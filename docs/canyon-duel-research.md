# Canyon duel and fit research

Run these trials from the project root. The bench compiles the simulator from the working checkout and reads the map, chassis geometry and generalist from `Content/CanyonAI`. Each output directory contains the compiled source dependency hashes, compiler options, executable hash and input asset hashes in `manifest.json`. Pilots use Elite gunnery and individual v2 motor assistance. The duel disables team radio, commander orders and small-team doctrine.

## Paired duels

The default match puts two generalists in the Timber Wolf with two Clan large pulse lasers and four Clan ER medium lasers. Each fixture plays twice from the same two initial positions and headings, exchanging challenger and opponent. Two-thirds of fixtures use close starts in expectation. The other fixtures use Canyon drop sites with walkable offsets. Both pilots have the same 600-second clock and the ordinary Canyon win rule.

```sh
python3 tools/mech-ai/duels/run.py duel --pairs 96 --seed 882450971 --out Saved/Duels/timber-mirror
python3 tools/mech-ai/duels/run.py duel --policy /path/to/checkpoint.bin --opponent scripted \
  --fit 'TBR 2xcLPL 4xcERML' --opponent-fit 'TBR Gauss + 2xcERPPC' \
  --pairs 96 --seed 882450971 --out Saved/Duels/timber-transfer
```

`--fit` and `--opponent-fit` take exact roster names. `--opponent` accepts a second neural checkpoint or `scripted` for the v2 teacher. An omitted opponent uses the asset directory's generalist. `--assets` selects an explicit directory of map, geometry and pilot assets. These trials run in the headless tactical simulator. A Windows battle exercises the live walker's terrain contacts, weapon traces and physics separately.

## Ten-chassis fit comparison

```sh
python3 tools/mech-ai/duels/run.py fits --threads 4 --out Saved/Duels/ten-fits
```

The challenger and its stock counterpart use the same generalist. The bench tests reciprocal PPC and ER PPC swaps, UAC/5 to AC/5 with matching ammunition bins, one fewer jump jet or zero jets, and the first supported relocation of a weapon to another section. Names identify the ten parents across roster revisions. A challenger must deploy, retain the stock heat sink allocation and ammunition layout (including the AC/5 conversion), and have chassis geometry and muzzle data for each installed weapon. Removing a jet leaves the recovered mass available. Armor follows the stock parent throughout.

Each candidate and each stock mirror gets 32 fixture pairs by default. Per chassis, the challenger with the most wins advances. Ties use fewest losses and then the first fit ID. The ten selected challengers each play 64 new pairs. The two seed ranges must be disjoint. A fit-screen result describes duels against its own parent. A proposed roster change still needs balanced 8v8 and 12v12 trials.

`fits.csv` identifies the loadouts and hardpoints. `matches.csv` and `confirmation.csv` contain each fixture key, both initial poses, challenger side, outcome, clock and damage. `summary.csv` gives wins, draws and losses. A mirror with identical pilots and builds should exchange the two damage totals and invert the signed outcome on its return leg. Use a fresh output directory for each run.

## Single-event learning

The event bench tests a narrow question in Elite Timber Wolf laserboat duels. At the end of a visible laser burn or after losing sight following a recent trade, can one six-second change of tactics improve the chance of a win? The five choices are to continue the generalist's action, peek for one trade, hold and cool, break contact, or shift the firing angle. The evaluator permits one intervention per duel. The generalist controls all other decisions. Opponents alternate between the generalist and the v2 teacher. Each fixture tests the challenger from both seats.

Run from this checkout with Python 3.10 or newer and a C++17 compiler. Fitting also requires NumPy.

```sh
python3 tools/mech-ai/duels/event/run.py generate --pairs 1000 --threads 4 --out Saved/Duels/event-data
python3 tools/mech-ai/duels/event/run.py train --data Saved/Duels/event-data --out Saved/Duels/event-fit
python3 tools/mech-ai/duels/event/run.py evaluate --selector Saved/Duels/event-fit/event.bin \
  --threshold 0.10 --seed 7163428953 --pairs 1024 --threads 4 --out Saved/Duels/event-test
```

Generation takes a qualifying event from each mirror of an accepted fixture. Each legal action plays eight paired futures from the event. Four supply the fit labels and four supply the independent branch scores. The training, validation and test banks use 28, 8 and 4 fixture pairs, respectively, out of every 40. Use at least 40 consecutive pairs when generating a fresh training dataset. `--first-fixture` starts at a specified fixture index. The generator checks that replay from each snapshot reproduces the original suffix before branching. The CSVs include the legal masks, pilot observations, 21 half-second history samples, outcomes for each action and replay audit.

The training command fits a 101–16–8–4 MLP to the change in win probability for each tactic relative to continuing. It uses validation error to stop and checks 32 predictions (or all available positions if fewer) against the C++ reader. The final action threshold is a separate decision. For a new selector, evaluate candidate thresholds on one validation seed range, freeze a threshold, and then evaluate once on a disjoint test range. The example cutoff of 0.10 comes from the archived headless study. Both arms use the same fixture and ordinary generalist actions until the first override. Evaluation verifies the pre-intervention trace and the entire trace whenever a selector abstains. The manifest records wins, losses, draws, the intervention count, and a normal-approximation interval using fixture pairs. Small smoke panels check execution only.

The generator and evaluator read the two Canyon map/geometry binaries and `pilot.bin` from the current checkout by default. Both accept `--assets` and `--policy` overrides for an explicitly frozen environment. The training command takes an external dataset directory. The evaluator's `--selector` accepts either the fitted `CNEVENT1` MLP or a `CNHIST01` snapshot, stacked-history or GRU file. These tools run as optional headless experiments.

```sh
python3 tools/mech-ai/duels/event/train_history.py --data Saved/Duels/event-data --out Saved/Duels/history-fit
python3 tools/mech-ai/duels/event/run.py evaluate --selector Saved/Duels/history-fit/gru.bin \
  --threshold 0.10 --seed 7163428953 --pairs 1024 --threads 4 --out Saved/Duels/gru-test
```

Use the GRU threshold in `scores.json` for a held-out test of the selected rule. The 0.10 above is an example. The history trainer fits the snapshot, stacked-history and GRU architectures on the same training bank and evaluates each threshold on the independent futures.

## Previous trials

The commander-free Timber Wolf study trained three win-only PPO continuations against a scripted opponent. The original generalist won 43.8% of the sealed games and the continuations averaged 39.2%. One continuation initially beat the generalist head-to-head, then scored 47.9% on a fresh 512-game confirmation. The generalist remains the reference checkpoint. PPO and transfer report (`canyon-timber-duel-zYzWN5cc/REPORT.md`) · Head-to-head confirmation (`canyon-timber-duel-zYzWN5cc/direct-duels/REPORT.md`)

On 500 saved duel positions, an analyst with access to independent simulator futures chose short interventions worth 8.6 percentage points on separate scoring futures. Learned snapshot, stacked-history and recurrent selectors lost to the generalist when allowed to intervene repeatedly from spawn. Limiting each duel to one intervention produced a GRU that acted in only two of 384 test games. These findings motivate testing timing on fresh fixtures before applying a selector in team play. Branch study (`canyon-branch-trial-B6xaAZ9t/REPORT.md`) · One-intervention trial (`canyon-branch-trial-B6xaAZ9t/single/REPORT.md`)

A follow-up labels opportunities when direct sight breaks after a trade or when a beam ends in view. Its optional `CNEVENT1` file scores four interventions from 99 actor observations and two event flags. At the validation-selected cutoff of 0.10, the event selector won 990 of 2,048 fresh headless duels, compared with 944 for the generalist. The paired win-rate gain was 2.25 percentage points (95% interval 0.29 to 4.25). In 128 packaged Unreal duels, the generalist won 57 and the event selector won 46, a change of −8.59 points (95% interval −16.41 to −0.78). The live test reproduced all 128 pre-intervention event sequences. The shipped generalist remains the reference pilot. The private `CNHIST01` snapshot, stack and GRU files use a separate inference interface. Their history has 21 samples at half-second intervals with observations, previous actions and validity masks. Both selectors run alongside the base neural pilot. The benchmark’s `--policy` and `--opponent` file arguments take ordinary Canyon neural pilot checkpoints. Headless intervention results (`canyon-event-trial-YKNO5fOc/model/REPORT.md`) · Event dataset protocol (`canyon-event-trial-YKNO5fOc/DATASET.md`) · Packaged Unreal transfer result (`canyon-event-trial-YKNO5fOc/native/REPORT.md`)

The archived Timber Wolf and branch environments used build `7e6c119106be`, with an older chassis geometry bake. The later native duel fixture was derived from `4310861e6a69`. Compare manifests before combining results across runtimes. The expanded roster used in that study contained 80 parents, 333 training variations and 86 held-out variations. The ten-chassis study finished 3,456 duels. Its strongest confirmation, a one-jet Thunderbolt, won 67 of 128 (52.3%, paired 95% interval 49.2 to 56.3). The study supplied no team-battle evidence for changing the historical recipes. Ten-fit confirmation (`canyon-ten-fits-9kbTTU17/summary.txt`) · Ten-fit definitions (`canyon-ten-fits-9kbTTU17/fits.csv`) · [Roster and team trials](canyon-ai-2017.md)
