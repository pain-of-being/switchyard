#!/usr/bin/env bash
# Stage 1 on one 32-vCPU pod: three seeds of the vector and token arms plus the E4 control, in parallel.
#   tools/mech-ai/run_stage1.sh OUT_DIR [UPDATES]
# Every process is capped at MAX_HOURS (default 4) so a stuck run cannot hold the pod.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root"
out="${1:?output directory}" updates="${2:-600}" hours="${MAX_HOURS:-4}"
mkdir -p "$out" Saved/Training
lib=Saved/Training/libmech_canyon_gym.so
[[ -f "$lib" ]] || c++ -std=c++17 -O3 -march=native -fPIC -shared -ISource/MechPrototype \
    tools/mech-ai/canyon_gym_c_api.cpp Source/MechPrototype/ChassisModel.cpp -o "$lib"
py="${PYTHON:-python3}"
common=(--library "$lib" --threads "${THREADS:-4}" --workers "${WORKERS:-1}" --updates "$updates" --eval-every 100 --eval-fixtures 16 --final-fixtures 100)
pids=()
for seed in 1 2 3; do
    for arm in vector token; do
        timeout "${hours}h" "$py" -u tools/mech-ai/canyon_stage1.py --arm "$arm" --seed "$seed" --out "$out/$arm-$seed" \
            "${common[@]}" > "$out/$arm-$seed.log" 2>&1 & pids+=($!)
    done
done
timeout "${hours}h" "$py" -u tools/mech-ai/canyon_stage1.py --arm control --init "${CONTROL:-docs/experiments/canyon-e4-control-20261129/run/control-best.bin}" \
    --out "$out/control" --library "$lib" --threads 1 --final-fixtures 100 > "$out/control.log" 2>&1 & pids+=($!)
status=0
for pid in "${pids[@]}"; do wait "$pid" || status=1; done
echo "stage1 finished status=$status" | tee "$out/DONE"
