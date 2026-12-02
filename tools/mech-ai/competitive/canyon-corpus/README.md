# Canyon Network competitive match corpus

[Open the match library](review.html) to filter by team, year, pilot or behavior and jump to the footage. The CSVs open directly in a spreadsheet or Python. Each observation links to its source and video time.

One pilot is listed under the pseudonym `Pilot-OZ-01` in the public match records.

## Coverage

| Event year | Tournament drops | Scrims | Footage |
| --- | ---: | ---: | --- |
| 2014 | 5 | 0 | MRBC and MCW cockpit uploads |
| 2015 | 3 | 0 | MRBC cockpit uploads, including a later edit with comms |
| 2016 | 5 | 1 | MRBC cockpit uploads, including opposite teams in one drop |
| 2017 | 11 | 0 | Ten World Championship broadcast drops and one MRBC cockpit drop |
| 2019 | 4 | 0 | Championship Series semifinal and finals broadcasts |
| 2022 | 8 | 0 | Championship Series broadcasts |
| **Total** | **36** | **1** | **34 public recordings, 33 sampled visually and one alternate catalogued from metadata** |

A drop is one round on Canyon. One broadcast can contain several drops. Two uploads of CSJ–228 show the same drop, and the BTD and ISEN uploads show the same fight from opposite sides. Each pair shares a drop ID. Year refers to the competition season even when someone uploaded the footage later. The row labels A, B and C distinguish reviewed Canyon drops within an upload and can differ from official round numbers.

## Examples for bot behavior

