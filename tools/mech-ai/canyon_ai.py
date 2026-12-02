#!/usr/bin/env python3
"""CLI helper to build & run Switchyard's October 2017 Canyon Network AI pipeline:
  1. `nav`    — Export Canyon Network 2017 height, Proxy.glb rock/bridge cover, and spawns
  2. `roster` — Build & inspect the curated historical builds via C ABI
  3. `train`  — Train or continue a shared Canyon pilot.
  4. `eval` and `compare` — Replay frozen policies and compare paired matches.
  5. `freeze` — Pin sources, map and binaries into a runtime directory; `train`/`eval` take `--runtime DIR`.
"""

import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
import csv
import ctypes
import hashlib
import json
import math
import os
import platform
import random
import shlex
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from xml.sax.saxutils import escape as xml_escape
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[2]
BUILD_DIR = ROOT / "Saved" / "CanyonAI2017" / "bin"


def compile_shared_gym() -> Path:
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    so_path = BUILD_DIR / "libmech_canyon_gym.so"
    cmd = [
        "g++", "-std=c++17", "-O3", "-fPIC", "-shared",
        "-Wall", "-Wextra", "-Werror", "-pedantic",
        f"-I{ROOT / 'Source/MechPrototype'}",
        str(ROOT / "tools/mech-ai/canyon_gym_c_api.cpp"),
        str(ROOT / "Source/MechPrototype/ChassisModel.cpp"),
        "-o", str(so_path),
    ]
    subprocess.run(cmd, check=True)
    return so_path


def catalog_gym(lib):
    # Roster inspection is usable before geometry is baked.
    lib.canyon_gym_create_with_geometry.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint64]
    lib.canyon_gym_create_with_geometry.restype = ctypes.c_void_p
    handle = lib.canyon_gym_create_with_geometry(None, None, 1)
    if not handle:
        raise RuntimeError("failed to open the Canyon roster")
    return handle


def cmd_roster():
    so_path = compile_shared_gym()
    lib = ctypes.CDLL(str(so_path))
    lib.canyon_gym_destroy.argtypes = [ctypes.c_void_p]
    lib.canyon_gym_roster_size.argtypes = [ctypes.c_void_p]
    lib.canyon_gym_roster_size.restype = ctypes.c_int
    lib.canyon_gym_build_name.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.canyon_gym_build_name.restype = ctypes.c_char_p
    lib.canyon_gym_build_role.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.canyon_gym_build_role.restype = ctypes.c_char_p
    lib.canyon_gym_build_tons.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.canyon_gym_build_tons.restype = ctypes.c_double
    lib.canyon_gym_build_score.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.canyon_gym_build_score.restype = ctypes.c_double

    h = catalog_gym(lib)
    try:
        n = lib.canyon_gym_roster_size(h)
        print(f"Curated Historical Canyon AI Roster ({n} Meta Builds — Pre-Clan 2014 + 2017 MetaMechs):")
        print(f"{'Slot':>4}  {'Build Name':<26} {'Role':<20} {'Tons':>6} {'Score':>8}")
        print("-" * 68)
        for i in range(n):
            name = lib.canyon_gym_build_name(h, i).decode()
            role = lib.canyon_gym_build_role(h, i).decode()
            tons = lib.canyon_gym_build_tons(h, i)
            score = lib.canyon_gym_build_score(h, i)
            print(f"{i+1:>4}  {name:<26} {role:<20} {tons:>6.1f} {score:>8.1f}")
    finally:
        lib.canyon_gym_destroy(h)


def _col_letter(col_idx_1based: int) -> str:
    out = []
    n = col_idx_1based
    while n > 0:
        n, rem = divmod(n - 1, 26)
        out.append(chr(65 + rem))
    return "".join(reversed(out))


def write_styled_xlsx(path: Path, sheets: list[tuple[str, list[str], list[list]]]):
    """Write a clean multi-sheet native Excel .xlsx workbook using Python stdlib only."""
    styles_xml = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <numFmts count="2">
    <numFmt numFmtId="164" formatCode="0.0"/>
    <numFmt numFmtId="165" formatCode="0.00"/>
  </numFmts>
  <fonts count="3">
    <font><sz val="10"/><color rgb="FF1F2328"/><name val="Calibri"/></font>
    <font><b/><sz val="10.5"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font>
    <font><b/><sz val="10"/><color rgb="FF1F2328"/><name val="Calibri"/></font>
  </fonts>
  <fills count="7">
    <fill><patternFill patternType="none"/></fill>
    <fill><patternFill patternType="gray125"/></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FF1F3A5F"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFEAF4FF"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFEFF8EC"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFFFF6E5"/></patternFill></fill>
    <fill><patternFill patternType="solid"><fgColor rgb="FFFCECEB"/></patternFill></fill>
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
  <cellXfs count="10">
    <xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyBorder="1" applyAlignment="1"><alignment vertical="center"/></xf>
    <xf numFmtId="0" fontId="1" fillId="2" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center" wrapText="1"/></xf>
    <xf numFmtId="164" fontId="0" fillId="0" borderId="1" xfId="0" applyNumberFormat="1" applyBorder="1" applyAlignment="1"><alignment vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="3" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="4" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="5" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="0" fontId="2" fillId="6" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>
    <xf numFmtId="165" fontId="0" fillId="0" borderId="1" xfId="0" applyNumberFormat="1" applyBorder="1" applyAlignment="1"><alignment vertical="center"/></xf>
  </cellXfs>
