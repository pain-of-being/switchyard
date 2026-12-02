# Canyon duel

Both pilots need the same Windows duel build. In the checkout, open **Launch-Playtest.cmd**. It opens the newest complete build under `Artifacts`, so if the host runs a different build, pass that build's `MechPrototype.exe` as the launcher's argument. On a second PC, extract the same private playtest ZIP and run **MechPrototype.exe** next to **Playtest.txt**. Sign in under **Pilot Account**, equip a mech in the hangar, and press **Join Playtest**. On a fresh profile, select a bay, open **Loadout**, fit a compatible weapon and choose **Apply & rearm**. The first pilot can move while waiting for the second. A sleeping host can take several minutes to start. The button shows its progress.

If a fresh Windows installation asks for the Visual C++ runtime, the ZIP includes `Engine/Extras/Redist/en-us/vc_redist.x64.exe`.

Every installed chassis is available to every pilot. The host validates the selected chassis, weapons, armor and ammo against the Mech Lab rules.

## Match rules

The first side to win **two rounds** wins the match. The cockpit shows the score and time remaining. Destroy the opposing mech or team to win a round. If both sides fall within half a second, the round is drawn. At the five-minute limit, the side with more mechs standing wins. With equal survivors, the host compares enemy armor and structure damage dealt during that round, rounded to whole points. Equal damage is a draw. Each drawn round awards zero wins and another round is played, including at 1–1.

Six seconds separate rounds. Each pilot returns with the same fitted mech and firing groups, fully repaired and rearmed. At match end, both sides see the same score and damage totals, with **Victory** or **Defeat** for their side. Choose **Rematch** to vote for another series. Once every pilot votes, the same connections start at 0–0. **Return to Hangar** leaves immediately. The final result stays available if an opponent leaves first. A replacement pilot starts a fresh pairing. During play, **Esc → Quit Match** also returns to the hangar.

## Targeting and controls

**R** selects a detected enemy and immediately starts gathering target information. The scan continues automatically while the target is tracked. The October 2017 sensor cone extends 60° to either side of the unzoomed weapon sight. A ridge can block a personal return. A wingman with a live spot can report an enemy outside your cone. When several contacts are available, R gives priority to the enemy under the sight, then to the smallest sideways distance from the sight line. With your aim steady, repeated presses step to the next contact and wrap, so a lone contact stays selected. This was the original **R** binding, the client's `m_next_target` action, labeled **Target Lock** in MWO. In the range and in Canyon battles against AI pilots, a selected enemy that leaves your sensors stays tracked for five seconds before the target is lost. AI wingmen keep their own lock the same way and share it while their sensors hold the contact. Online duels still keep a hidden selection until you clear it. Switchyard also binds **=** and **-** to cycle forward and backward through detected enemies, and **Comma** to clear immediately. Missile lock has its own aiming and timing requirements.

