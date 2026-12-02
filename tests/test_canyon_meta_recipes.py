"""Compare assembled game/trainer parents with the equipment in the provenance ledger."""
import csv
import json
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def identifier(value):
    if not re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*", value):
        raise ValueError(f"Invalid equipment identifier {value!r}")
    return value


def test_canyon_meta_recipes():
    with (ROOT / "docs/canyon-meta-sources.csv").open(newline="") as ledger:
        rows = list(csv.DictReader(ledger))
    names = [r["build"] for r in rows]
    assert names and len(set(names)) == len(names), "missing or duplicate ledger build"
    checks = []
    for row in rows:
        assert row["source_url"] and row["evidence_scope"], row["build"]
        weapons = []
        for entry in row["recipe_weapons"].split(" + "):
            count, name = entry.split("x ")
            weapons.extend([f"Armory::{identifier(name)}.Id"] * int(count))
        ammo = []
        if row["recipe_ammo_tons"] != "0":
            for entry in row["recipe_ammo_tons"].split(" + "):
                tons, name = entry.split("t ")
                ammo.append(f"{{Armory::EAmmo::{identifier(name)}, {float(tons)}}}")
        checks.append(f'check({json.dumps(row["build"])}, Armory::{identifier(row["chassis"])}Stock, '
                      f'{int(row["recipe_engine"])}, {int(row["recipe_jump_jets"])}, '
                      f'{{{", ".join(weapons)}}}, {{{", ".join(ammo)}}});')

    program = r"""
#include "CanyonRoster2017.h"
#include <iostream>
#include <map>
#include <set>
int main() {
    const auto& roster = CanyonAI2017::GetCurated2017Roster();
    std::set<std::string> seen;
    auto check = [&](const char* name, const Armory::FLoadout& donor, int engine, int jets,
                     std::multiset<std::string> weapons, std::map<Armory::EAmmo, double> ammo) {
        auto build = std::find_if(roster.begin(), roster.end(), [&](const auto& b) { return Armory::SameId(b.Name, name); });
        if (build == roster.end()) throw std::runtime_error(std::string("Missing roster build: ") + name);
        const auto& f = build->Loadout;
        std::multiset<std::string> installed;
        for (int i = 0; i < Armory::SocketCount; ++i) if (const auto* w = f.WeaponAt(i)) installed.insert(w->Id);
        std::map<Armory::EAmmo, double> bins;
        for (auto kind : Armory::AmmoTypes)
            for (auto region : MechChassis::AllRegions)
                if (int n = f.AmmoBins(region, kind)) bins[kind] += n * f.BinTons(kind);
        if (!f.SameChassis(donor) || f.GetEngine().Rating != engine || f.JumpJetCount() != jets ||
            weapons != installed || ammo != bins || !f.IsDeployable())
            throw std::runtime_error(std::string("Equipment differs from ledger: ") + name);
        seen.insert(name);
    };
"""
    program += "\n".join(checks) + '\nreturn seen.size() == roster.size() ? 0 : 1;\n}\n'
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "check.cpp"
        exe = Path(directory) / "check"
        source.write_text(program)
        subprocess.run(["g++", "-std=c++17", "-O1", "-ISource/MechPrototype", source,
                        "Source/MechPrototype/ChassisModel.cpp", "-o", exe], cwd=ROOT, check=True)
        subprocess.run([exe], cwd=ROOT, check=True)
    print(f"Matched all {len(rows)} live parents to the provenance ledger.")


if __name__ == "__main__":
    test_canyon_meta_recipes()