</styleSheet>"""

    class_style = {"Light": 3, "Medium": 4, "Heavy": 5, "Assault": 6}

    with ZipFile(path, "w", ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>
  <Default Extension="xml" ContentType="application/xml"/>
  <Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>
  <Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>
""" + "".join(
            f'  <Override PartName="/xl/worksheets/sheet{idx}.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>\n'
            for idx in range(1, len(sheets) + 1)
        ) + "</Types>")

        zf.writestr("_rels/.rels", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
  <Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>
</Relationships>""")

        zf.writestr("xl/workbook.xml", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">
  <sheets>
""" + "".join(
            f'    <sheet name="{xml_escape(title)}" sheetId="{idx}" r:id="rId{idx}"/>\n'
            for idx, (title, _, _) in enumerate(sheets, 1)
        ) + "  </sheets>\n</workbook>")

        zf.writestr("xl/_rels/workbook.xml.rels", """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
""" + "".join(
            f'  <Relationship Id="rId{idx}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet{idx}.xml"/>\n'
            for idx in range(1, len(sheets) + 1)
        ) + f'  <Relationship Id="rId{len(sheets)+1}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>\n</Relationships>')

        zf.writestr("xl/styles.xml", styles_xml)

        for s_idx, (_, headers, rows) in enumerate(sheets, 1):
            col_widths = [max(len(str(h)) + 3, 10) for h in headers]
            for r in rows:
                for c_i, val in enumerate(r):
                    col_widths[c_i] = min(56, max(col_widths[c_i], len(str(val)) + 3))

            cols_xml = "".join(
                f'<col min="{c_i}" max="{c_i}" width="{w}" customWidth="1"/>'
                for c_i, w in enumerate(col_widths, 1)
            )
            last_col = _col_letter(len(headers))
            last_row = len(rows) + 1

            row_xml = []
            # Header row
            h_cells = "".join(
                f'<c r="{_col_letter(c_i)}1" s="1" t="inlineStr"><is><t>{xml_escape(str(h))}</t></is></c>'
                for c_i, h in enumerate(headers, 1)
            )
            row_xml.append(f'<row r="1" ht="26" customHeight="1">{h_cells}</row>')

            # Data rows
            for r_i, r in enumerate(rows, 2):
                cells = []
                for c_i, val in enumerate(r, 1):
                    ref = f"{_col_letter(c_i)}{r_i}"
                    if isinstance(val, bool):
                        sval = "Yes" if val else "No"
                        cells.append(f'<c r="{ref}" s="0" t="inlineStr"><is><t>{sval}</t></is></c>')
                    elif isinstance(val, int):
                        cells.append(f'<c r="{ref}" s="0"><v>{val}</v></c>')
                    elif isinstance(val, float):
                        st = 7 if abs(val * 10 - round(val * 10)) > 1e-3 else 2
                        cells.append(f'<c r="{ref}" s="{st}"><v>{val}</v></c>')
                    else:
                        sval = str(val)
                        st = class_style.get(sval, 0)
                        cells.append(f'<c r="{ref}" s="{st}" t="inlineStr"><is><t>{xml_escape(sval)}</t></is></c>')
                row_xml.append(f'<row r="{r_i}" ht="20" customHeight="1">{"".join(cells)}</row>')

            sheet_xml = f"""<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
  <sheetViews>
    <sheetView workbookViewId="0">
      <pane ySplit="1" topLeftCell="A2" activePane="bottomLeft" state="frozen"/>
    </sheetView>
  </sheetViews>
  <cols>{cols_xml}</cols>
  <sheetData>{"".join(row_xml)}</sheetData>
  <autoFilter ref="A1:{last_col}{last_row}"/>
</worksheet>"""
            zf.writestr(f"xl/worksheets/sheet{s_idx}.xml", sheet_xml)


