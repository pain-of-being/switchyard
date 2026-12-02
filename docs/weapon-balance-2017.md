# October 2017 weapon balance

The portable catalogue contains the 118 player weapon items in MWO client `1.4.139.0`, from Steam depot `342201`, manifest `1219386698088270022` (October 19, 2017). It covers 63 Inner Sphere and 55 Clan items, including four automatic-defense systems and 14 Artemis launchers that inherit their rack's base numbers. The exporter reads `Game/GameData.pak` → `Libs/Items/Weapons/Weapons.xml`. The XML SHA-256 is `dea6350abfbd2090a11faae85dd547c223160717d799de39bd3e0b2a372af0fa`. [Exporter](../Scripts/ExportWeaponCatalog2017.py) · [Generated data](../Source/MechPrototype/WeaponCatalog2017.inl) · [PGI's October balance notes](https://mwomercs.com/news/2017/10/1910-patch-notes-14137-18oct2017)

The release backlog tracks which additional weapons and equipment need a complete pilotable fit. [Master TODO](../MASTER_TODO.MD.txt)

## Fitted weapons

The Lab, HUD, bot damage estimate and weapon impacts use the same range curve for a given installation. The permanently trained pilot gets the 5% Fast Fire cooldown reduction on either chassis. The Victor's four stock weapon types use the same installation rules as the Timber Wolf's five. [Definitions](../Source/MechPrototype/WeaponDefinitions.h) · [Firing model](../Source/MechPrototype/TimberWolfArsenal.h)

| Weapon | Tons | Slots | Full damage (m) | Furthest reach (m) |
| --- | ---: | ---: | ---: | ---: |
| Clan ER large laser | 4 | 1 | 0–740 | 1480 |
| Clan ER medium laser | 1 | 1 | 0–400 | 800 |
| Clan medium pulse laser | 2 | 1 | 0–330 | 561 |
| Clan large pulse laser | 6 | 2 | 0–600 | 840 |
| Clan machine gun | 0.25 | 1 | 0–130 | 260 |
| Clan LRM 20 | 5 | 4 | 180–900 | 900 |
| Clan Gauss rifle | 12 | 6 | 0–660 | 1320 |
| IS AC/5 | 8 | 4 | 0–620 | 1240 |
| IS LB 10-X | 11 | 6 | 0–540 | 1620 |
| IS UAC/5 | 9 | 5 | 0–600 | 1200 |
| IS PPC | 7 | 3 | 90–540 | 1080 |
| IS ER PPC | 7 | 3 | 0–810 | 1620 |
| IS Gauss rifle | 15 | 7 | 0–660 | 1320 |
| IS SRM 6 | 3 | 2 | 0–270 | 270 |
| IS Streak SRM 2 / 4 / 6 | 1.5 / 3 / 4.5 | 1 / 1 / 2 | 0–270 | 270 |
| Clan Streak SRM 2 / 4 / 6 | 1 / 2 / 3 | 1 / 1 / 2 | 0–360 | 360 |
| IS medium pulse laser | 2 | 1 | 0–220 | 440 |
| IS large pulse laser | 7 | 2 | 0–365 | 730 |

Streak SRMs require a completed missile lock, direct sight and a target within launcher range. Holding the trigger while acquiring lock fires the rack as soon as those conditions are met. A denied pull costs zero heat and ammo. A successful pull launches all two, four or six missiles together on a flat homing path. The game chooses among seven body regions for guidance and applies damage to the first surface each missile actually hits. The IS rack does 2 damage per missile at 280 m/s and uses 120-round full bins. The Clan rack does 1.7 damage at 260 m/s and uses 140-round full bins. Both use the existing SRM audiovisual effects.

The standard IS PPC starts dealing damage at exactly 90 m. A Clan LRM at 90 m deals 25% damage and still deals 100% at its 900 m cutoff. IS LRMs use a step at 180 m. The seven-point ATM curve goes from zero below 120 m to 150% at 120–270 m, crosses successively lower damage bands and retains 50% through 1100 m. [Boundary tests](../tests/weapon_definition_tests.cpp)

To repeat the IS ER PPC range check, fit it in the Victor’s left arm and assign that weapon alone to group 1. On the saved profile, launch Canyon with `-DragonSlayer -RangeSmoke -RangeWeaponFalloff -RangeERPPC -UseFixedTimeStep -fps=60`. The drill measures armor loss at 89 m and 1,215 m.

The Clan ER PPC and IS snub-nose PPC apply 25% of the range-adjusted direct damage to each adjacent section on the same facing. A center-torso hit reaches both side torsos. A side-torso hit reaches the center torso and that arm. A limb hit reaches its side torso, and a cockpit hit stays on the cockpit. The IS light and heavy PPCs apply pinpoint damage. The stock IS AC/2 fires one falling 2-damage shell at 2,200 m/s per round. Its full and half-ton donor bins carry 100 and 50 rounds.

## Ultra autocannons

Both tech bases can fire UAC/2, /5, /10 and /20. The IS guns fire 1, 1, 2 and 3 shells per pull respectively. The Clan guns fire 1, 2, 3 and 4. Shells leave the muzzle 0.11 seconds apart. A four-shell UAC/20 spends four rounds, deals up to 20 total damage and finishes its burst after the trigger is released. The last few rounds of a bin still fire a partial burst. Each shell follows its own flight path.

Holding the trigger cycles normally. A fresh press after the burst and its shell interval can start one extra burst during cooldown. Repeated double-taps build the same deterministic jam counter as the existing IS UAC/5. Ammo comes from the fitted caliber and tech base. On mixed-bin Clan fits, one full and one half-ton UAC/10 bin hold 69 and 33 shells respectively. [Weapon definitions](../Source/MechPrototype/WeaponDefinitions.h) · [Firing cycle](../Source/MechPrototype/TimberWolfArsenal.h)

## Classic simultaneous-fire heat

A half-open 0.5 s window counts new starts. The free limits are two Clan ER larges, three standard or ER IS large lasers together, two PPCs together, and six medium lasers together across technologies and pulse, ER, standard and heavy variants. Other weapons pay their normal discharge heat. For the first excess barrel, the third Clan ER large adds 7.2 heat, the fourth IS ER large adds 9.6, the third standard IS PPC adds 11.97, and the seventh Clan ER medium adds 7.056. [Timed and mixed-family tests](../tests/weapon_group_tests.cpp)

Switchyard prices each excess start using the highest historical base heat and penalty coefficient in its active family, multiplied by the weight for the simultaneous barrel count. The coefficients and raw client trigger levels are in the catalogue. The eleven weights for counts 2 through 12 match the float table at byte `0x1e20344` of the archived `Bin64/MWOClient.exe` (SHA-256 `4c9a27ead4b0494cbbc4f34ceaa02f2e62b93a3942239317cc259d498ca420f6`). The project uses the requested four free limits in place of the donor’s wider set of heat links. [Heat calculation](../Source/MechPrototype/TimberWolfArsenal.h)

## Discharge timing and catalogue expansion

Each mech can charge two Gauss rifles at a time across all weapon groups and alpha strike. A third rifle can begin its 0.75 s charge when a slot frees. Use separate groups to release a pair followed by the third rifle. [Firing cycle](../Source/MechPrototype/TimberWolfArsenal.h)

The current audiovisual cycles use the established playtest tuning. The archived Clan ER large and ER medium burns last 1.35 and 1.25 seconds with 3.75 and 4.5 seconds of base cooldown. Their live burns last 1.25 and 1.05 seconds with 4.25 and 4.0 seconds of base cooldown. The archived Clan medium pulse burns for 0.90 seconds and the live pulse for 0.80. The archival Clan LRM 20 launches one missile every 0.05 seconds at 160 m/s. The current installation launches two every 0.05 seconds at 175 m/s indirectly. The archived IS PPC and Gauss travel at 1200 and 2000 m/s, while the current bolts travel at 1400 and 2200 m/s. The reference also retains the source damage and ordinary heat values alongside the live definitions. [November live-client comparison](timber-wolf-parity.md) · [Archived definitions](../Source/MechPrototype/WeaponCatalog2017.inl)

The live catalogue contains 92 manually triggered weapons and designators. Imported stock bays arrive armed. Add future types at the end of the live catalogue once their firing cycle, ammunition, mount and audiovisual behavior run in the Lab and cockpit. Other source families include ultra, rotary and pellet autocannons, charge rifles, Artemis, ATM and rocket launchers, and TAG, NARC and automatic defensive equipment. [Loadout eligibility](../Source/MechPrototype/MechLoadout.h)

To compare the generated table with an installed copy, run `python3 Scripts/ExportWeaponCatalog2017.py "/path/to/2017" --check`.

The stock CTF-3D carries 46 LB 10-X shells and 40 UAC/5 rounds. Each LB shell releases ten one-damage pellets. A fresh trigger press at least 110 ms after a UAC/5 shot can fire one extra round during recycle. Each extra shot adds 0.14 toward a deterministic jam. Reaching 1 adds a 4.5-second recycle and keeps the fractional remainder. These firing values use the 1.4.343.0 donor and the range curves above use October 2017.

The CTF-3D(C) keeps its factory head ammo bin, right-torso AC/20 and laser. Like every XLR, its engine takes zero side-torso critical slots. The head ammo bin can move into the right torso alongside the AC/20 and laser.

The October stock expansion adds 30 weapon IDs. LB-X guns spend one shell for a cluster of pellets. Rotary cannons spin up on held fire, then fire individual projectiles and build deterministic jam pressure. Artemis racks use their own ammunition, add one ton and one critical slot, and tighten direct-fire spread. ATMs use the archived distance bands. TAG marks last one second from the last beam contact, and a NARC hit marks the target for 22 seconds. Marked opponents improve friendly seeker acquisition and guided missile spread. The new installations share existing weapon sounds and presentation assets.
