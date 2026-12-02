# Canyon scripted pilot v2

The v2 scripted pilot is the v1 heuristic teacher with a smarter command layer underneath it and one better decision. It beats
v1 head to head on fixtures it was never tuned on. v1 itself is untouched and remains the benchmark opponent.

## Results

All numbers are v2's score against the v1 teacher in `tools/mech-ai/teacher_arena` (win 1, draw 0.5). Every fixture is played
from both sides with identical rosters and spawns, and every second fixture swaps in a held-out refit. Choices were made on base
seed 5001 only. The tables below use seeds that were never used for a choice.

**Held-out confirmation (seed 9001, 800 games per size, study snapshot of the gym and roster):**

| Team size | v2 vs v1 | W–L–D | Friendly fire v2 : v1 | Light survival v2 : v1 |
|---|---|---|---|---|
| 2v2 | 0.512 ± 0.015 | 400–381–19 | 5 : 7 | 0.59 : 0.51 |
| 4v4 | 0.570 ± 0.014 | 450–338–12 | 26 : 32 | 0.54 : 0.44 |
| 8v8 | 0.562 ± 0.014 | 447–347–6 | 56 : 63 | 0.51 : 0.42 |
| 12v12 | 0.627 ± 0.014 | 498–294–8 | 111 : 122 | 0.55 : 0.42 |

**Same comparison on the current live tree** (corrected 46-parent roster and the volley heat budget, fresh seed 9002, 300 games
per size): 8v8 0.612 ± 0.023 (183–116–1), 12v12 0.645 ± 0.023 (193–106–1).

**Where the gain comes from (seed 9001, 8v8 and 12v12 pooled, 1,600 games per row):**

| Decisions | Command layer | Score vs v1 |
|---|---|---|
| v1 | v1 | 0.500 (by symmetry) |
| v1 | v2 motor | 0.518 ± 0.010 |
| v2 | v1 | 0.569 ± 0.010 |
| v2 | v2 motor | 0.595 ± 0.010 |

Turning off only the target-choice change costs v2 0.080 ± 0.013. Head to head, v2 beats that variant 0.555 ± 0.021 at 8v8 and
0.614 ± 0.022 at 12v12. The motor adds about 0.02 and takes about a quarter off v2's friendly fire (107 → 84 per match, sizes
pooled).

**Ten-minute fights (seed 9001, 8v8, 240 games, 42% settled by elimination):** v2 0.596 ± 0.023 (142–96–2). The v1 teacher on
the v2 motor scores 0.535 ± 0.026.

**The trained actor** (`Content/CanyonAI/pilot.bin`, seed 9001, 400 games per size, against v1):

| Command layer under the actor | 8v8 | 12v12 | Friendly fire |
|---|---|---|---|
| v1 | 0.475 ± 0.020 | 0.443 ± 0.019 | 88 |
| v2 motor | 0.435 ± 0.021 | 0.421 ± 0.020 | 69 |
| v2 motor without the jink override | 0.480 ± 0.020 | 0.430 ± 0.021 | 67 |

The motor's jink override hurts the actor, which picks its own strafe side. Without it the actor wins as often as before with
about a quarter less friendly fire, so the live game turns the override off automatically when the actor flies on the v2 motor.

Friendly fire in these matches is about 70% beam ticks on a wingman near the shooter, a quarter shells, and almost none at the
target. Per-match CSVs, the development ablations and the exact commands are in
`Saved/CanyonAI2017/experiments/20261124-teacher-v2-k7Qm3xWd/`.

## What it is

Three pieces, all switchable per team:

| Piece | File | What it does |
|---|---|---|
| Doctrine | `Source/MechPrototype/CanyonDoctrine.h` | Every switch and number v2 uses, with a text-file loader. |
| Motor tactics | `Source/MechPrototype/CanyonTacticsV2.inl` | Compiled inside the gym's command layer. Carries out jinking, cover, re-peeking, searching and lane checks for whatever pilot is flying. |
| Pilot | `Source/MechPrototype/CanyonTeacherV2.h` | `FCanyonTeacherV2::Decide`, a stateless function with v1's signature and action space. |