def cmd_spreadsheet():
    so_path = compile_shared_gym()
    lib = ctypes.CDLL(str(so_path))
    lib.canyon_gym_destroy.argtypes = [ctypes.c_void_p]
    lib.canyon_gym_export_roster_json.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.canyon_gym_export_roster_json.restype = ctypes.c_int

    json_path = BUILD_DIR / "roster_2017.json"
    h = catalog_gym(lib)
    try:
        if not lib.canyon_gym_export_roster_json(h, str(json_path).encode()):
            raise RuntimeError("Failed to export roster JSON from C++")
    finally:
        lib.canyon_gym_destroy(h)

    data = json.loads(json_path.read_text())["builds"]

    prefix_chassis = {
        "LCT": "Locust", "COM": "Commando", "ACH": "Arctic Cheetah", "SDR": "Spider",
        "UM": "UrbanMech", "JR7-IIC": "Jenner IIC", "JR7": "Jenner", "FS9": "Firestarter",
        "RVN": "Raven", "WLF": "Wolfhound", "CDA": "Cicada", "IFR": "Ice Ferret",
        "SHC": "Shadow Cat", "BJ": "Blackjack", "HBK-IIC": "Hunchback IIC", "HBK": "Hunchback",
        "NVA": "Nova", "CN9": "Centurion", "ENF": "Enforcer", "TBT": "Trebuchet",
        "SCR": "Stormcrow", "SHD": "Shadow Hawk", "GRF": "Griffin", "BSW": "Bushwacker",
        "MDD": "Mad Dog", "RFL": "Rifleman", "JM6": "JagerMech", "CPLT": "Catapult", "TDR": "Thunderbolt",
        "HBR": "Hellbringer", "EBJ": "Ebon Jaguar", "CTF": "Cataphract", "WHM": "Warhammer",
        "GHR": "Grasshopper", "BL": "Black Knight", "MAD-IIC": "Marauder IIC", "MAD": "Marauder",
        "TBR": "Timber Wolf", "VTR": "Victor", "AWS": "Awesome", "STK": "Stalker",
        "BLR": "BattleMaster", "WHK": "Warhawk", "HGN": "Highlander", "MAL": "Mauler", "SNV": "Supernova",
        "MCII": "Mad Cat Mk II", "BNC": "Banshee", "EXE": "Executioner", "KDK": "Kodiak",
        "AS7": "Atlas", "KGC": "King Crab",
        "DWF": "Dire Wolf", "NTG": "Night Gyr", "LBK": "Linebacker", "SMN": "Summoner", "HMN": "Huntsman",
        "GAR": "Gargoyle", "VPR": "Viper", "ADR": "Adder", "KFX": "Kit Fox", "MLX": "Mist Lynx",
        "PNT": "Panther", "PXH": "Phoenix Hawk", "VND": "Vindicator", "KTO": "Kintaro", "WVR": "Wolverine",
        "CRB": "Crab", "DRG": "Dragon", "QKD": "Quickdraw", "ARC": "Archer", "ON1": "Orion",
        "ZEU": "Zeus", "CYC": "Cyclops", "PIR": "Piranha",
    }

    def chassis_for_variant(var: str) -> str:
        u = var.upper()
        for p in ("JR7-IIC", "HBK-IIC", "MAD-IIC"):
            if u.startswith(p):
                return prefix_chassis[p]
        pref = u.split("-")[0]
        if pref not in prefix_chassis:
            raise ValueError(f"No chassis name is listed for variant {var}; add its prefix to prefix_chassis.")
        return prefix_chassis[pref]

    with (ROOT / "docs/canyon-meta-sources.csv").open(newline="", encoding="utf-8") as f:
        sources = {row["build"]: row for row in csv.DictReader(f)}
    if set(sources) != {b["name"] for b in data} or len(sources) != len(data):
        raise ValueError("The historical roster and source ledger name different builds.")

    # Sheet 1: assembled equipment and its period source
    s1_headers = [
        "#", "Class", "Chassis", "Variant", "Faction", "Era", "Build Name", "Historical Archetype",
        "Tactical Role", "Position Style", "Tons Used", "Max Tons", "Engine", "Top Speed (kph)", "Jump Jets",
        "Structure", "Armor Type", "Heat Sinks", "Heat Cap", "Cooling (/s)",
        "Weapons Summary", "Hardpoint Locations", "Weapon Groups", "Ammo Summary",
        "Alpha Dmg", "Sustained DPS", "Opt Range (m)", "High Mounts", "Shield Side",
        "Total Armor", "Front Armor %", "Fitness Score", "Source", "Evidence", "Adaptations",
    ]
    s1_rows = []
    for b in data:
        w_counts = Counter(m["weapon"] for m in b["mounts"])
        weapons_summary = ", ".join(f"{cnt}x {w}" for w, cnt in w_counts.items())

        by_sec = defaultdict(list)
        by_grp = defaultdict(list)
        for m in b["mounts"]:
            by_sec[m["section"]].append(m["weapon"])
            by_grp[m["group"]].append(m["weapon"])

        sec_order = ("HD", "CT", "LT", "RT", "LA", "RA", "LL", "RL")
        hp_summary = " | ".join(
            f"{sec}: {', '.join(f'{c}x {w}' if c > 1 else w for w, c in Counter(by_sec[sec]).items())}"
            for sec in sec_order if sec in by_sec
        )
        grp_summary = " | ".join(
            f"G{g}: {', '.join(f'{c}x {w}' if c > 1 else w for w, c in Counter(by_grp[g]).items())}"
            for g in sorted(by_grp)
        )
        ammo_summary = (
            ", ".join(f"{a['type']}: {a['tons']:.1f}t ({a['rounds']} rds)" for a in b["ammo"])
            if b["ammo"] else "Energy Only"
        )

        s1_rows.append([
            b["recipe_number"],
            b["weight_class"],
            chassis_for_variant(b["variant"]),
            b["variant"],
            b["faction"],
            b.get("era", "2017 Meta"),
            b["name"],
            b["archetype"],
            b["role"],
            b["position_style"],
            b["tons_used"],
            b["max_tons"],
            f"{b['engine_type']} {b['engine_rating']}" + (" (Fixed)" if b.get("fixed_engine") else ""),
            b["top_speed_kph"],
            f"{b.get('jump_jet_count', 0)} JJ" if b["jump_jets"] else "No",
            "Endo-Steel" if b["endo_steel"] else "Standard",
            b["armor_type"],
            f"{b['sink_count']} {'DHS' if b['double_sinks'] else 'SHS'}",
            b["heat_capacity"],
            b["cooling_per_sec"],
            weapons_summary,
            hp_summary,
            grp_summary,
            ammo_summary,
            b["alpha_damage"],
            b["sustained_dps"],
            int(b["optimal_range_m"]),
            "Yes" if b["high_mounts"] else "No",
            b["shield_side"],
            b["total_armor"],
            b["front_armor_pct"],
            b["score_2017"], sources[b["name"]]["source_url"],
            sources[b["name"]]["evidence_scope"], sources[b["name"]]["notes"],
        ])

    # Sheet 2: Section-by-Section Armor & Structure Breakdown
    s2_headers = [
        "#", "Class", "Chassis", "Variant", "Build Name", "Total Armor", "Front %",
        "HD Armor", "CT Front", "CT Rear", "LT Front", "LT Rear", "RT Front", "RT Rear",
        "LA Armor", "RA Armor", "LL Armor", "RL Armor",
        "CT Struct", "ST Struct", "Arm Struct", "Leg Struct",
    ]
    s2_rows = []
    for b in data:
        s = b["sections"]
        s2_rows.append([
            b["recipe_number"], b["weight_class"], chassis_for_variant(b["variant"]), b["variant"], b["name"],
            b["total_armor"], b["front_armor_pct"],
            s["HD"]["front"],
            s["CT"]["front"], s["CT"]["rear"],
            s["LT"]["front"], s["LT"]["rear"],
            s["RT"]["front"], s["RT"]["rear"],
            s["LA"]["front"], s["RA"]["front"],
            s["LL"]["front"], s["RL"]["front"],
            int(s["CT"]["structure"]), int(s["LT"]["structure"]),
            int(s["LA"]["structure"]), int(s["LL"]["structure"]),
        ])

    # Sheet 3: Whitelisted 2017 Chassis Specs & Non-2017 Exclusion Rules
    s3_headers = [
        "Chassis", "Variant", "Class", "Faction", "Max Tons", "Engine Range",
        "Torso Yaw Limit (deg)", "Torso Yaw Slew (deg/s)", "Arm Yaw Limit (deg)", "Arm Slew (deg/s)",
        "Jump Jets Capable", "Builds in Pool", "Build Names", "Notes / Excluded Counterparts",
    ]
    seen_variants = {}
    builds_by_variant = defaultdict(list)
    for b in data:
        v = b["variant"]
        builds_by_variant[v].append(b["name"])
        if v not in seen_variants:
            seen_variants[v] = (b, 1)
        else:
            seen_variants[v] = (seen_variants[v][0], seen_variants[v][1] + 1)

    notes_by_var = {
        "LCT-1E": "Authentic Oct 2017 Light; excludes post-2017 Piranha (Jan 2018), Flea, Fire Moth, Incubus",
        "CN9-A": "Classic IS left-arm shield zombie brawler; excludes post-2017 Dervish, Hatchetman, Vulcan, Hellspawn",
        "TBT-5N": "Fast 50t IS skirmisher & mobile LRM/SRM support",
        "CPLT-C1": "Iconic 65t 4-JJ high-ear support/brawler; excludes post-2017 Crusader, Roughneck Platinum duplicates",
        "TBR-PRIME": "75t Clan OmniMech w/ 26 authentic 2017 OmniPod layouts (Laser Vomit & Gauss Vomit)",
        "VTR-DS": "80t Dragon Slayer Hero jump-sniper & right-side dakka; excludes meme Charger CGR-1A1",
        "STK-3F": "85t cockpit-high energy ridge poker & SRM brawler; excludes post-2017 Sunder, Bull Shark, Corsair, Marauder II, Stone Rhino, Legend (-LGD) skins",
    }
    s3_rows = []
    for v, (b, cnt) in seen_variants.items():
        s3_rows.append([
            chassis_for_variant(v), v, b["weight_class"], b["faction"], b["max_tons"],
            f"{b['min_engine']}-{b['max_engine']}" if not b.get("fixed_engine") else f"{b['engine_rating']} (Fixed)",
            b["torso_yaw_limit_deg"], b["torso_yaw_rate_dps"],
            b["arm_yaw_limit_deg"], b["arm_slew_rate_dps"],
            "Yes" if b["jump_jets"] else "No",
            cnt,
            "; ".join(builds_by_variant[v]),
            notes_by_var.get(v, b.get("era", "2017 Meta")),
        ])

    docs_dir = ROOT / "docs"
    docs_dir.mkdir(parents=True, exist_ok=True)
    xlsx_path = docs_dir / "canyon_ai_2017_build_pool.xlsx"
    csv_path = docs_dir / "canyon_ai_2017_build_pool.csv"

    sheets = [
        ("2017 Meta Builds", s1_headers, s1_rows),
        ("Armor & Structure", s2_headers, s2_rows),
        ("Chassis & Exclusions", s3_headers, s3_rows),
    ]
    # Period builds proposed for the roster, test-fitted with the same fitter (docs/canyon-roster-candidates.csv, when present).
    candidates_path = docs_dir / "canyon-roster-candidates.csv"
    if candidates_path.is_file():
        with candidates_path.open(newline="", encoding="utf-8") as f:
            candidate_rows = list(csv.reader(f))
        sheets.append(("Candidate Additions", candidate_rows[0], candidate_rows[1:]))
    # AI-pilot performance recommendations, test-fitted with the same fitter (docs/canyon-ai-recommendations.csv, when present).
    recs_path = docs_dir / "canyon-ai-recommendations.csv"
    if recs_path.is_file():
        with recs_path.open(newline="", encoding="utf-8") as f:
            rec_rows = list(csv.reader(f))
        sheets.append(("AI Pilot Recommendations", rec_rows[0], rec_rows[1:]))
    write_styled_xlsx(xlsx_path, sheets)

    with csv_path.open("w", newline="", encoding="utf-8") as cf:
        writer = csv.writer(cf)
        writer.writerow(s1_headers)
        writer.writerows(s1_rows)

    print(f"Wrote {xlsx_path} ({len(sheets)} tabs, {len(s1_rows)} builds) and {csv_path}")