- **A push can be grouped and still be unsupported.** In EON–RJFS, two RJFS Arctic Cheetahs round the bend before the heavier guns have a clear lane. The lights die early. Burya and Pelmeshek record 218 and 97 damage in that loss, versus 678 and 254 when RJFS wins the preceding Canyon drop. A trainer can distinguish a nearby ally from one who can actually fire on the intended engagement. A two-drop comparison cannot isolate why a team won. [First result](https://www.youtube.com/watch?v=ewkvzTj9Lj0&t=306s) · [Second approach](https://www.youtube.com/watch?v=ewkvzTj9Lj0&t=545s) · [Second result](https://www.youtube.com/watch?v=ewkvzTj9Lj0&t=715s)
- **Weapon choice matters within the same variant.** In a single 2017 drop Lizzee's Supernova C shows four ER medium and four ER large lasers. FunkyCat's Supernova C shows six ER larges. Use confirmed weapons to infer comfortable firing distance. Both pilots appear as SNV-C in the team lineup. [Lizzee's weapon card](https://www.youtube.com/watch?v=ewkvzTj9Lj0&t=910s) · [FunkyCat's weapon card](https://www.youtube.com/watch?v=ewkvzTj9Lj0&t=981s)
- **Watch what happens between volleys.** A 2015 Enforcer fires beside a rock at 2:44 with 33% heat. Three seconds later the rock fills much of the sightline and heat reads 30%. A separate Stormcrow recording shows two aimed salvos with a near rock between them. These are examples for testing exposure time during a weapon cycle. Neither pilot's intent is observable. [Enforcer](https://www.youtube.com/watch?v=1ywd6JI0dj8&t=158s) · [Stormcrow](https://www.youtube.com/watch?v=-E7kXt2bkXo&t=139s)
- **Two pilots have different information at the same instant.** The Stormcrow and Firestarter recordings share 13 verified countdown readings. At 13:04 the Firestarter HUD shows critical damage while the Stormcrow sees mechs around the spire. The Firestarter is destroyed seconds later. The recordings do not establish which pilot fired every visible beam. [Paired frames](paired-cockpits.jpg) · [ISEN cockpit](https://www.youtube.com/watch?v=Lpa_cEgIaco&t=135s) · [BTD cockpit](https://www.youtube.com/watch?v=Mmmii-_e_rI&t=219s)
- **An objective can change the value of holding range.** In the 2019 final, members of the post-series panel discuss how EmP's position denied the usual aggressive approach to Theta. One JGx pilot is still alive when EmP wins the drop 750–454. Use the cap timer when comparing a push with continuing to trade. [Late fight](https://www.youtube.com/watch?v=Dp1sTaPRPXo&t=21190s) · [Result](https://www.youtube.com/watch?v=Dp1sTaPRPXo&t=21385s) · [Player interview](https://www.youtube.com/watch?v=Dp1sTaPRPXo&t=21530s)

## Files

| File | Contents |
| --- | --- |
| [drops.csv](drops.csv) | Canonical drop, competition year, teams, partition and reviewed segment. The 22 broadcast rows include the final resource scores and winner. For these rows side A is blue and side B is red. In cockpit rows the team order identifies the matchup. Bounds are the indexed segment of the primary video. |
| [sources.csv](sources.csv) | Upload metadata, perspective, public link and series group. Source group links multiple perspectives. One full finals broadcast is conservatively grouped even though it covers more than one series. |
| [observations.csv](observations.csv) | 84 timestamped observations. 58 are new and 26 carry forward the project's previously reviewed drops. Visible events and caster or interview interpretation have separate fields. Windows are approximate. |
| [approaches.csv](approaches.csv) | 30 movement decisions in the existing trainer's input schema, including its original 14. Twenty development labels and ten held-out labels. A 1 in closes means the subject moves toward the engagement. A blank companion or established-lane feature means unknown. Keep the corpus CSV separate from the original input to avoid double counting. |
| [lineups.csv](lineups.csv) | 352 variant seats across 44 team lineups. Each eight-mech side was read from the live HUD and cross-checked against the final roster as a multiset, including duplicate variants. Slot is the displayed HUD order. |
| [pilot_results.csv](pilot_results.csv) | All 352 end-of-drop pilot results from those 22 broadcasts. Variant, survival, match score, kills, assists and damage. Team assignment follows pilots and chassis on the final scoreboard. Two 2022 broadcasts had the team banners reversed relative to the actual rosters (CSPS–DP-S and JGx–ABIN). |
| [weapon_cards.csv](weapon_cards.csv) | 43 weapon rows on 28 observer readouts. Quantity is what the HUD shows at that point in the fight. Zero can mean all weapons of that type have been lost. A partial damaged loadout cannot reconstruct the starting fit. |
| [cockpit_gauges.csv](cockpit_gauges.csv) | 96 samples, every three seconds for a selected 33-second window in each of eight uploads. 91 readable heat and 62 readable speed values. Positive own-beam sightings and warnings are included where clear. Blanks mean unreadable or unlabelled. Camera mode flags the destruction screen. |
| [paired_views.csv](paired_views.csv) | 13 matching whole-second game-clock readings from opposing cockpit recordings. Separate columns give the video time for each pilot. Alignment precision is one displayed second. |
| [checkpoints.csv](checkpoints.csv) | 361 distinct video/time points identified during review. There are 380 rows because the same frame may support a score check, cockpit sample, or alignment. |

## Training use

Use 2014–2017 cockpit and broadcast examples for movement and exposure. The 2019 matches add objective decisions and different team compositions. Keep the eight 2022 drops together for a later-era evaluation. Compare behaviors across eras before transferring map coordinates, weapon ranges, team build frequencies, or scoring incentives to Switchyard's October Canyon. Avoid drawing conclusions about public-queue play from these tournaments.

Split by match or series before sampling windows. Preserve the original held-out JGx–RJFS match. Never feed final damage, death, winner, or an observer's view of enemies behind cover to an acting bot. They are useful for retrospective evaluation. Visible gun counts and cockpit heat are individual observations. The footage cannot supply every pilot's build, weapon-ready flag, inputs or tick-by-tick position.

The corpus can be evaluated with the existing approach trainer using its `--csv` option. This collection does not change the running bot policy. A useful first Canyon replay benchmark is whether a short-range pair waits for supporting guns to clear a corner, and whether a ranged mech uses cover during dead time while preserving its next shot. Measure those separately across loadouts and on the reserved drops.

The 2022 playoff archive is linked from PGI's official results. Four fully readable native match IDs appear in the index. Other scoreboards either did not expose an ID or covered digits with a stream overlay. The IDs are transcribed from the screen. The tables here come from publicly visible footage. PGI's private match API requires a published match ID and an API key. [PGI 2022 results and archive](https://mwomercs.com/news/2022/12/2695-mwo-comp-cs2022-final-results) · [PGI competitive API notes](https://mwomercs.com/news/2017/07/1859-patch-notes-14126-18jul2017)