The motor tactics run only for a team whose `Sim.TacticsV2[team]` switch is on. With the switch off the gym plays byte for byte
as it did before (192 team matches compared, `scratch/parity.txt` in the study folder).

### Motor tactics

These change how a tactical request is carried out. They work for any pilot that emits the standard action: the scripted v1 and
v2 pilots, and the trained actor.

- **Jink.** A strafe request of 0.5 or more while engaged alternates sides on the motor's own timer (v1's 7 s schedule). v1
  timed this from the match clock inside the teacher, which a cockpit observation cannot see and a network cannot imitate.
- **Cover.** A pilot that holds fire to cool backs into the nearest reachable pocket that terrain screens from every enemy it
  knows of, and waits there. Poke-mode pilots do the same between volleys when the wait is long enough.
- **Re-peek.** A pilot advancing on a target it cannot see walks back to the spot it last had a shot from.
- **Search.** With no track, a pilot walks to the freshest last known enemy position it has not yet looked at, then sweeps
  around the objective.
- **Lane check.** A gun whose path from its own muzzle passes a wingman, or where that wingman will be 0.6 s from now, is not
  started. A charging Gauss is held instead of released into a wingman.

### Pilot decisions

The default doctrine is v1's decisions with three changes:

- **Target choice.** The pilot always asks for the "most damaged known enemy" option. That option prefers enemies the pilot can
  see and reach and ones nearly dead on its scan, and still leans toward the team's focus. v1 asks for the focus target even
  when that pilot cannot see it. This is the one clear gain.
- **Strafe** is a constant request and the motor alternates it, so nothing depends on the match clock.
- **Hidden targets** are re-approached only with weapons ready. A hot or recycling pilot waits.

### Rules that are implemented but off

Each of these was measured against v1 and came out neutral or worse, in both 150 s matches and 10-minute fights. They stay as
switches so a doctrine fitted on match data can turn them on and be measured the same way.

| Switch | Rule | 8v8 development result |
|---|---|---|
| `bTeamDoctrine` | The competitive coach's rules: loadout range bands, staging until a wingman really has a firing lane, covered commits, ranged lanes | −0.04 (150 s), −0.12 (10 min) |
| `bThreatTargets` | Hand-made target value | −0.035, friendly fire +45% |
| `bLoadoutRoles`, `bPokeAll` | Poke-and-hide derived from the fitted guns, or for everyone | −0.03 to −0.06 |
| `bScoutDiscipline` | Outnumbered lights keep a standoff | neutral |
| `bPreserve` | A pilot with failing centre structure breaks contact | neutral |
| `bCohesion` | Slow down when ahead of the team | neutral |

Settings that measured worse than v1's values: a jink period of 3.5 s or 12 s (about −0.06 each), and staying hidden until fully
cool (−0.055).

### Damage-first target and aim rules

Two further switches follow the direction that damage delivered is the objective. Both are off by default and act in the
command layer, so they apply to the scripted pilot and to a trained actor.

- `bDamageTargets`: target option 2 becomes the enemy in direct sight that this pilot's own loaded volley is worth most on at
  that range. Known wear on a component it can hit, the team's focus and the contact it already holds each add a share.
- `bDamageAim`: on a scanned target, aim at the most worn component a shot can reach, and at the next most worn when that one
  is covered.

Measured at Elite gunnery on both teams, each against the same pilot without the rule on the same fixtures (150 paired
fixtures per size at benchmark length, 96 at 600 s):