LEGACY_RUNTIME_STEMS = ("train_canyon_mappo", "eval_canyon")
NATIVE_STEMS = (*LEGACY_RUNTIME_STEMS, "teacher_arena", "train_canyon_focal")
GAME_AI = ROOT / "Content" / "CanyonAI"
NATIVE_DEFAULT_GEOMETRY = GAME_AI / "canyon_geometry.bin"
NATIVE_DEFAULT_MAP = GAME_AI / "canyon_tactical_map.bin"
GAME_PILOT_FILES = ("pilot.bin", "pilot-hybrid.bin", "Specialists/cheetah-spl.bin",
                    "Specialists/dragon-slayer.bin", "Specialists/timber-gauss.bin")
NATIVE_COMPILER = ["g++", "-std=c++17", "-ISource/MechPrototype"]
NATIVE_FLAGS = ["-O3", "-march=native", "-pthread", "-Wall", "-Wextra", "-Werror", "-pedantic"]


def native_sources(stem):
    return [f"tools/mech-ai/{stem}.cpp", "Source/MechPrototype/ChassisModel.cpp"]


def native_dependencies(stem, root=ROOT):
    """Headless dependencies of a native tool, as paths relative to `root`. UI and art changes can land during a long
    run, so the compiler (not a directory glob) decides what the tool actually reads."""
    output = subprocess.check_output([*NATIVE_COMPILER, "-MM", "-MT", "target", *native_sources(stem)],
                                     cwd=root, text=True)
    rules = output.replace(chr(92) + "\n", " ").splitlines()
    names = set()
    for rule in rules:
        for name in shlex.split(rule.split(":", 1)[1]):
            name = os.path.normpath(name)
            if os.path.isabs(name) or name.startswith(".."):
                raise RuntimeError(f"{stem} depends on {name}, which is outside the checkout")
            names.add(Path(name).as_posix())
    return sorted(names)


def native_compile_command(stem, output, prefix=""):
    """The one compile recipe, used for the cached build and for frozen runtimes (prefix = 'src/')."""
    compiler = [NATIVE_COMPILER[0], NATIVE_COMPILER[1], f"-I{prefix}Source/MechPrototype"]
    return [*compiler, *NATIVE_FLAGS, *(prefix + s for s in native_sources(stem)), "-o", str(output)]


def native_executable(stem):
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    exe = BUILD_DIR / stem
    manifest = BUILD_DIR / f"{stem}.dependencies.json"
    # Several training arms can start on the same host at once. Recheck the cache under a per-target lock.
    with (BUILD_DIR / f"{stem}.lock").open("a") as lock:
        if os.name == "posix":
            import fcntl
            fcntl.flock(lock, fcntl.LOCK_EX)
        if exe.exists() and manifest.exists():
            deps = [Path(__file__), *(ROOT / name for name in json.loads(manifest.read_text()))]
            built_at = exe.stat().st_mtime_ns
            if all(dep.is_file() and dep.stat().st_mtime_ns <= built_at for dep in deps):
                return exe
        names = native_dependencies(stem)
        with tempfile.TemporaryDirectory(dir=BUILD_DIR) as tmp:
            built = Path(tmp) / stem
            subprocess.run(native_compile_command(stem, built), cwd=ROOT, check=True)
            deps_file = Path(tmp) / "dependencies.json"
            deps_file.write_text(json.dumps(names))
            built.replace(exe)
            deps_file.replace(manifest)
    return exe


# ---- Frozen runtimes: a pinned copy of the sources, map and binaries that a long experiment can keep using ---------
RUNTIME_VERSION = 3


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def runtime_identity(sources, map_hash, executables, geometry_hash=None, pilots=None):
    contents = [sorted(sources.items()), map_hash, sorted(executables.items())]
    if geometry_hash is not None:
        contents.append(geometry_hash)
    if pilots is not None:
        contents.append(sorted(pilots.items()))
    return sha256_bytes(json.dumps(contents).encode())


