# Elite Canyon scripted team trial

The revised scripted pilot beat the existing v2 pilot in both team sizes on a fresh match schedule. It used shared movement, trading and endgame rules, with the existing fit positioning on both teams. More prescriptive build roles on their own showed no win advantage.

## Team wins

Each cell gives the candidate's wins and losses against the same v2 control, followed by its outright win rate and paired-fixture bootstrap 95% interval. There were no draws in these head-to-head comparisons. The first three rows used the same 48 paired fixtures per size. The last row used 96 new paired fixtures per size and was frozen before they ran.

| Candidate against current v2 | 8v8 | 12v12 |
|---|---|---|
| Additional build roles alone | 48–48 · 50.0% [41.7, 58.3] | 47–49 · 49.0% [41.7, 56.3] |
| First team package with the additional roles | 52–44 · 54.2% [45.8, 62.5] | 51–45 · 53.1% [44.8, 61.5] |
| First team package with existing fit positioning | 53–43 · 55.2% [44.8, 65.6] | 51–45 · 53.1% [44.8, 61.5] |
| **Revised team package on fresh fixtures** | **115–77 · 59.9% [53.1, 66.7]** | **120–72 · 62.5% [56.3, 68.2]** |

One of 384 fresh matches reached the ten-minute cap. All others ended by elimination. The revision dealt 168 more damage per 8v8 match and 340 more per 12v12. Spotting assist credit rose by 412 and 1,128. Friendly damage averaged 33.0 versus 33.7 in 8v8 and 56.6 versus 59.6 in 12v12. The uncertainty intervals for both friendly-damage differences include zero. The win comparison measures the package, including the wider friendly firing lane. It cannot assign those wins to individual rules.

## Observable behavior on fresh fixtures

Each cell shows control → revised. Percentage-point uncertainty intervals and the opportunity counts are in the linked telemetry. The statistical unit is the side-swapped fixture.

| Measure | 8v8 | 12v12 |
|---|---:|---:|
| Jager brief exposures without a weapon release | 52.8% → 41.3% | 57.0% → 45.2% |
| Directed enemy bursts answered within two seconds | 16.7% → 19.4% | 13.2% → 15.6% |
| Nonlight combat time spent over 15 s without firing or earning spot credit | 18.9% → 13.0% | 22.0% → 14.8% |
| Unsupported nonlight advances with a teammate still alive | 2.15% → 1.34% | 1.28% → 0.90% |
| Nonlight advances while numerically ahead, as a share of fresh tracked-target samples | 26.3% → 42.9% | 29.0% → 45.2% |
| Time on higher surveyed terrain | 29.3% → 37.2% | 27.4% → 30.6% |
| Slow groups on sloped terrain | 0.13% → 0.15% | 0.11% → 0.08% |

Full matches showed no clear change in slope-cluster frequency after the revision. The controlled ramp test did show better hull clearance. The two measures answer different questions. In 128 fresh standalone duel fixtures played with both pilots on the same controller, mean time to finish fell from 72.7 s to 65.4 s. The paired reduction was 7.3 s with a 95% interval of 2.9–12.4 s. Neither controller timed out on those fixtures. Only eleven head-to-head team matches reached a natural 1v1.

[Fresh team telemetry and uncertainty](../Saved/team-doctrine/confirm-summary.md) · [Dedicated duel comparison](../Saved/team-doctrine/confirm-duel-summary.md) · [Role-only comparison](../Saved/team-doctrine/role-summary.md) · [First combined pilot](../Saved/team-doctrine/combined-summary.md) · [First team package without extra roles](../Saved/team-doctrine/universal-summary.md)

## What changed in the pilot

The build-role experiment gives an overwatch fit a longer working range and steadier firing position. A mobile skirmisher with a wingman already firing on the target can widen the firing angle. A fit can lose its scouting or trading advantages as its legs or guns are disabled. Both sides already had build positioning, Elite aim, shared R spots and callouts, friendly-lane checks, tactical-map routing and a coarse search-sector assist when blind. All of these experiments use scripted pilots.

The first team package paced separated approaches, shortened the wait to join a wingman's contact, and used the cockpit's public survivor totals to press a lead with covering fire. A healthy final survivor tries to close on a recent track and skips the teacher's repeated jet requests. The trading pilot checks its gun muzzles before remembering a ridge as a firing position. It can hold its aim through the end of a short reload or return fire after a visible enemy volley. The short opportunity ends under sustained fire, and the movement commitment checks for a second visible threat. The opponent's remaining cooldown is private.

