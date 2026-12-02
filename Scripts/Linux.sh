#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$project_dir"

case "${1:-test}" in
    test)
        out="$(mktemp -d)"
        trap 'rm -rf -- "$out"' EXIT
        for suite in chassis_model weapon_group weapon_definition mech_loadout bot_brain large_pulse; do
            "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
                -ISource/MechPrototype "tests/${suite}_tests.cpp" Source/MechPrototype/ChassisModel.cpp \
                -o "$out/$suite-tests"
            "$out/$suite-tests"
        done
        ;;
    build|play)
        : "${UE_ROOT:?Set UE_ROOT to the Unreal Engine installation directory}"
        python3 - "$UE_ROOT/Engine/Build/Build.version" .ue-version <<'PY'
import json
import pathlib
import sys

version = json.loads(pathlib.Path(sys.argv[1]).read_text())
installed = ".".join(str(version[key]) for key in ("MajorVersion", "MinorVersion", "PatchVersion"))
required = pathlib.Path(sys.argv[2]).read_text().strip()
if installed != required:
    sys.exit(f"Project requires Unreal {required}, found {installed}")
PY
        if [[ "$1" == play && ! -f "$project_dir/Content/LocalPlaytests/CanyonNetwork2017.umap" ]]; then
            echo "Import the October 2017 Canyon Network before launching. See README.md." >&2
            exit 1
        fi
        "$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh" MechPrototypeEditor Linux Development \
            "-Project=$project_dir/MechPrototype.uproject" -WaitMutex
        if [[ "$1" == play ]]; then
            exec "$UE_ROOT/Engine/Binaries/Linux/UnrealEditor" "$project_dir/MechPrototype.uproject" -game
        fi
        ;;
    *) echo "Usage: $0 {test|build|play}" >&2; exit 2 ;;
esac
