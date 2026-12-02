# Canyon AI redesign backlog

Draft, November 29, 2026. A proposal, not a commitment. It replaces the shared feed-forward Canyon pilot
(`MechNeuralPilot.h`, `Content/CanyonAI/pilot.bin`) with a token-based pilot that remembers what it has seen.

**Stays the same:** cockpit-only perception, Elite gunnery, the 6 Hz decision rate, the command layer
(`CanyonTacticsV2.inl`), `ApplyBotCommand` as the only way a bot drives a mech, and the current pilot as a
selectable fallback.

**Starting point:** on this plan's Stage 0 benchmark the shipped generalist scores 0.35–0.43 against the v1 and v2
teachers (see Stage 0 below). The earlier [TorchRL experiments](canyon-torchrl-training.md) reported 41–48% against
v1 on a different harness. `pilot.bin` was last retrained on Nov 24. The tactics, inputs and targeting rules have changed since then.

## Morning report, November 29, 2026 (overnight work)

**Headline.** The shipped pilot's real ceiling was its training pipeline. A fresh imitation-then-PPO pilot beats the
saturated retrain of the shipped design by about 0.09 (3 SE) on the same evaluator. Neither of tonight's two big
architecture bets cleared its gate at this budget: tokens tied the 99-float input (Stage 1), and memory did not pay
because the pilots learned not to use it (Stage 2). Both results say the same thing: at about 4 M decisions, PPO isn't
being pushed to use the richer inputs. The next step is to push it (auxiliary objectives, bigger budgets), not to add
more architecture.

| Pilot (all vs v1, same evaluator) | Score |
|---|---|
| E4 control: shipped design retrained to saturation | 0.375 ± 0.024 |
| Stage 1 vector (fresh recipe) | **0.467 ± 0.017** |
| Stage 1 token | 0.447 ± 0.020 |
| Stage 2 vector + GRU | 0.482 ± 0.019 (same with memory zeroed: 0.479) |
| Stage 2 vector + attention | 0.412 ± 0.022 |
| Stage 2 vector, no memory | 0.422 ± 0.035 |

**Done overnight** (branch `ai-redesign` in `~/dev/mwo-ai-redesign`, 15 commits; nothing pushed)
1. **E4, the control:** shipped design retrained to saturation on RunPod; fresh score 0.41 against both teachers, no
   better than shipped.
2. **A1, tokens:** `CanyonTokenObservation.h` and its C API; 6.8 M leak and parity checks pass. In 8v8 the tokens carry
   5.0 known enemies per decision, where the old input carries 1.7.
3. **A2, token pilot, and the Stage 1 runner:** imitation, PPO, side-swapped evaluation, and a worker pool for parallel
   matches (identical results, about 2× faster).
4. **E5, multithreaded native PPO update:** byte-identical at 1 thread, 2.3× faster at 8 on a loaded Mac.
5. **Stage 1:** tokens tie vector; both beat the control. Tokens copy the teacher noticeably better.
6. **A3–A4, Stage 2:** GRU and attention memory pilots, a span trainer with burn-in, the zeroed-memory ablation, and a
   test that the live and training memory agree to 1e-6. Memory did not clear the gate.

**Spend:** $3.06 of RunPod in total (E4 $1.01, Stage 1 about $0.80, Stage 2 about $1.25). Balance $16.88. Every pod
created tonight is terminated.

**Recommended next steps**
1. **T3, auxiliary losses (highest value).** Make the memory predict where each hidden enemy is now and the damage
   coming in over the next 2 s. This is the standard way to make RL use memory. It needs the gym's C API to expose
   ground truth to the training loss only (never to the actor).
2. **More seeds or larger evaluations.** Seed spread is about ±0.05; use 5 seeds and 200 fixtures for the next gates.
3. **A longer budget for tokens plus memory** (for example 4× decisions). Tokens imitate better, and memory may need
   longer to pay off.