| Rule | Pilot and opponent | Match | 8v8 score | 8v8 damage dealt | 12v12 score | 12v12 damage dealt |
|---|---|---|---:|---:|---:|---:|
| `bDamageTargets` | Scripted v2 vs v1 | benchmark | +0.110 ± 0.029 | +117 ± 19 | +0.060 ± 0.030 | +164 ± 24 |
| `bDamageTargets` | Hybrid vs released network | benchmark | +0.063 ± 0.030 | +91 ± 18 | +0.020 ± 0.026 | +154 ± 24 |
| `bDamageTargets` | Hybrid vs released network | 600 s | +0.021 ± 0.037 | +76 ± 27 | +0.068 ± 0.031 | +113 ± 38 |
| `bDamageAim` | Scripted v2 vs v1 | benchmark | +0.032 ± 0.027 | −5 ± 16 | +0.030 ± 0.028 | +4 ± 21 |
| `bDamageAim` | Hybrid vs released network | benchmark | +0.022 ± 0.029 | −4 ± 18 | −0.033 ± 0.028 | −31 ± 22 |

The target rule raises damage dealt by 6–9% at benchmark length and about 4% in ten-minute matches. It adds friendly damage:
about +3 (8v8) and +8 (12v12) per game for the hybrid, on baselines of 15 and 34, and +10 and +18 for the scripted pilot, on
26 and 48. The aim rule has no reliable effect. A pilot knows component wear only on the contact it holds, so wear can keep it
on an enemy it has opened up but cannot draw it to another.

To fly the hybrid with the target rule: `-CanyonPilot=network -CanyonTactics=2 -CanyonDoctrineSet=LaneRadiusCm=500,bDamageTargets=1`.
In the arena: append `,+bDamageTargets` to the pilot's doctrine.
[Study, including the earlier Regular-gunnery runs](../Saved/CanyonAI2017/experiments/20261124-damage-first-2j0pigre/README.md)

## Information hygiene

v2 reads only what one pilot can know: its own instruments, its tracks and scans, what its team shares by radio, and the terrain
map. `tests/canyon_teacher_v2_tests.cpp` checks this directly. It takes mid-fight states, moves enemies a pilot has never seen
and strips armour from enemies it has not scanned, and requires the decision and the motor command to stay identical (about 700
perturbations per run), once with the default doctrine and once with the damage-first rules on. The same file checks that
every cover pocket is reachable and screened, the jink schedule, the doctrine loader, and that the damage-first aim never goes to
a covered or destroyed component.

## Using it

Measure one controller against another on identical fixtures:

```bash
g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype -Itools/mech-ai \
    tools/mech-ai/teacher_arena.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/teacher_arena
/tmp/teacher_arena MAP GEOMETRY 8,12 400 9001 12 v2 v1 --csv=out.csv
```

Pilot specs:
- `v1`: the v1 teacher on the v1 command layer.
- `v1m`: the v1 teacher with the v2 motor.
- `v2`: the v2 pilot with the v2 motor.
- `v2n`: the v2 pilot on the v1 command layer.
- `net=PATH` / `netm=PATH`: a trained actor without / with the v2 motor.

Append `:key=value,+bSwitch,-bSwitch` or `:@file` to change that side's doctrine. `--seconds=600` plays 10-minute fights. Each
fixture fixes the seed, rosters, start and spawns and is played twice with the controllers swapped, so the standard error treats
a fixture as one sample.

In the live game (`-CanyonBattle=...`):
- `-CanyonPilot=network|v1|v2` picks who flies the bots. The default is the trained actor.
- `-CanyonTactics=1|2` picks the command layer. `v2` defaults to 2; the others default to 1.
- `-CanyonDoctrine=FILE` and `-CanyonDoctrineSet=key=value,...` adjust the doctrine.
- All Canyon seats use Elite aim in gameplay, training and evaluation, including opponents. Older launch arguments such as `-CanyonBotSkill=Regular` have no effect. Elite uses Veteran's 0.05° tracking wander per axis and 0.19 s reaction setting. It extrapolates from the observed track's age and projectile flight time, discards stale velocity on reacquisition, and waits for a tighter firing angle. Archived Regular runs used 0.10° wander, a 0.26 s reaction setting, and 25% under-lead.

## Fitting from match data

