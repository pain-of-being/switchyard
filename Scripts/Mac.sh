#!/usr/bin/env bash
# Mac counterpart of Scripts/Linux.sh: portable tests, editor build and a -game launch on Metal.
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
        : "${UE_ROOT:=/Users/Shared/Epic Games/UE_$(cut -d. -f1,2 .ue-version)}"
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
        if head -c 40 Content/Switchyard/Maps/SiltbreakCanyon.umap | grep -q 'git-lfs'; then
            echo "Content is still Git LFS pointer files. Run: git lfs install && git lfs pull" >&2
            exit 1
        fi
        "$UE_ROOT/Engine/Build/BatchFiles/Mac/Build.sh" MechPrototypeEditor Mac Development \
            "-Project=$project_dir/MechPrototype.uproject" -WaitMutex -NoUBA
        if [[ "$1" == play ]]; then
            # The October 2017 Canyon Network is imported locally (README.md) and is not in the repository.
            # Without it, open the in-repo Redwater Canyon map instead of the project's default map.
            map="/Game/LocalPlaytests/CanyonNetwork2017"
            if [[ ! -f "$project_dir/Content/LocalPlaytests/CanyonNetwork2017.umap" ]]; then
                map="/Game/Switchyard/Maps/SiltbreakCanyon?Deploy"
            fi
            exec "$UE_ROOT/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" \
                "$project_dir/MechPrototype.uproject" "$map" -game
        fi
        ;;
    *) echo "Usage: $0 {test|build|play}" >&2; exit 2 ;;
esac