def snapshot_checkout(tmp, map_source, geometry_source, attempts=30):
    """Capture coherent game inputs and headless dependencies before starting long-running work."""
    for _ in range(attempts):
        names = {"docs/canyon-meta-sources.csv"}
        for stem in NATIVE_STEMS:
            names.update(native_dependencies(stem))
            names.update(native_sources(stem))
        shutil.rmtree(tmp / "src", ignore_errors=True)
        sources = {}
        for name in sorted(names):
            data = (ROOT / name).read_bytes()
            target = tmp / "src" / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            sources[name] = sha256_bytes(data)
        map_data = map_source.read_bytes()
        (tmp / "canyon_tactical_map.bin").write_bytes(map_data)
        map_hash = sha256_bytes(map_data)
        geometry_file = tmp / "canyon_geometry.bin"
        shutil.copyfile(geometry_source, geometry_file)
        geometry_hash = sha256_file(geometry_file)
        pilots = {}
        for name in GAME_PILOT_FILES:
            source = GAME_AI / name
            target = tmp / "pilots" / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
            pilots[name] = sha256_file(target)
        # A dependency set only changes when a file's contents change, so hashing the live files again is enough.
        if (all(sha256_file(ROOT / n) == h for n, h in sources.items()) and sha256_file(map_source) == map_hash
                and sha256_file(geometry_source) == geometry_hash
                and all(sha256_file(GAME_AI / name) == digest for name, digest in pilots.items())):
            return sources, map_hash, geometry_hash, pilots
        time.sleep(0.5)
    raise RuntimeError(f"the checkout kept changing; no coherent snapshot after {attempts} attempts")


