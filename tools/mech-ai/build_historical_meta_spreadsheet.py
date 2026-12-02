#!/usr/bin/env python3
"""Compile the definitive MWO Historical Meta Build Pool (Pre-Clan 2013-2014 IS Classics
+ 2017 GMan129 MetaMechs Tier 1/2 Ranked Builds) and cross-audit every chassis & weapon
against the October 2017 MWO client archive and Switchyard's current C++ codebase.

Read-only with respect to C++ source files (safe to run while chassis/weapon imports run).
Set MWO_2017_GAME and METAMECHS_ARCHIVE to override the client and source archive directories.
Outputs:
  - docs/mwo_meta_pool_2014_2017.xlsx  (5-tab styled Excel workbook)
  - docs/mwo_meta_pool_2014_2017.csv   (Master curated pool CSV)
  - docs/data/metamechs_archived_lists_2014_2017.json (Permanent verbatim MetaMechs archive)
"""

from collections import Counter
import csv
from html import unescape
import json
import os
from pathlib import Path
import re
import xml.etree.ElementTree as ET
from xml.sax.saxutils import escape as xml_escape
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[2]
MWO_2017_GAME = Path(os.environ.get("MWO_2017_GAME", Path.home() / "Downloads/Canyon-Network-2017/2017/Game"))
SCRATCH_ARCHIVE = Path(os.environ.get("METAMECHS_ARCHIVE", ROOT / "Saved/metamechs_2017"))