A doctrine file is `key value` lines with `#` comments. The one-line `canyon-approach-v1 BIAS COMPANION ESTABLISHED` file that
`tools/mech-ai/competitive/fit_approach.py` writes loads unchanged, so an approach prior fitted on the competitive corpus feeds
the `bTeamDoctrine` rules directly. Keys worth fitting from the corpus:

| Corpus evidence | Doctrine keys |
|---|---|
| Approach decisions (`approaches.csv`) | `ApproachBias`, `ApproachCompanion`, `ApproachEstablished` |
| Pushes that were grouped but unsupported | `CommitCover`, `bPairCommit` |
| Exposure between volleys (`cockpit_gauges.csv`) | `MinHideSec`, `PokeHideReady`, `PeekReady` |
| Disengagement | `PreserveHull`, `PreserveHullLight` |

A fitted doctrine should clear the same bar as any other change before it becomes the default or a source of imitation labels:
measured against v1 on fixtures not used to fit or choose it.

## Training a neural pilot from either teacher

The native trainer accepts `--bc-teacher=v1|v2`. To compare the labels, supply the same initial network, `--bc-rollout=PATH`,
seed, refit percentage and `--bc-motors=v1,v1` to both runs. The rollout checkpoint drives both sides in self-play and one side
against a fixed v1 opponent in the other matches. The trainer records the actor's seats and disables label-dependent squad
oversampling in this mode. The state digests in both summaries should match. The label digests should differ.

`--bc-holdout=5` scores every fifth episode separately from fitting. `--bc-audit` measures how often timing changes a label
and whether the teacher's enemy appears in the observation. Use the post-BC checkpoint for a direct arena comparison on fresh
fixtures. The arena's `net=PATH` matches the game's default neural command layer. To exercise the game's optional v2 command
layer with a neural pilot, use `netm=PATH:-bMotorJink`.

### Corrected-roster neural pilot results

Both students started from the released network and saw the same 335,211 training decisions. In the short Canyon fixtures
the full v2 student scored 41.9% against the released pilot in 8v8 and 49.7% in 12v12. Its target action matched v2 on all
sampled decisions where the teachers chose different enemies. That transferred one skill without improving overall play.

The strongest candidate retained the v1 student's movement, aim and fire actions, fixed its target selector to option 2, and
ran the v2 command layer with automatic jinking disabled and a 5 m friendly firing lane. The table gives scores against the
released network in 600-second headless matches. Each cell covers 48 fixtures played from both sides. A draw earns half a win.

| Training run | 8v8 | 12v12 | Mean friendly damage in 8v8, candidate / released | Mean friendly damage in 12v12, candidate / released |
|---|---:|---:|---:|---:|
| Original seed | 67.7% | 70.3% | 32 / 46 | 69 / 81 |
| Independent training and match seeds, corrected seat rotation | 63.0% | 67.7% | 29 / 46 | 66 / 87 |

On a fresh short-match schedule the original hybrid scored 67.5% in 8v8 and 58.3% in 12v12. A private copy of the Windows
playtest completed a 60-second 8v8 with this checkpoint on both teams, logging 1,086 weapon releases and enemy damage on both
sides. The 12v12 figures come from the simulator.

This comparison measures the checkpoint and command layer together. The target rule alone on the shipped checkpoint scored
49.7% in 8v8 and 66.6% in 12v12 on short fixtures and increased friendly damage in both formats.
[Study report and configuration](../Saved/CanyonAI2017/experiments/20261124-matched-teachers-4hgF9X/REPORT.md)

## Limits

- The win rates on this page come from the headless Canyon gym. The Windows playtest exposes the pilot and tactics switches above.
- The main tables come from a snapshot of the gym and roster taken before the roster correction and the volley heat budget landed
  on 2026-11-24. The live-tree row uses the corrected roster.
- The benchmark's 150 s matches end on survivors and reward trading. The 10-minute format is closer to a real match and is
  reported separately.
- The lane check uses each mech's hull centre with a 3 m margin. It reduces friendly fire but does not remove it.