def cmd_freeze(args):
    dest = args.output.absolute()
    if dest.exists() or dest.is_symlink():
        raise SystemExit(f"error: {dest} already exists; choose a new directory (existing runtimes are never overwritten)")
    map_source = (args.map or NATIVE_DEFAULT_MAP).resolve(strict=True)
    geometry_source = (args.geometry or NATIVE_DEFAULT_GEOMETRY).resolve(strict=True)
    dest.parent.mkdir(parents=True, exist_ok=True)

    tmp = Path(tempfile.mkdtemp(prefix=f".{dest.name}.freeze-", dir=dest.parent))
    try:
        # The checkout may be edited while this runs. Take a copy, re-check the checkout straight away, and retry
        # until the copy is coherent. After that the build uses only the copy, so later edits cannot affect it.
        sources, map_hash, geometry_hash, pilots = snapshot_checkout(tmp, map_source, geometry_source)

        # Every dependency the compiler finds in the frozen tree must be in the snapshot, and each tool must build there.
        (tmp / "bin").mkdir()
        def compile_frozen(stem):
            frozen = native_dependencies(stem, root=tmp / "src")
            if not set(frozen) <= set(sources):
                raise RuntimeError(f"frozen tree is incomplete for {stem}: {sorted(set(frozen) - set(sources))}")
            subprocess.run(native_compile_command(stem, tmp / "bin" / stem, prefix="src/"), cwd=tmp, check=True)
            return stem, sha256_file(tmp / "bin" / stem)

        with ThreadPoolExecutor(max_workers=2) as workers:
            executables = dict(workers.map(compile_frozen, NATIVE_STEMS))

        # The snapshot itself must be untouched by the build.
        for name, digest in sources.items():
            if sha256_file(tmp / "src" / name) != digest:
                raise RuntimeError(f"snapshot of {name} was modified during the build")

        compiler = subprocess.run([NATIVE_COMPILER[0], "--version"], capture_output=True, text=True).stdout.splitlines()
        manifest = {
            "version": RUNTIME_VERSION,
            "runtime_id": runtime_identity(sources, map_hash, executables, geometry_hash, pilots),
            "created_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
            "compiler": compiler[0] if compiler else "",
            "compile": {"compiler": NATIVE_COMPILER, "flags": NATIVE_FLAGS, "include": "src/Source/MechPrototype"},
            "host": {"machine": platform.machine(), "system": platform.system(), "release": platform.release()},
            "sources": sources,
            "map": {"file": "canyon_tactical_map.bin", "sha256": map_hash, "source": str(map_source)},
            "geometry": {"file": "canyon_geometry.bin", "sha256": geometry_hash, "source": str(geometry_source)},
            "pilots": pilots,
            "executables": executables,
        }
        (tmp / "runtime.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
        umask = os.umask(0)
        os.umask(umask)
        os.chmod(tmp, 0o777 & ~umask)
        try:
            os.rename(tmp, dest)  # atomic; fails rather than replacing a destination that appeared meanwhile
        except OSError as error:
            raise SystemExit(f"error: could not publish {dest}: {error}")
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise
    print(f"frozen runtime {manifest['runtime_id'][:12]} -> {dest}")
    return dest


def load_runtime(path):
    """Validates a frozen runtime end to end (manifest, file set, every hash) and returns its parts. Called at each
    use, so a runtime that was edited, partially copied or mixed with another cannot be run silently."""
    root = Path(path).resolve()
    try:
        manifest = json.loads((root / "runtime.json").read_text())
    except (OSError, ValueError) as error:
        raise SystemExit(f"error: {root} is not a frozen runtime: {error}")
    problems = []
    version = manifest.get("version")
    if version not in (1, 2, RUNTIME_VERSION):
        problems.append(f"unsupported manifest version {manifest.get('version')!r}")
    sources, executables = manifest.get("sources", {}), manifest.get("executables", {})
    map_info = manifest.get("map", {})
    expected = set(NATIVE_STEMS if version == RUNTIME_VERSION else LEGACY_RUNTIME_STEMS)
    if set(executables) != expected:
        problems.append(f"executables are {sorted(executables)}, expected {sorted(expected)}")
    present = {p.relative_to(root / "src").as_posix() for p in (root / "src").rglob("*") if p.is_file()} \
        if (root / "src").is_dir() else set()
    if present != set(sources):
        problems.append(f"source file set differs: extra {sorted(present - set(sources))[:3]}, missing {sorted(set(sources) - present)[:3]}")
    for name, digest in sources.items():
        file = root / "src" / name
        if file.is_file() and sha256_file(file) != digest:
            problems.append(f"source {name} was modified")
    map_file = root / str(map_info.get("file", "canyon_tactical_map.bin"))
    if not map_file.is_file() or sha256_file(map_file) != map_info.get("sha256"):
        problems.append("map is missing or modified")
    geometry_file, geometry_hash = None, None
    if version in (2, RUNTIME_VERSION):
        info = manifest.get("geometry", {})
        geometry_file = root / "canyon_geometry.bin"
        geometry_hash = info.get("sha256")
        if info.get("file") != geometry_file.name or not geometry_file.is_file() or sha256_file(geometry_file) != geometry_hash:
            problems.append("geometry is missing or modified")
    pilots = manifest.get("pilots", {}) if version == RUNTIME_VERSION else None
    if pilots is not None:
        if set(pilots) != set(GAME_PILOT_FILES):
            problems.append("published pilot file set differs")
        for name in GAME_PILOT_FILES:
            file = root / "pilots" / name
            if not file.is_file() or sha256_file(file) != pilots.get(name):
                problems.append(f"published pilot {name} is missing or modified")
    for stem, digest in executables.items():
        exe = root / "bin" / stem
        if not exe.is_file() or sha256_file(exe) != digest:
            problems.append(f"executable {stem} is missing or modified")
        elif not os.access(exe, os.X_OK):
            problems.append(f"executable {stem} is not executable")
    if not problems and runtime_identity(sources, map_info.get("sha256"), executables, geometry_hash, pilots) != manifest.get("runtime_id"):
        problems.append("runtime_id does not match its contents (mixed runtime?)")
    if problems:
        raise SystemExit(f"error: runtime {root} failed validation:\n  " + "\n  ".join(problems))
    print(f"runtime {manifest['runtime_id'][:12]} ({root})", file=sys.stderr)
    return {"root": root, "map": map_file, "geometry": geometry_file, "train": root / "bin" / "train_canyon_mappo",
            "eval": root / "bin" / "eval_canyon", "id": manifest["runtime_id"],
            "arena": root / "bin" / "teacher_arena" if pilots is not None else None,
            "focal": root / "bin" / "train_canyon_focal" if pilots is not None else None,
            "pilots": root / "pilots" if pilots is not None else None}


def game_pilot(runtime, name="pilot.bin"):
    pilot_dir = runtime["pilots"] if runtime else GAME_AI
    if pilot_dir is None:
        raise ValueError("this archived runtime has no pinned pilot weights; specify a checkpoint path")
    return (pilot_dir / name).resolve(strict=True)


def game_tool(stem, key, runtime):
    if runtime and runtime[key] is None:
        raise ValueError(f"this archived runtime has no {stem}; create a new freeze from the intended checkout")
    return runtime[key] if runtime else native_executable(stem)


def arena_pilot(runtime, name):
    if name == "current":
        return f"net={game_pilot(runtime)}:-bMotorJink"
    if name == "hybrid":
        return f"netm={game_pilot(runtime, 'pilot-hybrid.bin')}:-bMotorJink,LaneRadiusCm=500"
    return name


def cmd_arena(args):
    runtime = load_runtime(args.runtime) if args.runtime else None
    executable = game_tool("teacher_arena", "arena", runtime)
    map_path = runtime["map"] if runtime else NATIVE_DEFAULT_MAP
    geometry = runtime["geometry"] if runtime else NATIVE_DEFAULT_GEOMETRY
    a, b = arena_pilot(runtime, args.a), arena_pilot(runtime, args.b)
    if args.commander_a:
        a += f"|commander={args.commander_a}"
    if args.commander_b:
        b += f"|commander={args.commander_b}"
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        raise ValueError("choose a new match CSV")
    command = [executable, map_path, geometry, args.sizes, str(args.fixtures), str(args.seed), str(args.threads),
               a, b, "--behavior", f"--csv={output}"]
    if args.seconds:
        command.append(f"--seconds={args.seconds}")
    if args.mixed_starts:
        command.append("--starts=mixed")
    if args.record_dir:
        command.extend((f"--record-dir={args.record_dir.resolve()}", f"--record-count={args.record_count}"))
    subprocess.run(command, cwd=ROOT, check=True)


def cmd_focal(args):
    runtime = load_runtime(args.runtime) if args.runtime else None
    executable = game_tool("train_canyon_focal", "focal", runtime)
    map_path = runtime["map"] if runtime else NATIVE_DEFAULT_MAP
    geometry = runtime["geometry"] if runtime else NATIVE_DEFAULT_GEOMETRY
    initial = game_pilot(runtime) if args.init == "current" else Path(args.init).resolve(strict=True)
    output = args.output_dir.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    command = [executable, map_path, geometry, initial, output, args.fit]
    command.extend(str(n) for n in (args.iters, args.games, args.threads, args.validation, args.test, args.seconds))
    subprocess.run(command, cwd=ROOT, check=True)


def cmd_train(extra_args, runtime=None):
    rt = load_runtime(runtime) if runtime else None
    extra_args = [f"--init={game_pilot(rt)}" if arg == "--init=current" else arg for arg in extra_args]
    if runtime is None:
        subprocess.run([native_executable("train_canyon_mappo"), *extra_args], cwd=ROOT, check=True)
        return
    if any(arg.split("=", 1)[0] in ("--map", "--geometry") for arg in extra_args):
        raise SystemExit("error: the frozen runtime supplies the map and geometry")
    inputs = [f"--map={rt['map']}"]
    if rt["geometry"]:
        inputs.append(f"--geometry={rt['geometry']}")
    subprocess.run([rt["train"], *extra_args, *inputs], cwd=ROOT, check=True)


def positive_int(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("expected a positive integer")
    return number


PROVENANCE_COLUMNS = ("runtime_id", "map_sha256", "geometry_sha256")


def cmd_eval(args):
    if not 0 <= args.seed < 2**64:
        raise ValueError("seed must fit an unsigned 64-bit integer")
    runtime = load_runtime(args.runtime) if args.runtime else None
    policy = args.policy
    if policy != "teacher":
        policy = str(game_pilot(runtime) if policy == "current" else Path(policy).resolve(strict=True))
    substitute = bool(args.substitute)
    suite = args.suite or ("substitution" if substitute else "focus")
    if substitute != (suite == "substitution"):
        raise ValueError("--substitute INCUMBENT CHALLENGER selects the substitution suite")
    if substitute and (policy == "teacher" or args.comms or args.legacy_gunnery):
        raise ValueError("substitution requires an explicit checkpoint and symmetric controller assists")
    if runtime and args.geometry:
        raise ValueError("the frozen runtime supplies the geometry")
    geometry = runtime["geometry"] if runtime else (args.geometry or NATIVE_DEFAULT_GEOMETRY).resolve(strict=True)
    geometry_args = [geometry] if geometry else []
    geometry_hash = sha256_file(geometry) if geometry else "generic"
    exe = runtime["eval"] if runtime else native_executable("eval_canyon")
    if (args.comms or substitute) and not geometry:
        raise ValueError("team communication and substitution evaluations need a geometry-enabled runtime")
    comms_args = [args.comms] if args.comms else []
    gunner_args = ["--legacy-gunnery"] if args.legacy_gunnery else []
    dest = args.output.resolve()
    if policy != "teacher" and Path(policy) == dest:
        raise ValueError("choose a CSV output path distinct from the input policy")
    map_path = (args.map or (runtime["map"] if runtime else NATIVE_DEFAULT_MAP)).resolve(strict=True)
    if dest == geometry:
        raise ValueError("choose a CSV output path distinct from the geometry")
    if dest == map_path:
        raise ValueError("choose a CSV output path distinct from the input map")
    dest.parent.mkdir(parents=True, exist_ok=True)
    map_hash = sha256_file(map_path)
    runtime_id = runtime["id"] if runtime else ""
    fit_args = ["--substitute", *args.substitute] if substitute else []
    run_columns = ["checkpoint_sha256", "evaluator_sha256"] if substitute else []
    run_metadata = [sha256_file(policy), sha256_file(exe)] if substitute else []
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        raw, new = Path(tmp) / "native.csv", Path(tmp) / "matches.csv"
        with raw.open("w") as out:
            subprocess.run([exe, policy, map_path, str(args.seeds), str(args.seed),
                            str(args.threads), suite, *geometry_args, *comms_args, *gunner_args, *fit_args], cwd=ROOT, stdout=out, check=True)
        with raw.open(newline="") as source, new.open("w", newline="") as out:
            rows = csv.reader(source)
            writer = csv.writer(out, lineterminator="\n")
            columns = next(rows)
            has_gunner_mode = "precision_direct_damage" in columns
            mode_columns = ["gunnery_mode"] if has_gunner_mode else []
            mode = ["legacy" if args.legacy_gunnery else "precision"] if has_gunner_mode else []
            writer.writerow([*columns, *mode_columns, *PROVENANCE_COLUMNS, *run_columns])
            for row in rows:
                writer.writerow([*row, *mode, runtime_id, map_hash, geometry_hash, *run_metadata])
        new.replace(dest)
    with dest.open(newline="") as data:
        counts = defaultdict(Counter)
        deltas = defaultdict(lambda: defaultdict(int))
        for row in csv.DictReader(data):
            counts[row["fit"], row["team_size"]][row["result"]] += 1
            if substitute:
                # Two map sides per build. Count wins; a draw contributes zero.
                sign = 1 if row["fit"] == "challenger" else -1
                deltas[row["team_size"]][row["seed_index"]] += sign * (row["result"] == "win")
    for (fit, size), c in sorted(counts.items()):
        print(f"{fit:8} {size}v{size}  {c['win']}W {c['loss']}L {c['draw']}D")
    if substitute:
        for size, groups in sorted(deltas.items(), key=lambda item: int(item[0])):
            values = [wins / 2 for wins in groups.values()]
            delta = sum(values) / len(values)
            # A paired fixture delta lies in [-1,1]. This bound stays conservative
            # even when every observed lineup has the same result in a small smoke run.
            radius = math.sqrt(2 * math.log(40) / len(values))
            lo, hi = max(-1, delta - radius), min(1, delta + radius)
            print(f"{size}v{size} challenger minus incumbent team wins {100*delta:+.1f} pp "
                  f"({len(values)} lineup fixtures), 95% paired Hoeffding interval "
                  f"[{100*lo:+.1f}, {100*hi:+.1f}] pp")
    print(dest)


def cmd_compare(args):
    fields = ("parent", "fit", "change", "ally", "opponent", "opponent_ally", "team_size",
              "start", "seed_index", "seed", "side")
    def read(path):
        rows = {}
        provenance = {column: set() for column in PROVENANCE_COLUMNS}
        with path.open(newline="") as data:
            for row in csv.DictReader(data):
                key = tuple(row[f] for f in fields) + (row.get("policy_team", ""), row.get("opponent_team", ""))
                if key in rows:
                    raise ValueError(f"duplicate match in {path}: {key}")
                rows[key] = row
                for column, values in provenance.items():
                    if row.get(column):
                        values.add(row[column])
                    elif column == "geometry_sha256":
                        values.add("generic")  # Legacy CSVs predate donor collision.
        for column, values in provenance.items():
            if len(values) > 1:
                raise ValueError(f"{path} contains multiple values for {column}")
        return rows, provenance

    base, left = read(args.baseline)
    candidate, right = read(args.candidate)
    for column in PROVENANCE_COLUMNS:
        if left[column] and right[column] and left[column] != right[column]:
            raise ValueError(f"the evaluations used different {column}")
    if not base or base.keys() != candidate.keys():
        raise ValueError("comparisons require the same nonempty set of paired cases")
    scores = {"win": 1.0, "draw": 0.5, "loss": 0.0}
    groups = defaultdict(list)
    for key, row in base.items():
        groups[row["fit"], row[args.by]].append(
            (row["seed_index"], scores[row["result"]], scores[candidate[key]["result"]]))
    for (fit, label), rows in sorted(groups.items()):
        n = len(rows)
        a = sum(r[1] for r in rows) / n
        b = sum(r[2] for r in rows) / n
        # Keep all lances, sides and starts from one seed together when estimating uncertainty.
        clusters = defaultdict(list)
        for seed, x, y in rows:
            clusters[seed].append(y - x)
        deltas = [sum(values) / len(values) for values in clusters.values()]
        ci = ""
        if len(deltas) > 1:
            rng = random.Random(2017)
            samples = sorted(sum(rng.choices(deltas, k=len(deltas))) / len(deltas) for _ in range(2000))
            ci = f"  paired seed-bootstrap 95% [{100*samples[49]:+.1f}, {100*samples[1949]:+.1f}]"
        suffix = "" if args.by == "fit" else f" {label}"
        print(f"{fit}{suffix}  n={n}  score {100*a:.1f}% -> {100*b:.1f}%  delta {100*(b-a):+.1f} pp{ci}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("nav", help="Export October 2017 Canyon Network tactical map")
    sub.add_parser("geometry", add_help=False, help="Bake labeled chassis hits and weapon stations from the game exports")
    sub.add_parser("roster", help="Inspect curated 2017 Canyon builds")
    sub.add_parser("spreadsheet", help="Export Excel (.xlsx) and .csv spreadsheets of all 2017 AI builds")
    train = sub.add_parser("train", add_help=False, allow_abbrev=False, help="Compile & run C++17 BC + MAPPO trainer",
                           epilog="Options other than --runtime are passed to the trainer; --help is forwarded to it too.")
    train.add_argument("--runtime", type=Path, help="frozen runtime directory (see freeze); other options go to the trainer")
    jumps = sub.add_parser("train-jumps", help="Train the shared pilot's jet control on selective Canyon ridge shots")
    jumps.add_argument("--init", required=True, type=Path, help="existing native shared-pilot checkpoint")
    jumps.add_argument("--output-dir", required=True, type=Path, help="new candidate directory")
    jumps.add_argument("--runtime", type=Path, help="freeze to pin the current roster, geometry and jump evaluator")
    jumps.add_argument("--seed", type=positive_int, default=7398351)
    jumps.add_argument("--iters", type=positive_int, default=6)
    jumps.add_argument("--population", type=positive_int, default=10)
    jumps.add_argument("--train-seeds", type=positive_int, default=3)
    jumps.add_argument("--val-seeds", type=positive_int, default=6)
    jumps.add_argument("--threads", type=positive_int, default=min(16, os.cpu_count() or 1))
    freeze = sub.add_parser("freeze", help="Snapshot sources, map and binaries into a new pinned runtime directory")
    freeze.add_argument("--output", type=Path, required=True, help="new directory (must not exist)")
    freeze.add_argument("--geometry", type=Path, help="chassis geometry bake to pin (default Content/CanyonAI/canyon_geometry.bin)")
    freeze.add_argument("--map", type=Path, help="map to pin (default Content/CanyonAI/canyon_tactical_map.bin)")

    arena = sub.add_parser("arena", help="Run the current game inputs in paired team matches")
    arena.add_argument("--runtime", type=Path)
    arena.add_argument("--output", type=Path, required=True)
    arena.add_argument("--sizes", default="8,12")
    arena.add_argument("--fixtures", type=positive_int, default=16)
    arena.add_argument("--seed", type=positive_int, default=4712003)
    arena.add_argument("--threads", type=positive_int, default=min(16, os.cpu_count() or 1))
    arena.add_argument("--seconds", type=positive_int)
    arena.add_argument("--mixed-starts", action="store_true", help="include close starts and other survey modes")
    arena.add_argument("--a", default="current", help="current, hybrid, v1, v2 or an arena controller spec")
    arena.add_argument("--b", default="current", help="current, hybrid, v1, v2 or an arena controller spec")
    arena.add_argument("--commander-a", help="rally, off or explicit commander parameters")
    arena.add_argument("--commander-b", help="rally, off or explicit commander parameters")
    arena.add_argument("--record-dir", type=Path)
    arena.add_argument("--record-count", type=positive_int, default=1)

    focal = sub.add_parser("train-fit", help="Fine-tune one named build while the other pilots keep their checkpoint")
    focal.add_argument("--runtime", type=Path)
    focal.add_argument("--init", default="current")
    focal.add_argument("--output-dir", type=Path, required=True)
    focal.add_argument("--fit", required=True)
    focal.add_argument("--iters", type=positive_int, default=8)
    focal.add_argument("--games", type=positive_int, default=32)
    focal.add_argument("--validation", type=positive_int, default=40)
    focal.add_argument("--test", type=positive_int, default=80)
    focal.add_argument("--seconds", type=positive_int, default=240)
    focal.add_argument("--threads", type=positive_int, default=min(16, os.cpu_count() or 1))

    evaluation = sub.add_parser("eval", help="Replay a saved policy or the teacher on fixed Canyon cases")
    evaluation.add_argument("--policy", default="current", help="current, teacher or a saved weights file")
    evaluation.add_argument("--output", type=Path, required=True, help="per-match CSV")
    evaluation.add_argument("--suite", choices=("focus", "roster", "fundamentals", "jumps", "teams", "teams-drop", "substitution"))
    evaluation.add_argument("--substitute", nargs=2, metavar=("INCUMBENT", "CHALLENGER"),
                            help="Replace one same-class seat in matched 8v8 and 12v12 lineups. Both teams fly --policy with a 600 s limit.")
    evaluation.add_argument("--legacy-gunnery", action="store_true", help="use the previous gunner on the evaluated team for a paired comparison")
    evaluation.add_argument("--comms", choices=("off", "r-only", "callouts"),
                            help="set the evaluated team's channel and record time using each type of allied contact")
    evaluation.add_argument("--geometry", type=Path, help="chassis geometry bake (default from runtime or Content/CanyonAI)")
    evaluation.add_argument("--map", type=Path, default=None, help="map (default from runtime or Content/CanyonAI)")
    evaluation.add_argument("--runtime", type=Path, help="frozen runtime directory to evaluate with")
    evaluation.add_argument("--seed", type=int, default=4712003)
    evaluation.add_argument("--seeds", type=positive_int, default=12)
    evaluation.add_argument("--threads", type=positive_int, default=min(16, os.cpu_count() or 1))
    compare = sub.add_parser("compare", help="Compare two evaluations on identical matches")
    compare.add_argument("baseline", type=Path)
    compare.add_argument("candidate", type=Path)
    compare.add_argument("--by", choices=("fit", "parent", "start", "team_size"), default="fit")

    args, extra = ap.parse_known_args()
    if extra and args.command not in ("train", "geometry"):
        ap.error(f"unexpected arguments: {' '.join(extra)}")
    if args.command == "nav":
        subprocess.run([sys.executable, str(ROOT / "tools/mech-ai/export_canyon_nav.py")], check=True)
    elif args.command == "geometry":
        subprocess.run([sys.executable, str(ROOT / "tools/mech-ai/bake_canyon_geometry.py"), *extra], cwd=ROOT, check=True)
    elif args.command == "roster":
        cmd_roster()
    elif args.command == "spreadsheet":
        cmd_spreadsheet()
    elif args.command == "train":
        if any(arg in ("-h", "--help") for arg in extra):
            print(train.format_help())
            # The native trainer owns the full training option list.
            exe = load_runtime(args.runtime)["train"] if args.runtime else native_executable("train_canyon_mappo")
            subprocess.run([exe, "--help"], cwd=ROOT, check=False)
            return
        cmd_train(extra, args.runtime)
    elif args.command == "train-jumps":
        import canyon_jump_training
        rt = load_runtime(args.runtime) if args.runtime else None
        canyon_jump_training.run(args, rt["eval"] if rt else native_executable("eval_canyon"),
                                 rt["map"] if rt else NATIVE_DEFAULT_MAP,
                                 rt["geometry"] if rt else NATIVE_DEFAULT_GEOMETRY, rt["id"] if rt else None)
    elif args.command == "freeze":
        cmd_freeze(args)
    elif args.command == "arena":
        cmd_arena(args)
    elif args.command == "train-fit":
        cmd_focal(args)
    elif args.command == "eval":
        cmd_eval(args)
    elif args.command == "compare":
        cmd_compare(args)


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        raise SystemExit(f"error: {error}") from None