# ---------------------------------------------------------------------------
# Curated 62 Non-Redundant Iconic Builds (2013-2014 Pre-Clan IS + 2017 Meta)
# ---------------------------------------------------------------------------
# Tuple fields:
#   (variant_key, chassis_label, faction, era_tag, meta_rank_note,
#    archetype, build_weapons, engine_and_upgrades, role, needs_is_buff)
CURATED_META_POOL = [
    # ==================== LIGHTS (13) ====================
    ("ach-prime", "Arctic Cheetah", "Clan", "2017 Meta", "2017 Comp T1 / Clan T1",
     "SPL / Micro Brawl", "6x cSPL (or 6x cERSL) + Clan ECM + JJ", "XL 240 (Omni), Endo, Ferro, 12 DHS",
     "ECM Knife-Fighter & Scout", False),
    ("ach-a", "Arctic Cheetah", "Clan", "2017 Meta", "2017 Comp T1 Variant",
     "Mid-Range Laser Poke", "5x cERML + Clan ECM + JJ", "XL 240 (Omni), Endo, Ferro, 13 DHS",
     "ECM Flank Poker & Spotter", False),
    ("jr7-iic", "Jenner IIC", "Clan", "2017 Meta", "2017 Comp T1 / Meta T2",
     "SRM Splat Bomber", "6x cSRM4 (or 4x cSRM6 + 2x cSRM4) + JJ", "XL 315, Endo, Ferro, 10 DHS",
     "Hit-and-Run Splat Assassin", False),
    ("jr7-iic-a", "Jenner IIC", "Clan", "2017 Meta", "2017 Comp T1 / Meta T2",
     "Clan Laser Striker", "6x cSPL (or 6x cERML) + JJ", "XL 315, Endo, Ferro, 13 DHS",
     "150 kph Energy Striker", False),
    ("fs9-e", "Firestarter (Ember)", "IS", "Pre-Clan 2014 Classic", "2014 Comp T1 (#1 Pre-Clan Light)",
     "Laser + MG Crit-Hunter", "4x IS ML + 4x MG + JJ", "XL 295, Endo, Ferro, 11 DHS",
     "Jump Brawl & Open-Component Stripper", True),
    ("fs9-s", "Firestarter", "IS", "2015-2017 Quirk Classic", "2017 IS T2 / 2015 Comp T1",
     "Wub Pulse Brawler", "5x IS MPL (or 8x IS SPL on FS9-A) + JJ", "XL 295, Endo, Ferro, 12 DHS",
     "Short-Burn Leg & Rear Hunter", True),
    ("jr7-f", "Jenner", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T1 (#1 Classic Striker)",
     "6-Medium-Laser Striker", "6x IS ML + JJ", "XL 300, Endo, Ferro, 13 DHS",
     "Classic High-Speed Wingman Striker", True),
    ("jr7-o", "Jenner (Oxide)", "IS", "2016-2017 Meta", "2017 Comp T1 / IS T1",
     "IS SRM4 Bomber", "4x SRM4", "XL 295, Endo, Ferro, 10 DHS",
     "Tanky Close-Range SRM Striker", True),
    ("rvn-3l", "Raven", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T2 (#1 ECM Sniper Scout)",
     "ECM ERLL Sniper", "2x IS ERLL + IS ECM", "XL 295, Endo, Ferro, 11 DHS",
     "Extreme-Range Flank Poker & ECM Spotter", True),
    ("rvn-4x", "Raven", "IS", "2017 Meta", "2017 Comp T2 / IS T2",
     "High-Mount LPL Poker", "2x IS LPL + JJ (or RVN-2X 2x LL + 2x ML)", "XL 255, Endo, Ferro, 11 DHS",
     "Jump-Capable Ridge-Peeking Light", True),
    ("sdr-5k", "Spider", "IS", "2017 Meta + Pre-Clan (5D)", "2017 Comp T1 / IS T1",
     "Quirked LPL + MG Harasser", "1x IS LPL + 4x MG + JJ (or SDR-5D 3x ML + ECM)", "XL 255, Endo, Ferro, 10 DHS",
     "Tiny-Hitbox Harasser & Finisher", True),
    ("wlf-2", "Wolfhound", "IS", "2017 Meta", "2017 IS T2",
     "Tanky IS Laser Light", "5x IS MPL (or 6x IS ML)", "XL 295-315, Endo, 13 DHS",
     "No-JJ Durable Energy Escort", True),
    ("lct-1e", "Locust", "IS", "2017 Meta", "2017 Comp T2 / Meta T2",
     "165 kph Ankle-Biter", "6x IS ML (or 6x IS SPL)", "XL 190, Endo, Ferro, 10 DHS",
     "Ultra-Small Backstabber & Distractor", True),

    # ==================== MEDIUMS (15) ====================
    ("hbk-iic-a", "Hunchback IIC", "Clan", "2017 Meta", "2017 Comp T1 / Meta T1",
     "Jump PPFLD / Laser Vomit", "2x cERPPC + JJ (or 2x cLPL + 4x cERML)", "XL 255-275, Endo, Ferro, 16 DHS",
     "High-Mount Ridge Poptart / Glass Cannon", False),
    ("hbk-iic", "Hunchback IIC", "Clan", "2017 Meta", "2017 Comp T1 / Meta T2 High",
     "Dual-UAC10 Medium Dakka", "2x cUAC/10 (or 3x cUAC/5) + JJ", "XL 255, Endo, Ferro, 11 DHS",
     "Heavy-Class Ballistic Output on 50t", False),
    ("nva-a", "Nova", "Clan", "2017 Meta + 2014 Wave 1", "2017 Comp T1 / Meta T2 High",
     "Poptart Sniper / 12-Laser Brawl", "2x cERPPC + JJ (or NVA-Prime/S 12x cERSL / 6x cSPL + 4x MG)", "XL 250 (Omni), JJ, 14 DHS",
     "Jump Sniper or Sub-200m Limb-Saw", False),
    ("hmn-prime", "Huntsman", "Clan", "2017 Meta", "2017 Comp T1 / Meta T2",
     "SRM Splat / Poptart Omni", "6x cSRM6 (or 2x cERPPC / Gauss+LPL) + JJ", "XL 250 (Omni), Endo, Ferro, JJ",
     "Versatile Jump Splat & Ridge Trader", False),
    ("scr-prime", "Stormcrow", "Clan", "2015-2017 Meta", "2017 Comp T2 / 2015 Comp T1",
     "97 kph Laser Vomit / Splatcrow", "2x cLPL + 3x cERML (or 5x cSRM6)", "XL 330 (Omni), Endo, Ferro, 17 DHS",
     "Hitbox-Rolling Fast Skirmisher", False),
    ("shc-prime", "Shadow Cat", "Clan", "2017 Meta", "2017 Comp T1 (Extreme Range)",
     "MASC + ECM Jump Sniper", "2x cERPPC (or 1x cGauss + 2x cERML) + ECM + MASC + JJ", "XL 270 (Omni), Endo, Ferro",
     "Extreme-Range Canyon Mesa Sniper", False),
    ("shd-2h", "Shadow Hawk", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T1 (#1 Pre-Clan Medium)",
     "Shoulder Ballistic Poptart", "2x AC/5 (or 2x UAC/5 on 5M) + 1x PPC + JJ", "XL 280, Endo, 11 DHS",
     "High-Left-Shoulder Peek & Poptart", True),
    ("grf-3m", "Griffin", "IS", "Both Pre-Clan & 2017 Meta", "2014 Comp T1 & 2017 Comp T1!",
     "Shield-Arm SRM Brawler", "4x SRM6 (or GRF-2N 4x SRM6 + ECM) + JJ", "XL 300, Endo, 12 DHS",
     "Premier IS Jump-Brawl Escort", True),
    ("hbk-4g", "Hunchback", "IS", "Pre-Clan 2013 Classic", "Iconic IS AC/20 Hunchback",
     "Right-Hunch AC/20 Brawler", "1x AC/20 + 3x IS ML", "STD 250-260, Endo, 12 DHS",
     "Corner-Ambush Pinpoint Brawler", True),
    ("hbk-4p", "Hunchback (Partyback)", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T3 / IS T2",
     "Right-Hunch Laser Boat", "8x IS ML (or 6x ML + 2x LPL)", "STD 260 / XL 275, Endo, 17 DHS",
     "High-Shoulder Mid-Range Laser Surgical", True),
    ("hbk-4sp", "Hunchback", "IS", "Both Pre-Clan & 2017 Meta", "2017 Comp T1 (Short Range)",
     "Symmetrical Tanky Brawler", "2x SRM6 + 5x IS ML", "STD 260 / XL 285, Endo, 15 DHS",
     "Structure-Tank Brawl Workhorse", True),
    ("cn9-a", "Centurion", "IS", "Pre-Clan 2013-2014 Classic", "Classic Zombie Shield Brawler",
     "Dead-Side AC/10 + SRM Zombie", "1x AC/10 + 2x IS ML + 3x SRM4 (or CN9-YLW AC/20 + 2x ML)", "STD 235 / XL 265, Endo, Left Shield",
     "Torso-Twist Damage Sponge & Pusher", True),
    ("bj-1x", "Blackjack", "IS", "2016-2017 Meta + Pre-Clan (BJ-3)", "2017 Comp T2 / IS T2",
     "High-Mount Laser Skirmisher", "6x IS ML + 2x IS MPL (or BJ-3 2x PPC + JJ)", "XL 295, Endo, Ferro, 15 DHS",
     "Cockpit-Level Ridge Peeker", True),
    ("enf-4r", "Enforcer", "IS", "2017 Meta", "2017 IS T1 (#1 IS Medium) / Comp T2",
     "IS Laser / Gauss-ML Trader", "2x IS LL + 3x IS ML (or 1x Gauss + 4x ML) + JJ", "XL 290, Endo, 15 DHS",
     "Clean Left-Side Shield Mid-Range Trader", True),
    ("bsw-x1", "Bushwacker", "IS", "2017 Meta (Jan 2017)", "2017 Comp T2 / Meta T2",
     "Narrow-Profile Dakka / Splat", "2x UAC/5 + 2x ML (or BSW-P1 6x SRM4/6)", "XL 300, Endo, 11 DHS",
     "Front-Profile Tank & Sustained DPS", True),

    # ==================== HEAVIES (18) ====================
    ("ntg-prime", "Night Gyr", "Clan", "2017 Meta", "2017 Meta T1 High / Comp T1",
     "Dual-Gauss + ERPPC Poptart", "2x cGauss + 1x cERPPC (or 3x cUAC/5 + cUAC/10) + JJ", "XL 300 (Omni), Endo, Ferro, JJ",
     "#1 2017 Heavy Jump-Sniper & Dakka", False),
    ("tbr-prime", "Timber Wolf", "Clan", "2014-2017 Meta", "2017 Meta T1 / Comp T1",
     "Clan Laser Vomit", "2x cLPL + 4-5x cERML", "XL 375 (Omni), Endo, Ferro, 19+ DHS",
     "87 kph Mid-Range Alpha Trader", False),
    ("tbr-s", "Timber Wolf", "Clan", "2014-2017 Meta", "2017 Meta T1 / Comp T1",
     "Gauss Vomit / Jump Poptart", "1x cGauss + 2x cLPL + 2x cERML (or 2x cERPPC + cGauss) + JJ", "XL 375 (Omni), Endo, Ferro, JJ",
     "Jump-Capable Gauss/PPC & Gauss-Vomit", False),
    ("hbr-prime", "Hellbringer", "Clan", "2015-2017 Meta", "2017 Clan T2 / Comp T2 (#1 Solo ECM Heavy)",
     "ECM Clan Laser Vomit", "2x cLPL + 4x cERML (or 1x cGauss + 4x cERML) + Clan ECM", "XL 325 (Omni), Endo, 19 DHS",
     "Team ECM Umbrella & High-Torso Poker", False),
    ("ebj-prime", "Ebon Jaguar", "Clan", "2015-2017 Meta", "2017 Clan T2 / Comp T2",
     "High-Mount Gauss / Laser Vomit", "1x cGauss + 2x cLPL + 3x cERML (or 2x cLPL + 6x cERML)", "XL 325 (Omni), Endo, Ferro, 19 DHS",
     "Low-Profile High-Pod Ridge Trader", False),
    ("smn-d", "Summoner", "Clan", "2014-2017 Meta", "2017 Meta T1 Low / Comp T1",
     "High-Torso ERPPC Poptart", "2x cERPPC + JJ (or SMN-M 5x cSRM6 Splat)", "XL 350 (Omni), Ferro, 5 JJ, 16 DHS",
     "Ultra-Agile Canyon Poptart Sniper", False),
    ("mdd-a", "Mad Dog", "Clan", "2015-2017 Meta", "2017 Comp T2 (Short Range)",
     "6x SRM6 SplatDog / LRM Support", "6x cSRM6 (or MDD-Prime 2x cLRM20 + 4x cERML)", "XL 300 (Omni), Ferro, 12 DHS",
     "6-Launcher Brawl Melter", False),
    ("whm-6r", "Warhammer", "IS", "2016-2017 Meta", "2017 Meta T1 Low / Comp T1 / IS T1",
     "Dual-Gauss or UAC5 + PPC", "2x IS Gauss + 4x IS ML (or 2x UAC/5 + 2x PPC)", "XL 300, Endo, 13 DHS",
     "#1 2017 Competitive IS Heavy", False),
    ("whm-6d", "Warhammer", "IS", "2016-2017 Meta", "2017 Meta T2 High / IS T1",
     "IS Heavy Laser Vomit", "3x IS LPL + 4x IS ML (or WHM-BW 4x AC/5 Dakka)", "XL 325-340, Endo, 19 DHS",
     "Clean Symmetrical IS Energy Trader", False),
    ("ghr-5p", "Grasshopper", "IS", "2016-2017 Meta", "2017 Comp T1 (Extreme) / IS T1",
     "Shoulder-Mount ERLL / LPL Poker", "5x IS ERLL (or GHR-5H 3x LPL + 4x ML) + JJ", "XL 325-340, Endo, JJ, 19 DHS",
     "Cockpit-High Canyon Ridge Sniper", False),
    ("bl-6b-knt", "Black Knight", "IS", "2016-2017 Meta", "2017 Meta T2 / Comp T2 / IS T1",
     "9-Energy Laser Vomit", "3x IS LPL + 5x IS ML", "XL 340, Endo, 20 DHS",
     "High-Alpha IS Mid-Range Hammer", False),
    ("mad-3r", "Marauder", "IS", "2016-2017 Meta", "2017 Comp T1 (Medium Range) / Meta T2",
     "Right-Torso Dakka + PPC", "2x UAC/5 (or 2x AC/5) + 2x PPC (or 4x ML)", "STD 280 / XL 300, Endo, 13 DHS",
     "Narrow-Torso Tanky Ballistic Poker", True),
    ("ctf-3d", "Cataphract", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T1 (#1 Pre-Clan Heavy)",
     "Classic IS Poptart / Dakka-Vomit", "2x PPC + 1x IS Gauss (or 2x UAC/5 + 2x LPL) + JJ", "XL 280-300, Endo, JJ, 14 DHS",
     "Classic Jump-Sniping Heavy", True),
    ("ctf-im", "Cataphract (Ilya Muromets)", "IS", "Pre-Clan 2013-2014 Classic", "Classic Triple-UAC5 Hero",
     "Triple-UAC/5 IS Dakka", "3x UAC/5 + 3x IS ML", "XL 280, Endo, 11 DHS",
     "Sustained Ballistic Suppression", True),
    ("jm6-dd", "JagerMech", "IS", "Both Pre-Clan & 2017 Meta", "2014 Comp T2 & 2017 Comp T2",
     "High-Arm Dakka / BoomJager", "3x UAC/5 (or JM6-S 2x AC/20 'BoomJager' / 4x AC/5)", "XL 255-280, Endo, Ferro",
     "Zero-Exposure Hull-Down Ridge Gunner", True),
    ("cplt-k2", "Catapult", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T3 / IS T2",
     "Gausspult / Dual-AC20", "2x IS Gauss (or 2x AC/20 + 2x ML / 2x PPC + 2x AC/5)", "XL 255 / STD 260, Endo",
     "Compact Direct-Fire Heavy", True),
    ("cplt-a1", "Catapult (SplatCat)", "IS", "Pre-Clan + 2017 Comp T2", "2017 Comp T2 (Short) & Classic SplatCat",
     "6x SRM6 SplatCat (or C1 LRM/ML)", "6x SRM6 + JJ (or CPLT-C1 2x LRM15 + 4x ML + JJ)", "XL 280-295, Endo, JJ",
     "77-Damage Close-Range Canyon Ambush", True),
    ("tdr-9se", "Thunderbolt", "IS", "2015-2017 Quirk Classic", "2017 Meta T2 Low / IS T2",
     "High-Left-Torso 3x LPL", "3x IS LPL + 2x IS ML + JJ (or TDR-5SS 7x MPL)", "XL 300, Endo, JJ, 17 DHS",
     "Left-Peek Jump Pulse Skirmisher", True),

    # ==================== ASSAULTS (16) ====================
    ("kdk-3", "Kodiak", "Clan", "2017 Meta", "2017 Meta T1 High (#1 Overall MWO Mech)",
     "Quad-UAC Apex Dakka", "2x cUAC/10 + 2x cUAC/5", "XL 400, Endo, 16 DHS",
     "High-Shoulder Face-Melting Sustained DPS", False),
    ("kdk-3-ppfld", "Kodiak (KDK-3 Sniper)", "Clan", "2017 Meta", "2017 Meta T1 High / Comp T1",
     "Dual-Gauss + Dual-ERPPC", "2x cGauss + 2x cERPPC", "XL 375-400, Endo, 16 DHS",
     "50-Point Pinpoint High-Mount Sniper", False),
    ("kdk-sb", "Kodiak (Spirit Bear)", "Clan", "2017 Meta", "2017 Comp T1 (Short) / Meta T2 High",
     "MASC 100t Brawl Bear", "1x cLB20-X (or cAC20) + 4x cSRM6 + MASC", "XL 375-400, Endo, MASC, 16 DHS",
     "Sprint-In 100-Ton Push Anchor", False),
    ("mad-iic-a", "Marauder IIC", "Clan", "2017 Meta", "2017 Meta T1 High / Comp T2",
     "PPFLD / Dakka / Laser Vomit", "2x cGauss + 2x cERPPC (or MAD-IIC 2x cLPL + 6x cERML)", "XL 340-375, Endo, Ferro, 20 DHS",
     "Tanky 85t Clan Frontline Trader", False),
    ("snv-br", "Supernova", "Clan", "2017 Meta (Mar 2017)", "2017 Meta T1 Low",
     "Brawler/PPFLD / SNV-1 Laser Boat", "2x cGauss + 2x cERPPC (SNV-BR) or 2x cERLL + 6x cERML (SNV-1)", "XL 325-350, JJ, 24+ DHS",
     "Massive-Cooling 90t Canyon Trader", False),
    ("dwf-prime", "Dire Wolf", "Clan", "2014-2017 Meta", "2017 Meta T2 High / Comp T2",
     "DakkaWhale / Gauss-Vomit", "5-6x cUAC/5 (or DWF-W 2x cGauss + 2x cLPL + 4x cERML)", "XL 300 (Omni), 18+ DHS",
     "Maximum Firepower Turret Assault", False),
    ("blr-1g", "BattleMaster", "IS", "2016-2017 Meta", "2017 Meta T1 Low / Comp T1 / IS T1",
     "High-Mount ERLL / LPL Vomit", "5-6x IS ERLL (or BLR-2C 5x IS LPL), High Torso Mounts", "XL 340-360, Endo, 20 DHS",
     "#1 IS Canyon Ridge-Cresting Assault", False),
    ("mal-mx90", "Mauler", "IS", "2016-2017 Meta", "2017 Comp T1 (Long) / IS T1",
     "5x-6x AC/5 IS Dakka Wall", "5x AC/5 (or 4x UAC/5)", "STD 300 / XL 325, Endo, 12 DHS",
     "Sustained Screen-Shake Ballistic Suppression", False),
    ("bnc-3m", "Banshee", "IS", "2015-2017 Meta", "2017 IS T1 / Comp T2",
     "WubBanshee LPL + ML Boat", "3x IS LPL + 5x IS ML", "XL 380-400, Endo, 22 DHS",
     "Fast 95t Mid-Range Pulse Juggernaut", True),
    ("bnc-3e", "Banshee", "IS", "Pre-Clan 2014 Classic", "2014 Comp T2 & 2017 IS T2",
     "Triple-AC/5 + Dual-PPC", "3x AC/5 + 2x PPC", "STD 300 / XL 325, Endo, 13 DHS",
     "Right-Side Dead-Side Dakka/PPFLD", True),
    ("stk-3f", "Stalker", "IS", "Both Pre-Clan & 2017 Meta", "2014 Comp T1 & 2017 Comp T2 (STK-4N/3H)",
     "Cockpit-High Large Laser Boat", "4-6x IS LL / ERLL (or 4x SRM6 + 6x ML Brawl)", "STD 300 / XL 310, 22+ DHS",
     "Minimal-Exposure Canyon Crest Poker", True),
    ("stk-m", "Stalker (Misery)", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T2 & 2017 IS T2",
     "AC/20 + Dual-PPC Dead-Side", "1x AC/20 (or IS Gauss) + 2x PPC (or 3x LPL)", "STD 300, Endo, 16 DHS",
     "Pinpoint Brawl/Mid Assault Anchor", True),
    ("vtr-ds", "Victor (Dragon Slayer)", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T1 (#1 Pre-Clan Assault)",
     "Classic Jump-Sniper Poptart", "2x PPC + 1x IS Gauss (or VTR-9S AC/20 + 3x SRM6) + JJ", "XL 330, Endo, JJ, 15 DHS",
     "Agile Right-Side Assault Jump-Sniper", True),
    ("hgn-733c", "Highlander", "IS", "Pre-Clan 2013-2014 Classic", "2014 Comp T2 (90t Poptart Twin)",
     "Heavyweight Jump Poptart / Brawl", "2x PPC + 1x AC/20 (or HGN-732B Gauss + 3x LPL) + JJ", "STD 300 / XL 325, Endo, JJ",
     "90-Ton Jump-Sniping & Brawl Anchor", True),
    ("as7-d-dc", "Atlas", "IS", "Both Pre-Clan & 2017 Meta", "2014 Comp T2 & 2017 Comp T1 (AS7-S)",
     "100t ECM Brawl Commander", "1x AC/20 + 3x SRM6 + 2x IS ML + IS ECM (AS7-S: 4x SRM6)", "STD 340-350, Endo, 14 DHS",
     "Lance Push Spearhead & ECM Shield", True),
    ("kgc-000", "King Crab (plus AWS-8Q note)", "IS", "2015-2017 Classic", "2017 Meta T2 Low / IS T2",
     "Dual-AC/20 / Quad-UAC/5", "2x AC/20 + 2x PPC (or 4x UAC/5 DakkaCrab)", "STD 300 / XL 325, Endo",
     "40-Point Pinpoint Ambush Assault", True),
]


def load_2017_client_catalog():
    """Read exact chassis/variant metadata from October 2017 GameData.pak and mechs/*.pak."""
    mechs_by_id = {}
    mechs_by_var = {}
    paks_present = set()

    if (MWO_2017_GAME / "GameData.pak").is_file():
        with ZipFile(MWO_2017_GAME / "GameData.pak") as zf:
            mxml = next(n for n in zf.namelist() if n.lower().endswith("mechs.xml"))
            root = ET.fromstring(zf.read(mxml))
            for elem in root.iter("Mech"):
                mid = elem.get("id")
                name = (elem.get("name") or "").lower()
                chassis = (elem.get("chassis") or "").lower()
                faction = elem.get("faction") or ""
                if mid and mid.isdigit():
                    rec = {"id": int(mid), "variant": name, "chassis": chassis, "faction": faction}
                    mechs_by_id[int(mid)] = rec
                    mechs_by_var[name] = rec

    mdf_by_var = {}
    mechs_dir = MWO_2017_GAME / "mechs"
    if mechs_dir.is_dir():
        for pak in mechs_dir.glob("*.pak"):
            paks_present.add(pak.stem.lower())
            with ZipFile(pak) as zf:
                for n in zf.namelist():
                    if n.lower().endswith(".mdf"):
                        var = Path(n).stem.lower()
                        try:
                            r = ET.fromstring(zf.read(n))
                            m = r.find("Mech")
                            if m is not None:
                                mdf_by_var[var] = {
                                    "pak": pak.name,
                                    "tons": int(m.get("MaxTons", 0)),
                                    "jj": int(m.get("MaxJumpJets", 0)),
                                    "min_eng": int(m.get("MinEngineRating", 0)),
                                    "max_eng": int(m.get("MaxEngineRating", 0)),
                                }
                        except Exception:
                            pass
    return mechs_by_id, mechs_by_var, mdf_by_var, paks_present


def load_switchyard_import_state():
    """Read-only scan of Switchyard's current chassis & weapon headers."""
    core_variants = {"tbr-prime", "vtr-ds", "stk-3f", "cn9-a", "cplt-c1", "tbt-5n", "lct-1e"}
    staged_variants = set()
    staged_chassis_prefixes = set()

    cat_file = ROOT / "Source/MechPrototype/RosterFactoryCatalog.inl"
    if cat_file.is_file():
        for m in re.finditer(r'ROSTER_FIT\(\w+,\s*"([^"]+)"', cat_file.read_text()):
            v = m.group(1).lower()
            staged_variants.add(v)
            fam = v[:7] if "-iic" in v else v.split("-")[0]
            staged_chassis_prefixes.add(fam)

    for v in core_variants:
        staged_chassis_prefixes.add(v.split("-")[0])

    # Weapons in LiveWeapons vs Catalogue
    live_weapons = set()
    defined_weapons = set()
    ml_file = ROOT / "Source/MechPrototype/MechLoadout.h"
    wd_file = ROOT / "Source/MechPrototype/WeaponDefinitions.h"
    if ml_file.is_file():
        m = re.search(r"LiveWeapons\s*=\s*\{\{(.*?)\}\};", ml_file.read_text(), flags=re.S)
        if m:
            live_weapons = set(re.findall(r"Find\((\w+)\.Id\)", m.group(1)))
            live_weapons |= {"ERLargeLaser", "ERMediumLaser", "MediumPulseLaser", "MachineGun", "LRM20"}
    if wd_file.is_file():
        m = re.search(r"Catalogue\s*=\s*\{\{(.*?)\}\};", wd_file.read_text(), flags=re.S)
        if m:
            defined_weapons = {w.strip() for w in m.group(1).replace("\n", "").split(",") if w.strip()}

    return core_variants, staged_variants, staged_chassis_prefixes, live_weapons, defined_weapons


def parse_sep_2014_archive():
    """Parse GMan129's archived 09-Sep-2014 Competitive Tier List."""
    out = []
    txt_file = SCRATCH_ARCHIVE / "comp_09_sep_2014.txt"
    if not txt_file.is_file():
        return out
    bracket = ""
    for line in txt_file.read_text().splitlines():
        if line.startswith(("Long Range", "Medium Range", "Short Range", "Lights")):
            bracket = line
        elif line.startswith("Tier ") and ":" in line:
            tier, rest = line.split(":", 1)
            for item in [x.strip() for x in rest.split("|") if x.strip()]:
                out.append({"bracket": bracket, "tier": tier.strip(), "mech": item})
        elif line.startswith("Change Notes"):
            break
    return out


def _col_letter(col_idx_1based: int) -> str:
    out = []
    n = col_idx_1based
    while n > 0:
        n, rem = divmod(n - 1, 26)
        out.append(chr(65 + rem))
    return "".join(reversed(out))


def write_xlsx(path: Path, sheets: list[tuple[str, list[str], list[list]]]):
    styles_xml = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <fonts count="3">
    <font><sz val="10"/><color rgb="FF1F2328"/><name val="Calibri"/></font>
    <font><b/><sz val="10.5"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font>
    <font><b/><sz val="10"/><color rgb="FF1F2328"/><name val="Calibri"/></font>
  </fonts>
  <fills count="8">
    <fill><patternFill patternType="none"/></fill>
    <fill><patternFill patternType="gray125"/></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FF1B365D"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFEAF4FF"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFEFF8EC"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFFFF6E5"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFFCECEB"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFF3EEFF"/></patternFill></fill>
  </fills>
  <borders count="2">
    <border><left/><right/><top/><bottom/><diagonal/></border>
    <border>
      <left style="thin"><color rgb="FFD0D7DE"/></left>
      <right style="thin"><color rgb="FFD0D7DE"/></right>
      <top style="thin"><color rgb="FFD0D7DE"/></top>
      <bottom style="thin"><color rgb="FFD0D7DE"/></bottom>
      <diagonal/>
    </border>
  </borders>
  <cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>
  <cellXfs count="8">
    <xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyBorder="1" applyAlignment="1"><alignment vertical="center"/></xf>
    <xf numFmtId="0" fontId="1" fillId="2" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center" wrapText="1"/></xf>
    <xf numFmtId="0" fontId="2" fillId="3" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="4" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="5" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="6" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="7" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
  </cellXfs>
</styleSheet>"""

    badge_style = {
        "Light": 2, "Medium": 3, "Heavy": 4, "Assault": 5,
        "Ready Now": 3, "Chassis Staged": 4, "Sibling Variant Staged": 4, "Needs Import from 2017 Pak": 6,
    }

    with ZipFile(path, "w", ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
  <Default Extension="xml" ContentType="application/xml"/>
  <Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>
  <Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>
""" + "".join(
            f'  <Override PartName="/xl/worksheets/sheet{i}.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>\n'
            for i in range(1, len(sheets) + 1)
        ) + "</Types>")

        zf.writestr("_rels/.rels", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
  <Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>
</Relationships>""")

        zf.writestr("xl/workbook.xml", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">
  <sheets>
""" + "".join(
            f'    <sheet name="{xml_escape(title[:31])}" sheetId="{i}" r:id="rId{i}"/>\n'
            for i, (title, _, _) in enumerate(sheets, 1)
        ) + "  </sheets>\n</workbook>")

        zf.writestr("xl/_rels/workbook.xml.rels", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Relationships xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/relationships">
""" + "".join(
            f'  <Relationship Id="rId{i}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet{i}.xml"/>\n'
            for i in range(1, len(sheets) + 1)
        ) + f'  <Relationship Id="rId{len(sheets)+1}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>\n</Relationships>')

        zf.writestr("xl/styles.xml", styles_xml)

        for s_i, (_, headers, rows) in enumerate(sheets, 1):
            widths = [max(len(str(h)) + 3, 10) for h in headers]
            for r in rows:
                for c_i, val in enumerate(r):
                    widths[c_i] = min(58, max(widths[c_i], len(str(val)) + 3))
            cols_xml = "".join(f'<col min="{c_i}" max="{c_i}" width="{w}" customWidth="1"/>' for c_i, w in enumerate(widths, 1))
            last_col = _col_letter(len(headers))
            last_row = len(rows) + 1

            r_xml = []
            h_cells = "".join(
                f'<c r="{_col_letter(c_i)}1" s="1" t="inlineStr"><is><t>{xml_escape(str(h))}</t></is></c>'
                for c_i, h in enumerate(headers, 1)
            )
            r_xml.append(f'<row r="1" ht="26" customHeight="1">{h_cells}</row>')

            for r_i, r in enumerate(rows, 2):
                cells = []
                for c_i, val in enumerate(r, 1):
                    ref = f"{_col_letter(c_i)}{r_i}"
                    if isinstance(val, int):
                        cells.append(f'<c r="{ref}" s="0"><v>{val}</v></c>')
                    else:
                        sval = str(val)
                        st = badge_style.get(sval, 0)
                        cells.append(f'<c r="{ref}" s="{st}" t="inlineStr"><is><t>{xml_escape(sval)}</t></is></c>')
                r_xml.append(f'<row r="{r_i}" ht="20" customHeight="1">{"".join(cells)}</row>')

            zf.writestr(f"xl/worksheets/sheet{s_i}.xml", f"""<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <sheetViews><sheetView workbookViewId="0"><pane ySplit="1" topLeftCell="A2" activePane="bottomLeft" state="frozen"/></sheetView></sheetViews>
  <cols>{cols_xml}</cols>
  <sheetData>{"".join(r_xml)}</sheetData>
  <autoFilter ref="A1:{last_col}{last_row}"/>
</worksheet>""")


def weapon_gap_notes(weapons_str: str) -> str:
    gaps = []
    checks = [
        ("cSPL", "Clan Small Pulse Laser"),
        ("IS SPL", "IS Small Pulse Laser"),
        ("cUAC/10", "Clan UAC/10 (in WeaponDefinitions, add to LiveWeapons)"),
        ("cUAC/5", "Clan UAC/5"),
        ("UAC/5", "IS UAC/5 (in WeaponDefinitions, add to LiveWeapons)"),
        ("cERPPC", "Clan ER PPC (in WeaponDefinitions, add to LiveWeapons)"),
        ("cSRM", "Clan SRM4 / SRM6"),
        ("cLB20", "Clan LB 20-X / AC20"),
        ("ECM", "ECM Suite"),
        ("MASC", "MASC"),
    ]
    for token, desc in checks:
        if token == "UAC/5" and "cUAC/5" in weapons_str:
            continue
        if token in weapons_str:
            gaps.append(desc)
    return ", ".join(gaps) if gaps else "All Weapons Playable Now"


def main():
    _, _, mdf_by_var, _ = load_2017_client_catalog()
    core_vars, staged_vars, staged_prefixes, live_weapons, defined_weapons = load_switchyard_import_state()

    parsed_2017 = json.loads((SCRATCH_ARCHIVE / "parsed_all_2017.json").read_text())
    sep_2014 = parse_sep_2014_archive()

    # Save permanent JSON archive into docs/data/
    data_dir = ROOT / "docs" / "data"
    data_dir.mkdir(parents=True, exist_ok=True)
    archive_out = data_dir / "metamechs_archived_lists_2014_2017.json"
    archive_out.write_text(json.dumps({
        "source": "Internet Archive Wayback Machine snapshots of GMan129 MetaMechs.com (Sep 2014 & Jan-Mar 2017)",
        "meta_tier_list_mar_2017": parsed_2017["meta"],
        "comp_tier_list_jan_2017": parsed_2017["comp"],
        "comp_tier_list_sep_2014": sep_2014,
        "is_variants_jan_2017": parsed_2017["is"],
        "clan_variants_jan_2017": parsed_2017["clan"],
    }, indent=2) + "\n")

    # Build Tab 1: Master 53-Build Curated Pool
    t1_headers = [
        "#", "Class", "Tons", "Faction", "Chassis", "Variant", "Era / Origin",
        "Historical MetaMechs Tier", "Archetype", "Canonical Weapons & Equipment",
        "Engine & Upgrades", "Tactical Role", "IS Balance Buff Candidate",
        "2017 Client .pak", "Switchyard Chassis Status", "Switchyard Weapon Status",
    ]
    t1_rows = []
    missing_chassis_summary = []

    for idx, entry in enumerate(CURATED_META_POOL, 1):
        (var_key, chassis_lbl, faction, era_tag, rank_note,
         archetype, weapons_str, eng_str, role, needs_buff) = entry

        lookup_var = "kdk-3" if var_key == "kdk-3-ppfld" else var_key
        mdf = mdf_by_var.get(lookup_var, {})
        tons = mdf.get("tons", 0)
        pak_name = mdf.get("pak", "Present in 2017/Game/mechs")
        wclass = "Light" if tons <= 35 else "Medium" if tons <= 55 else "Heavy" if tons <= 75 else "Assault"

        fam = lookup_var[:7] if "-iic" in lookup_var else lookup_var.split("-")[0]
        if lookup_var in core_vars:
            c_status = "Ready Now"
        elif lookup_var in staged_vars:
            c_status = "Chassis Staged"
        elif fam in staged_prefixes:
            c_status = "Sibling Variant Staged"
        else:
            c_status = "Needs Import from 2017 Pak"

        w_status = weapon_gap_notes(weapons_str)
        if c_status != "Ready Now" or w_status != "All Weapons Playable Now":
            missing_chassis_summary.append((lookup_var.upper(), chassis_lbl, wclass, faction, pak_name, c_status, w_status))

        t1_rows.append([
            idx, wclass, tons, faction, chassis_lbl, lookup_var.upper(), era_tag,
            rank_note, archetype, weapons_str, eng_str, role,
            "Yes (Pre-Quirk / Classic IS)" if needs_buff else ("Tune w/ IS Global Pass" if faction == "IS" else "Clan Baseline"),
            pak_name, c_status, w_status,
        ])

    # Build Tab 2: Import Readiness & Missing Weapons/Chassis Checklist
    t2_headers = ["Category", "Item / Variant", "Class / Faction", "2017 Source Archive", "Current Repo State", "Used By Meta Builds"]
    t2_rows = []
    weapon_checklist = [
        ("Clan ER PPC (ERPPC)", "Clan Energy", "GameData.pak ID 1217", "In WeaponDefinitions.h -> add to LiveWeapons", "KDK-3, MAD-IIC-A, NTG, TBR-S, SMN-D, HBK-IIC-A, NVA-A, SHC"),
        ("Clan UAC/10 (UltraAutoCannon10)", "Clan Ballistic", "GameData.pak ID 1206", "In WeaponDefinitions.h -> add to LiveWeapons", "KDK-3, HBK-IIC, NTG"),
        ("Clan UAC/5", "Clan Ballistic", "GameData.pak ID 1205", "Needs WeaponDefinitions + LiveWeapons", "KDK-3, DWF-Prime, NTG, HBK-IIC"),
        ("IS UAC/5 (ISUltraAC5)", "IS Ballistic", "GameData.pak ID 1025", "In WeaponDefinitions.h -> add to LiveWeapons", "WHM-6R, MAD-3R, CTF-3D, CTF-IM, JM6-DD, SHD-5M, BSW-X1, KGC-000"),
        ("Clan Small Pulse Laser", "Clan Energy", "GameData.pak ID 1214", "Needs WeaponDefinitions + LiveWeapons", "ACH-Prime, JR7-IIC-A, NVA-Prime"),
        ("IS Small Pulse Laser", "IS Energy", "GameData.pak ID 1012", "Needs WeaponDefinitions + LiveWeapons", "FS9-A, LCT-1E"),
        ("Clan SRM 6 & SRM 4", "Clan Missile", "GameData.pak IDs 1219/1220", "Needs WeaponDefinitions + LiveWeapons", "JR7-IIC, HMN-Prime, SCR, MDD-A, SMN-M, KDK-SB"),
        ("ECM Suite (IS & Clan)", "Equipment / Sensor", "GameData.pak Module", "Sensor countermeasure hook", "ACH, RVN-3L, SDR-5D, SHC, GRF-2N, HBR-Prime, AS7-D-DC"),
        ("MASC (Mk I-IV)", "Equipment / Drive", "GameData.pak Module", "Burst speed toggle hook", "SHC-Prime, KDK-SB Spirit Bear"),
    ]
    for w_name, w_cat, src, state, users in weapon_checklist:
        t2_rows.append(["Weapon / Equipment", w_name, w_cat, src, state, users])

    seen_missing_c = set()
    for var_u, ch_lbl, wcl, fac, pak, c_stat, _ in missing_chassis_summary:
        if c_stat == "Needs Import from 2017 Pak" and ch_lbl not in seen_missing_c:
            seen_missing_c.add(ch_lbl)
            t2_rows.append(["Chassis (Not Yet in Roster)", f"{ch_lbl} ({var_u})", f"{wcl} / {fac}", f"2017/Game/mechs/{pak}", c_stat, f"Meta {ch_lbl} builds"])

    # Build Tab 3: Verbatim March 2017 MetaMechs Meta Tier List (All 95)
    t3_headers = ["Rank #", "MetaMechs Tier (Mar 2017)", "Class", "Tons", "Faction", "Variant", "GMan129 Build Label", "MWO MechId", "Archived Smurfy URL"]
    t3_rows = []
    for i, x in enumerate(parsed_2017["meta"], 1):
        v = x["mech"].get("name", "").lower()
        mdf = mdf_by_var.get(v, {})
        tons = mdf.get("tons", 0)
        wcl = "Light" if tons <= 35 else "Medium" if tons <= 55 else "Heavy" if tons <= 75 else "Assault"
        t3_rows.append([
            i, x["tier"], wcl, tons, x["mech"].get("faction", ""), v.upper(),
            x["label"], x["mech_id"], x["url"],
        ])

    # Build Tab 4: Verbatim Jan 2017 MetaMechs Competitive Tier List (All 72)
    t4_headers = ["Range / Role Bracket", "Comp Tier (Jan 2017)", "Class", "Tons", "Faction", "Variant", "GMan129 Comp Entry", "Archived Smurfy URL"]
    t4_rows = []
    for x in parsed_2017["comp"]:
        v = x["mech"].get("name", "").lower()
        mdf = mdf_by_var.get(v, {})
        tons = mdf.get("tons", 0)
        wcl = "Light" if tons <= 35 else "Medium" if tons <= 55 else "Heavy" if tons <= 75 else "Assault"
        t4_rows.append([
            x["section"], x["tier"], wcl, tons, x["mech"].get("faction", ""),
            v.upper(), x["label"], x["url"],
        ])

    # Build Tab 5: Verbatim Sep 2014 Pre-Clan / Wave-1 Transition Comp Tier List
    t5_headers = ["Range / Role Bracket (Sep 2014)", "2014 Comp Tier", "Mech / Variant"]
    t5_rows = [[x["bracket"], x["tier"], x["mech"]] for x in sep_2014]

    xlsx_path = ROOT / "docs" / "mwo_meta_pool_2014_2017.xlsx"
    csv_path = ROOT / "docs" / "mwo_meta_pool_2014_2017.csv"

    write_xlsx(xlsx_path, [
        ("Master Meta Pool (62)", t1_headers, t1_rows),
        ("Import Checklist", t2_headers, t2_rows),
        ("2017 Meta Tier List (95)", t3_headers, t3_rows),
        ("2017 Comp Tier List (72)", t4_headers, t4_rows),
        ("2014 Pre-Clan Comp List", t5_headers, t5_rows),
    ])

    with csv_path.open("w", newline="", encoding="utf-8") as cf:
        writer = csv.writer(cf)
        writer.writerow(t1_headers)
        writer.writerows(t1_rows)

    cls_counts = Counter(r[1] for r in t1_rows)
    fac_counts = Counter(r[3] for r in t1_rows)
    stat_counts = Counter(r[14] for r in t1_rows)
    print(f"Wrote {xlsx_path} (5 tabs) and {csv_path}")
    print(f"Pool breakdown: total={len(t1_rows)} | by_class={dict(cls_counts)} | by_faction={dict(fac_counts)}")
    print(f"Chassis import status across 62 meta builds: {dict(stat_counts)}")


if __name__ == "__main__":
    main()