4. **Fix the RunPod capacity problem** before Stage 5: queued requests, or keep one stopped pod.

**Needs your attention**
- **A stopped pod that isn't from this work:** `mimo-h200-iceland-trial` (`yeljpg7nabynhx`), 8× H200, stopped since
  October 26 with an 800 GB disk. A stopped pod can still bill for its disk; check it in the RunPod console.
- **`tests/weapon_definition_tests.cpp` line 371 fails on `main`** (Nova LRM bins). Unrelated to the AI work.
- **RunPod CPU capacity was scarce all night.** 32-vCPU pods were never available after the first one; 8-vCPU pods came
  and went, and one pod never started its container (terminated after 6 minutes).

## Decisions made by Carlos (November 29, 2026)

- **Budget:** left to Claude's judgment. Ask before the larger spends (Stage 5 and scaling).
- **D10, target feel:** the AI should feel like playing against real people, and play like a top player. Win rate
  alone isn't the gate: add a human-likeness check (M6).
- **Nerfing later:** keep difficulty outside the network so the trained pilot never needs retraining to be
  weaker. Options: the `FSkill` gunnery tiers (reaction time, aim noise, lead error, fire cone), a decision delay,
  softmax temperature on the action heads, and heat and positioning limits in the command layer.
- **D6:** Carlos will label replay decision pairs for the preference stage.
- **D7:** one shared pilot for now; per-fit specialization can come later. Light mechs must play like lights
  (speed, flanking, scouting, avoiding brawls). The self token carries weight class and loadout, and the class
  breakdown in E1 and M1 checks that lights actually behave differently.
- **Branch:** work goes on `ai-redesign`, branched from `main` (sparse worktree at `~/dev/mwo-ai-redesign`).
  Nothing is pushed without asking.
- **R4:** shipping is out of scope for now.

## Status key

🟢 complete · 🟡 in progress or chosen, waiting on its test · ⚪ pending · 🔴 stuck (blocked by something other
than an earlier item in this plan)

Status as of November 29, 2026, 16:15 UTC.

## Decisions to make

Each decision blocks the items listed with it. The recommendation is the first option.

