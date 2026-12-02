# Range bot

An AI pilot for the flank Timber Wolf. It flies with the same controls a player has (throttle, leg steer, torso and arm aim goal, firing groups, jump jets), so the drive curves, aim slew, heat and shutdown rules limit it exactly as they limit you.

## Run it

```powershell
.\Scripts\Windows.ps1 Test      # portable suite, now including the bot duels
.\Scripts\Windows.ps1 PlayBot   # builds and launches with -RangeBot
```

Optional launch arguments: `-RangeBotSkill=Recruit|Regular|Veteran|Elite` (tactical skill, defaults to Elite; every tier uses Elite aim), `-RangeBotSeed=N`, `-RangeBotLog` (one status line per second in the log). **F6** repairs and rearms both mechs and resets the bot. Without `-RangeBot` the range is unchanged, so the packaging smoke checks still see a stationary flank target.

## How it decides

`Source/MechPrototype/MechBotBrain.h` is engine-free:

- The bot selects a visible opponent and scans it with the player's sensors. Armor becomes available after 2 seconds below 300 m, 4.5 seconds from 300 m to under 500 m, and 7 seconds from 500 m to the stock 800 m sensor limit. Losing contact hides the readout and drains elapsed scan time. The bot acts on a snapshot delayed by its reaction time (0.19 s for every tactical tier).
- **Range:** fights at the longest range that keeps 85% of its point-blank laser DPS. That works out to 450 m for the stock Prime. It recomputes the band as it loses weapons.
- **Movement:** strafes across the line of fire, bending in or out to hold the band, and reverses when the goal is behind it so its torso keeps the target in view.
- The bot taps the laser groups that deal the most damage within its heat ceiling (78 to 92% by skill). The tap lasts one weapon simulation step. It can wait up to 0.6 s for a bigger volley and checks aim on the arm or torso that carries each group.
- After the arsenal reports a beam start and the burn finishes, the bot can twist 65° to show its healthier flank. It turns back in time for the next volley, accounting for weapon recycle and heat.
- **Component choice:** weighs the payoff per point of armor against the chance its aim wander keeps a beam on the component at the current range. It never deliberately aims for the cockpit (see below).

## Measured in tests/bot_brain_tests.cpp

| Matchup (12 to 30 seeded runs) | Result |
|---|---|
| Regular vs range dummy at 450 m | kills in 47 s, 87% of beam damage lands |
| Regular vs 49 km/h strafer | kills in 81 s, 70% lands |
| Veteran vs strafer | 52 s |
| Recruit vs strafer | 147 s |
| Heat shutdowns, any skill | 0 |
| Regular mirror | 8 to 12, averages 505 m while engaged, twists after 61% of volleys |
| Veteran vs Regular / Regular vs Recruit | 29 to 1 / 30 to 0 |

The duel harness is an open plain with no cover, so it measures gunnery and heat discipline only.

## Loadouts

The bot reads its own fit from the arsenal's loadout, socket by socket, so OmniPod changes reach its volley, heat and range choices. It budgets the classic heat penalty for weapons started within the same half-second, even when a firing arm is shot off. A fit with no working lasers sets its range band from its other direct-fire weapons. The bot cannot see the enemy's pods, so it rates the enemy's components as if they were the stock Prime's.

## Known limits

These limits describe the offline training opponent. The current multiplayer release uses human pilots and keeps the bot for gunnery and heat checks. [Master TODO](../MASTER_TODO.MD.txt)

- **No cover use or pathfinding.** The bot strafes in the open and recovers from walls by reversing and jetting.
- The bot fires lasers and machine guns. It skips groups containing a working, loaded LRM rack. It can keep firing a machine-gun group after its last laser is destroyed.
- **Cockpit balance:** the provisional cockpit box is 1.4 m wide with 33 armor plus structure, and one full laser alpha (41 damage) destroys it. A veteran-accuracy bot aiming for it would hit about 70% of the time at 450 m, so it is excluded from deliberate targeting. Human pilots can still do this, so the box needs a balance pass.