Hold **Q** to identify detected enemies and see friendly pilot, chassis, range and health information. Q temporarily shows friendly markers even if you hid them with **semicolon**. Release Q to return to your usual display. The brackets appear on selection. The upper-right display shows scan progress and opens the selected enemy’s armor diagram when the scan completes. A lost return hides live damage immediately. The scanner keeps its progress through the first quarter-second of an interruption. [PGI’s HUD notes](https://mwomercs.com/news/2016/12/1680-hotfix-now-scheduled-for-15dec2016)

Open **Settings → Controls** from the hangar or cockpit pause menu to change a key, add an alternate, or restore defaults. **Apply** updates your controls immediately and saves them for future launches.

The yellow arrow on the center minimap marks your mech. Blue diamonds show living teammates and red diamonds show detected enemies. Light mechs have an empty diamond, mediums have a vertical line, heavies have a horizontal line, and assaults have both. Your selected enemy has a solid red diamond with a gold outline. Its gauges show actual speed, throttle command, jump fuel and heat. A red arc points toward fire that damaged your mech. The impact can jolt the view while the guns hold their bearing.

AC/5 shells drop under gravity. The pilot predicts the same arc the host uses for collision. Gauss and PPC shots fly straight. A hit that destroys a limb immediately sends 40% of the excess to its side torso, then 40% of any further excess to the center torso.

## Mark a disputed hit

Press **U** during an online match. Either pilot can mark an exchange, including the pilot who took the hit. The cockpit shows a short bookmark ID. The host and each connected pilot save the preceding six seconds under that same ID. Weapons keep firing while the files are written.

Client files end in `.duelclip` under the game's `Saved/DuelBookmarks` folder. An installed Windows build usually puts it under `%LOCALAPPDATA%\MechPrototype`; a portable development build can use `MechPrototype\Saved` beside the packaged game. Copy the pilots' clips and the host clip into one folder. Open that folder with the replay viewer, or pass a single clip to select its bookmark.

```powershell
python Replay/Replay-CanyonDuel.py C:\Playtests\DuelBookmarks --open
```

Run the example from the extracted playtest folder. In a source checkout the viewer is `Scripts/Replay-CanyonDuel.py`. Choose a firing pilot to compare the sight in that cockpit with the armor or cover the host recorded. The viewer also opens a partial exchange when only one side is available. A victim can mark a shot without firing, so their file may contain the bookmark and zero firing samples. [Retrieve the hosted recording](../tools/canyon-duel/README.md#collect-a-hosted-bookmark)

## Four-pilot Canyon match

A host started with `-DuelTeams` runs 2v2. Clients use their usual Join Playtest button. The first and third arrivals fly together, as do the second and fourth. The scored match opens when all four pilots are seated. An allied mech can shield a teammate by absorbing fire without losing armor.

A team can keep fighting after one mech goes down. The first team to win two rounds wins the match. All four pilots must vote for a rematch. When someone leaves, a replacement starts a fresh match. The ordinary cloud configuration uses two seats.

From the project root, `Scripts/Test-CanyonTeams.ps1 -ExecutablePath <Win64 build of this checkout>` runs four clients through scoring, seat replacement and a four-vote rematch. Add `-Targeting` to fire from two cockpits at a turning enemy, switch opponents, and intercept fire with a wingman.

From the project root, `Scripts/Test-CanyonDuel.ps1 -ExecutablePath <Win64 build> -Case Series -RenderShooter` plays a two-client match and rematch with a shortened round clock and captures the result screen. Use `-Case SeriesExit` to try both hangar exits, including the pilot who stays on the result screen after their opponent leaves. For a private host, `-DuelRoundSeconds=N` sets the round clock between 10 and 1,800 seconds. The default is 300.

Canyon uses protocol 13 for armor material, structure and cooling in the fitted loadout. Use the same version on the host and each client. Add `-Stalker` to the local `Test-CanyonDuel.ps1` clean or jitter trial to fly two stock STK-3Fs. The host validates each loadout and each client checks the local and remote models during play. With `-Case Missile -Stalker`, the host selects a lane beyond the 180 m arming distance and the trial follows all twenty missiles back to their individual tubes. For mixed pilots, use `-ShooterChassis CN9-A -TargetChassis CPLT-C1` in the jitter trial or `-Case Missile -ShooterChassis CPLT-C1 -TargetChassis TBT-5N` for the paired LRM15s. A missing required chassis pack sends the pilot back to the hangar with a message. Use a matching client and server for internet play.

## How shots resolve

The host simulates both pilots at 60 steps per second. A pilot predicts their own controls and weapon presentation immediately. Server snapshots acknowledge inputs, correct the local mech, and carry the opponent’s posed joints. Each input identifies the snapshot time actually shown to the shooter. The server limits how far it will rewind to 150 ms and also accounts for the measured connection latency.

For a laser or machine gun, a fresh input also identifies the two snapshots the shooter was blending. When the host can verify it sent both to that pilot for the same enemy mech and fit, it rebuilds the visible pose from its own data. Both snapshots must be consecutive, at most 75 ms apart, and inside the pilot’s rewind window. When those conditions fail, or the host is waiting for fresh input, it uses its recorded simulation poses. This matters at the seam between a moving arm and the torso, where a few centimeters can change which plate takes the hit.

When correcting a pilot’s own position, the host also sends the fraction of a centimeter and heading lost when packing the ordinary snapshot. The pilot applies that correction before replaying pending controls. This keeps their cockpit and muzzle aligned with the host’s firing ray near an armor edge.

Each laser burn samples the articulated armor and fitted weapons throughout the burn. A Gauss slug or PPC bolt sweeps through successive poses during its flight. Canyon geometry competes for the first contact on every trace. The server applies armor and structure damage and confirms the hit marker. Clients send controls and requested aim angles. Ammo, heat, cooldowns and combat outcomes are decided on the host. A missing input stops new firing cycles after 150 ms. A Gauss rifle already charging waits for the pilot’s release or its normal charge timeout.

When both pilots have a laser or machine-gun hit on the same simulation step, the host traces both pilots’ shots before applying the damage. Both can land a lethal hit on that step. During an input gap the host keeps simulating the last controls. On receipt of newer aim samples, it can skip expired samples that repeat the same controls while retaining trigger presses and releases.

## Reproducing a hit

From PowerShell at the project root, pass the path to your extracted playtest. This example adds 20–75 ms of outgoing latency, 2% packet loss, and a 280 ms input interruption to the target. Use `-Case ShooterJitter -Gauss` to put the impaired connection on the firing Victor. Use `-Case Missile` for a stock Timber Wolf salvo that records each tube at launch and impact while the pilot changes aim. `-RenderShooter` also captures the cockpit. Each run uses fresh profiles and its own match process.

```powershell
.\Scripts\Test-CanyonDuel.ps1 -ExecutablePath C:\Playtests\Windows\MechPrototype.exe -Case TargetJitter
```

Run `python Scripts/Replay-CanyonDuel.py <trial-folder>` on a local trial in `Saved/CanyonDuel/Trials`. Open **ShotReplay.html** and use **Contacts** to find differences in surface, body section or torso facing. **Timing** selects fresh inputs, steps the host simulated while waiting for input, or projectile arrivals. **Tested pose** shows which contacts used the shooter’s displayed pose. Each sample shows the pilot’s sight, the server’s contact and damage, and the accepted rewind time. A guided missile’s line joins its launch point and final contact. Its path can curve between them. Private cloud join logs can contain short-lived admission tickets.

The first service is one two-seat host in Oregon with on-demand wake, idle stop and a four-hour uptime cap. The operator guide covers starting, stopping, publishing a matching build and removing the cloud resources. [Cloud operations](../tools/canyon-duel/README.md)