| # | Status | Decision | Options | Recommendation and why | Blocks |
|---|---|---|---|---|---|
| D1 | 🔴 Stage 2: no memory arm cleared the gate; see Stage 2 result | Memory mechanism | **A.** a gated, pre-norm transformer (GTrXL style) over a window of recent steps, plus per-enemy pointer slots for contacts older than the window · **B.** GRU plus per-enemy slots · **C.** GRU only | **A.** At this size compute doesn't favor a GRU: a 4-layer, 128-wide model with a 180-step key/value cache costs a few MFLOPs per decision across 24 seats. It also trains on whole sequences in parallel (no backpropagation through time or stale hidden states) and fits the plan to scale. The risk is PPO instability, handled by gating, pre-norm and an imitation warm start. **B** is the control arm in the pressure test. | A3, A4, T3, R1 |
| D2 | 🟢 Tie at Stage 1; vector kept for Stage 2 | Input representation | **A.** one token per mech plus attention · **B.** keep the 99-number vector and add memory | **A.** The fixed vector squeezes 8–12 enemies into a few slots. Without B1 and B2 we can't tell which change helped. | A1, A2, everything after |
| D3 | ⚪ Open | Target selection | **A.** point at a specific enemy token · **B.** keep the 4 rule-based options (nearest, focus, most damaged, exposed) | **A**, with masking, once tokens exist. Keep B as the warm start and as the fallback for the hybrid and guidance modes. | A5, the `CanyonPilotGuidance` port |
| D4 | ⚪ Open | Action timing | **A.** one decision every tick · **B.** action chunks: a short plan such as peek → fire → twist → cover | **A** first. Try B only if the sequence metrics (M4) show broken peek and trade sequences. | A6 |
| D5 | 🟡 TorchRL chosen | Training stack | **A.** TorchRL/PyTorch trains and exports weights to plain C++ · **B.** extend the hand-written C++ MAPPO trainer | **A.** Backpropagation through a recurrent network and attention is where hand-written gradients go wrong. The TorchRL bridge already matches C++ to about 1e-5. | T1–T6 |
| D6 | 🟢 A: Carlos labels replay pairs | Human expertise | **A.** preference pairs from replays (DPO-style) · **B.** reward shaping from pro feedback · **C.** none, self-play only | **A.** It uses a pro player's judgment without hand-tuning rewards. Do it after the first RL model exists. | T5 |
| D7 | 🟢 C now; class-specific style required | Per-fit specialization | **A.** one shared pilot with a cheap low-rank adapter per fit · **B.** full specialist copies (today's 3) · **C.** no specialists; fit as an input token | **C** first, because the self token carries the loadout. Add **A** for fits that underperform. B doesn't scale to about 80 fits. | T6 |
| D8 | 🟢 RunPod | Compute | **A.** RunPod · **B.** SJSU HPC (Slurm, TensorBoard) · **C.** the Windows dev PC | **A**, chosen November 29. CPU pods for Stages 1–4, a GPU learner from Stage 5. **C** for evaluation in Unreal. | T2–T6, E2 |
| D9 | ⚪ Open | Unreal state handling | **A.** keep the per-seat hidden state on `FCanyonLivePilots` · **B.** move it onto the walker | **A.** It keeps engine code untouched and matches how the gym copies live state. | R2 |
| D10 | 🟢 Plays like top human players | Ship gate | **A.** beat the current pilot and v2 at p<0.05 across all four formats, with no regression on held-out fits · **B.** beat it on 8v8 only | **A.** 1v1 and 2v2 now depend on assists, and a regression there would show up in play. | R4 |

## Work items

### Baseline and harness (no dependencies; start now)
- ⚪ **E1 Evaluation harness:** extend `teacher_arena` to report per format, per weight class and per fit, with
  confidence intervals. Don't report only one blended win rate, which hides rarely played fits.
- ⚪ **E2 Robustness sweep:** vary reaction delay, aim noise, sensor dropout, packet loss and the physics gap between
  the gym and Unreal, and report results per class (as in the CMPE 249 lighting sweep).
- ⚪ **E3 Profiling:** time `FCanyonLivePilots::Tick` by phase: rebuilding the simulator state, line-of-sight
  queries, the network and the command layer. Done before choosing a model size.
- 🟢 **E4 Retrain the current architecture** under the current inputs and command layer, to saturation.
  Ran on RunPod (`cpu3c`, 32 vCPU) for 61 minutes, $1.01, with `tools/mech-ai/saturate_control.sh`. Scores vs v2 on
  400 held-out games per block: shipped 0.412, then 0.405, **0.438**, 0.421, 0.421, 0.421; saturated after block 5
  (about 18 M decisions). Fresh final test of the best block (`control-best.bin`, 1,200 games per teacher):

  | Opponent | 2v2 | 8v8 | 12v12 | Overall |
  |---|---|---|---|---|
  | v1 | 0.400 ± 0.017 | 0.419 ± 0.020 | 0.404 ± 0.019 | 0.408 ± 0.011 |
  | v2 | 0.436 ± 0.018 | 0.420 ± 0.021 | 0.372 ± 0.019 | 0.410 ± 0.011 |

  The block-2 peak was selection luck; on fresh games the retrained pilot is no better than the shipped one.
  **The feed-forward design's ceiling here is about 0.41 against either teacher.** Results and checkpoint:
  [experiments/canyon-e4-control-20261129](experiments/canyon-e4-control-20261129/).
- 🟢 **E5 Multithread the native PPO update.** `train_canyon_mappo` now splits each 256-sample minibatch across
  `--threads` persistent workers, sums their gradients in worker order and then takes the Adam step. With 1 thread the
  updated weights are byte-identical to the old trainer; with 4 or 8 they differ by at most 3.6e-7 (summation order),
  against weight moves of up to 0.53 in the same update. On the Mac while 4 Stage 1 processes were running, one
  60 K-decision iteration went from 5.9 s to 2.6 s of update (62 s to 24 s overall at 8 threads). Before E5 the update
  was about 315 s of every 10.5-minute E4 block on the pod.
- 🟢 **Stage 0 baseline** of the shipped pilot on the Mac (table under Stage 0).

### Inputs and memory in the gym (needs D1 and D2)
- 🟢 **A1 Token observations:** self, ally, enemy-contact and terrain tokens, built only from what the cockpit,
  radio and remembered sightings already allow. Depends on: D2.
  Done in `Source/MechPrototype/CanyonTokenObservation.h` (33 tokens × 40 floats plus a mask) and
  `canyon_gym_tokens_v1` in the gym C API. `tests/canyon_token_tests.cpp` checks 6.8 million conditions at 1v1–12v12
  with 0 failures: no token for an unknown enemy, positions only from the delayed track, no tonnage or damage before
  identification and a scan, and agreement with every overlapping `Observe` field. Coverage per decision:

  | Size | Allies seen (Observe → tokens) | Enemies seen (Observe → tokens) | Of which remembered > 12 s |
  |---|---|---|---|
  | 2v2 | 0.87 → 0.87 | 1.00 → 1.01 | 0.01 |
  | 8v8 | 2.94 → 5.93 | 1.71 → 4.98 | 0.66 |
  | 12v12 | 2.99 → 9.70 | 1.78 → 6.63 | 0.78 |

  In 8v8 the current network sees about a third of the enemies the pilot actually knows about.
- 🟢 **A2 Feedforward token pilot:** an encoder plus attention, no memory. Measures what the inputs alone are worth.
  Depends on: A1, E1.
- ⚪ **A3 Contact memory slots:** keep each lost contact as an estimate that decays with age, for about 30 s. Add a
  per-enemy pointer embedding and a "still there?" head. Depends on: A1, D1.
- 🟡 **A4 Memory core** (built and tested; did not pay at Stage 2): the gated transformer (D1), with the GRU as the control arm, between the encoder and the heads. Reset at
  round start and on respawn. Depends on: A2, A3.
- ⚪ **A5 Target pointer head** with masking. Depends on: A2, D3.
- ⚪ **A6 Action chunking** (optional). Depends on: A4, D4 and the M4 results.

### Training (needs D5)
- ⚪ **T1 Recurrent PPO in TorchRL:** chunks of 32–64 steps, stored hidden states, a short burn-in.
  Depends on: D5, A4.
- ⚪ **T2 Sequence imitation warm start** from `CanyonTeacherV2`. Depends on: A1, T1.
- ⚪ **T3 Auxiliary losses:** where each hidden enemy is now, incoming damage over the next 2 s, and the round
  outcome. Depends on: A3, T1.
- ⚪ **T4 Opponent pool and mixed formats:** past checkpoints, the v1 and v2 teachers and the specialists, across
  1v1, 2v2, 8v8 and 12v12, with domain randomization from E2. Depends on: T2, E2.
- ⚪ **T5 Preference stage:** label replay decision pairs and run DPO, then PPO again. Depends on: T4, D6, and a
  labelling tool on the existing match recorder.
- ⚪ **T6 Per-fit adapters** for fits that are still weak. Depends on: T4, D7.

### Runtime (needs a trained checkpoint)
- ⚪ **R1 `MechRecurrentPilot.h`:** plain C++17 attention, GRU and heads, with versioned weights. A Torch-vs-C++
  parity test as in the TorchRL bridge. Depends on: A4, T1.
- ⚪ **R2 Per-seat state in `FCanyonLivePilots`**, selectable as `-CanyonPilot=recurrent`. Depends on: R1, D9.
- ⚪ **R3 Port the hybrid and guidance modes** (`CanyonHybridPilot.h`) so scripted overrides still work.
  Depends on: R2, D3.
- ⚪ **R4 Ship** (out of scope for now): a new `pilot.bin` version, a Windows playtest rebuild under `AGENTS.md`, and the current pilot
  kept as a fallback. Depends on: E1 and the ship gate (D10). Shipping is out of scope for now.

### Proving it (runs alongside the work above)
- ⚪ **M1 Head-to-head** against the retrained baseline (E4) and the v2 teacher, at 400 or more games per cell with
  side swaps.
- ⚪ **M2 Ablation with zeroed memory.** If it scores the same, the memory isn't earning its keep.
- ⚪ **M3 Memory accuracy:** score the hidden-enemy prediction like detection (within X m counts as a hit), as a
  precision-recall curve and AP after 5 s and 15 s of occlusion.
- ⚪ **M4 Sequence success:** whole peek, trade and retreat sequences completed, not just single-decision
  accuracy. Small per-step errors compound.
- ⚪ **M5 Closed-loop check in Unreal.** Gym results and imitation loss don't prove it plays well in Unreal.
  Runs on this Mac: `Content/LocalPlaytests/CanyonNetwork2017.umap` is installed locally.
- ⚪ **M6 Human-likeness:** compare the AI's movement, peek timing, target switches and engagement ranges
  against recorded human matches (Carlos's play first), and run blind \"human or bot?\" reviews of replays.
  The ship bar is that a top player can't reliably tell.

## Order

```
E1 E2 E3 E4 ──────────────┐   (now, in parallel)
D2 → A1 → A2 ─────────────┤→ M1   (are the tokens alone better?)
D1 → A3 → A4 → T1 → T2 → T3 → T4 → M1 M2 M3 M4
                               ├→ T5 (D6) → T6 (D7)
                               └→ R1 → R2 → R3 → M5 → R4 (D10)
```

## Known issues found along the way
- `tests/weapon_definition_tests.cpp` line 371 fails on the main-branch snapshot used for this test: moving two LRM bins on a Nova no
  longer deploys at stock tonnage. Unrelated to this plan; it stops `Scripts/Mac.sh test` before the later suites.

## Out of scope and constraints
- The scripted duel bot `MechBot::FBrain` (`-RangeBot`) is not part of this redesign.
- Every pilot uses Elite aim in training and evaluation (`AGENTS.md`). Label archived results with their aim profile.
- The trained pilot runs only on October 2017 Canyon Network. Supporting other maps needs their own tactical and
  geometry bakes and is a separate item.
- Neither the AI work nor this redesign is on [MASTER_TODO.MD.txt](../MASTER_TODO.MD.txt). Decide whether it belongs there.

## Pressure-test plan

Each open decision gets a small, matched experiment before anything is built on it. Every arm in a stage gets the
same compute budget, the same seeds and the same evaluation. An arm is adopted only if it clears its gate.
Otherwise the simpler arm wins.

**Rules for every stage**
- **Evaluation:** `teacher_arena` with paired fixtures and side swaps, against the frozen v1 and v2 teachers, at 1v1,
  2v2, 8v8 and 12v12. Held-out refit mechs are reported separately. The standard error treats a fixture's two games
  as one sample.
- **Seeds:** 3 training seeds per arm. An arm's result is the mean across seeds, and seed spread is reported as
  stability. A method that wins on one seed and collapses on another fails.
- **Gate:** the arm beats the control by at least 2 standard errors on the pooled score, with no format or
  held-out cell worse by more than 2 standard errors. A tie goes to the simpler or cheaper arm.
- **Kill early:** stop an arm at 25% of its budget if its validation score is more than 3 standard errors below
  the control's at the same point.
- **Aim and fairness:** Elite aim everywhere, and cockpit-only observations (`AGENTS.md`).

### Stage 0: baseline and costs (Mac, free)
- Benchmark the shipped `pilot.bin` against v1 and v2 under both command layers (`net`, `netm`), at 100 games per
  size and format.
- Measure games per second and decisions per second on the Mac, then on one RunPod CPU pod, to set every later
  budget in decisions rather than hours.
- E4: retrain the current feed-forward pilot under the current inputs and command layer. **This retrained pilot is
  the control for every later stage.**

**Stage 0 result, November 29, 2026 (Mac):** shipped `pilot.bin`, base seed 20171019, 50 fixtures per size
(100 games), with ± one standard error:

| Matchup | 8v8 | 12v12 | Overall |
|---|---|---|---|
| net vs v1 | 0.380 ± 0.044 | 0.415 ± 0.041 | 0.397 ± 0.030 |
| net vs v2 | 0.350 ± 0.033 | 0.350 ± 0.041 | 0.350 ± 0.026 |
| netm vs v1 | 0.420 ± 0.033 | 0.430 ± 0.032 | 0.425 ± 0.023 |
| netm vs v2 | 0.300 ± 0.043 | 0.400 ± 0.040 | 0.350 ± 0.029 |

- **Damage vs survival:** damage dealt is within about 7% of the teacher's, but the network ends with roughly half
  the surviving mechs, and its lights survive at about half the teacher's rate. It trades evenly and then dies
  first, which points at positioning and disengaging rather than gunnery.
- **Motor tactics:** they help against v1 but not against v2.
- **Speed:** 8v8 runs at about 2.6 games a second on 8 cores.

### Stage 1: inputs (D2)
- **Arms:** the 99-number vector vs mech tokens with attention, both feed-forward and matched in parameter count
  (about 250K).
- **Recipe:** imitation of v2, then PPO for the same number of decisions.
- **Extra readout:** imitation accuracy on held-out teacher states (a cheap early signal; not the gate).

**Stage 1 result, November 29, 2026.** Imitation of v1 then 600 PPO updates (about 4 M decisions) per run, 3 seeds per
arm, each scored on the same 100 fresh side-swapped fixtures against v1 (200 games). The control is the E4
`control-best.bin` through the same evaluator. Runs on the Mac and on two `cpu5c` RunPod pods (about $0.80).

| Arm | Seed 1 | Seed 2 | Seed 3 | Mean ± SE | 8v8 | 12v12 |
|---|---|---|---|---|---|---|
| Control (E4 best, old pipeline) | | | | 0.375 ± 0.024 | 0.36 | 0.39 |
| Vector (99 floats, 2 × 256 MLP, 96 K) | 0.435 | 0.490 | 0.477 | **0.467 ± 0.017** | 0.48 | 0.46 |
| Token (33 tokens, attention, 105 K) | 0.485 | 0.435 | 0.420 | **0.447 ± 0.020** | 0.45 | 0.44 |

- **Gate (D2): tie.** Token minus vector is −0.020 ± 0.026, so by the rule set beforehand the simpler vector input
  carries into Stage 2.
- **Both new arms beat the old pipeline's saturated control** (vector +0.09, about 3 SE; token +0.07). The fresh
  imitation-then-PPO recipe is itself an improvement over the shipped training pipeline.
- **Tokens copy the teacher better:** held-out agreement on target / aim / fire 1.000 / 0.989 / 0.978 vs
  0.991 / 0.957 / 0.918, control error 0.19 vs 0.25. The extra information is real but did not turn into wins at this
  budget. Worth a second look at a larger budget or with memory (optional Stage 2 arm, see the morning report).
- vector-3 first died at update 595 when the Mac's disk filled; it was rerun from scratch on a pod.
- Results: [experiments/canyon-stage1-20261129](experiments/canyon-stage1-20261129/).

### Stage 2: memory (D1), on the Stage 1 winner
- **Arms:** no memory · GRU plus per-enemy slots · gated transformer over a window of 64–180 steps plus slots.
- **Extra readouts:** the zeroed-memory ablation (M2), hidden-enemy AP after 5 s and 15 s of occlusion (M3), and
  PPO stability across seeds.
- **Expected:** the transformer wins or ties at equal compute. If it ties, pick it anyway, because it scales better
  (see Stage 5).

**Stage 2 result, November 29, 2026.** Vector input, same recipe and budget as Stage 1 (about 4 M PPO decisions),
memory window 32 decisions (5.3 s), 3 seeds per arm, 200 fresh games each against v1, plus the M2 ablation (the same
pilot with its memory output zeroed). Three `cpu3c` 8-vCPU pods, about $1.25.

| Arm | Seed 1 | Seed 2 | Seed 3 | Mean ± SE | 8v8 | 12v12 | Memory zeroed |
|---|---|---|---|---|---|---|---|
| none | 0.415 | 0.365 | 0.485 | 0.422 ± 0.035 | 0.46 | 0.38 | — |
| GRU | 0.500 | 0.445 | 0.502 | 0.482 ± 0.019 | 0.52 | 0.45 | 0.479 |
| attn | 0.455 | 0.395 | 0.385 | 0.412 ± 0.022 | 0.43 | 0.40 | 0.402 |

- **Gate (D1): not cleared.** GRU − none = +0.060 ± 0.040 (1.5 SE, below the 2 SE bar); attn − none = −0.010.
- **The ablation says the pilots do not use their memory yet.** Zeroing the GRU's memory leaves it at 0.479 against
  0.482 with it, so its edge over `none` comes from something else (training dynamics, the extra layer or seed luck).
  Zeroing attention costs 0.010.
- **Seed noise is large:** the `none` arm alone spans 0.365–0.485. Three seeds resolve about ±0.07 at 2 SE, too coarse
  for effects of 0.03–0.05.
- Results: [experiments/canyon-stage2-20261129](experiments/canyon-stage2-20261129/).

**What this does and doesn't say.** At 4 M decisions and a 5-second window, PPO does not discover a use for memory on
its own. That is a common result: reward rarely forces memory before auxiliary objectives do. It does not say memory
can't help; the plan's next lever is exactly that (T3, auxiliary losses that make the memory predict where hidden
enemies are now).

### Stage 3: targeting and auxiliary losses (D3, T3)
- **Arms, as a 2×2:** pointer vs 4-option targeting, crossed with auxiliary losses on vs off.

### Stage 4: action chunking (D4), only if needed
- Run this stage only if M4 shows whole peek and trade sequences failing more often than their per-step accuracy
  predicts.

### Stage 5: scaling probe (before any big spend)
- Train the chosen design at about 0.25M, 1M and 4M parameters, each at 1× and 4× decisions.
- **Go signal for scaling:** score keeps rising with size and data, and the curve hasn't flattened.
- **Not ready:** a flat curve means the limit is the simulator, the reward or the command layer, not model size.
  Fix that first.

### Deferred until after Stage 5
D6 (preference stage), D7 (per-fit adapters) and D10 (ship gate) depend on a solid model.

### Compute (RunPod)
- **Where the cost is:** at this model size the simulator dominates, and it runs on CPU. Stages 1–4 run on
  CPU pods, one arm-seed per pod in parallel.
- **GPU:** needed only from Stage 5 on, where a GPU learner batches the network for many CPU rollout workers.
- Prices come from the RunPod catalog read on November 29, 2026 and should be re-read before creating anything.
  The prepaid balance was topped up to $19.94 the same day.
- Both CPU generations cap at 32 vCPUs per pod. `cpu3c` is an AMD EPYC 9654; `cpu5c` is newer and about 17% more per
  vCPU but unmeasured. Until E5 lands, the trainer can't use all 32, so a faster chip buys little.