With the first traffic rule, the four-mech ramp drill passed but pilots bunched in team fights. On the first 12 fixture pairs per format, turning on only that rule increased slow slope clusters from 0.05% to 1.48% in 8v8 and from 0.08% to 2.53% in 12v12. The revised rule preserves lateral clearance, leaves reverse room, yields only to same-direction traffic when metering a queue, and checks teammate occupancy before choosing a passing lane or an upper shoulder. An isolated nonlight facing a fresh threat can rendezvous with its trailing wing while keeping its guns on the contact. The revision uses a 5 m friendly firing lane. The control uses 3 m.

## Focused reproductions

| Drill | Result |
|---|---|
| Four pilots ascending a Canyon ramp, leader stopped for six seconds | Time accumulated by hull pairs within 2.5 m fell from 5.2 to 0 pair-seconds. The rear mech advanced 200 m versus 224 m in 13.5 seconds. All four pilots also cleared a separate four-way junction with both controllers. |
| Walkable upper shoulder next to an approach | The revised pilot chose a connected shoulder 9.6 m higher and could rejoin the original approach. |
| JagerMech peeking over cover | The original pilot remembered a ridge where its cockpit cleared cover and all three UAC muzzles were screened. The trade rule discarded that location. In a separate controlled peek the Jager's first actual UAC release moved from 0.733 s to 0.367 s. |
| Stock Nova separated from its wing | With a wingman 180 m behind and no covering fire, the pilot selected the wing as its rally point. The approach cap was 0.22 for isolated travel and 1.00 with cover or a nearby teammate. The stock Nova was introduced only in this decision drill. |
| Covered 2v1 and last survivor | The teacher requested 0.80 forward throttle on the covered 2v1 crossing and 0.85 without jets on a recent unseen track in a 1v1. A hot final survivor still cooled. |

[Route drill](../tests/canyon_team_routes_tests.cpp) · [Trading drill](../tests/canyon_trade_timing_tests.cpp) · [Nova and endgame drill](../tests/canyon_team_tempo_tests.cpp)

## Reproduction

The initial experiment and its fresh confirmation used successive snapshots of the team-doctrine study roster. The first schedule had base seed 60241739. Confirmation had base seed 78134691. Every 8v8 team had two pilots per weight class, and every 12v12 team had three. Each fixture used fixed rosters and spawns and exchanged controllers between sides. Two fixtures in three started close and one at a full drop. Alternating fixtures used a held-out refit where available. The arena checked actual class counts, spawn and lineup fingerprints, and Elite gunnery. The limit was 600 s. On timeout the team with more living mechs wins. With equal survivors, a team-damage lead greater than 15 wins. Otherwise the result is a draw.

From the worktree root, the following reproduces the primary confirmation. The command uses the same four settings as the confirmation doctrine file.

```bash
g++ -std=c++17 -O3 -march=native -pthread -ISource/MechPrototype -Itools/mech-ai \
    tools/mech-ai/teacher_arena.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-scripted-arena
/tmp/canyon-scripted-arena Content/CanyonAI/canyon_tactical_map.bin Content/CanyonAI/canyon_geometry.bin \
    8,12 96 78134691 12 'v2:+bTradeTiming,+bTeamTempo,+bTeamRoutes,LaneRadiusCm=500' v2 \
    --seconds=600 --behavior --csv=/tmp/canyon-confirm.csv
python3 tools/mech-ai/analyze_canyon_doctrine.py /tmp/canyon-confirm.csv
```

The simulator uses a single surveyed ground height per horizontal location. Live walkers also have collision, movement recovery and opening waypoints. The upper-terrain measure counts pilot-seconds on surveyed ground at least 50 m high. It does not identify the particular valley ridge from a spectator replay. A dry Jager peek is a brief sighting with no weapon emission, and either mech can break sight. Return fire can include an ongoing beam. The small number of natural 1v1 endgames limits what they can establish about hill jumping. The held-out results cover scripted Canyon pilots. Transfer to the neural pilot and the Windows match requires separate evidence.

For a future isolated Windows spectator build from this branch, select `-CanyonPilot=v2 -CanyonTactics=2 -CanyonDoctrineSet=bTradeTiming=1,bTeamTempo=1,bTeamRoutes=1,LaneRadiusCm=500`. The private validation here used the headless arena.

[Matched team endgames](../Saved/team-doctrine/confirm-mirror-summary.md) · [Fixture audit](../Saved/team-doctrine/audit.txt) · [Detailed metric definitions](../Saved/team-doctrine/PROTOCOL.md) · [Initial match schedule](../Saved/team-doctrine/run.py) · [Fresh confirmation schedule](../Saved/team-doctrine/confirm.py)
