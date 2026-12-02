#!/usr/bin/env bash
# Stage 2 on one pod: every (memory, seed) pair given, in parallel, on the vector or token base.
#   BASE=vector SEEDS="1 2 3" MEMORIES="none gru attn" tools/mech-ai/run_stage2.sh OUT_DIR [UPDATES]
# Each process is capped at MAX_HOURS (default 6).
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root"
out="${1:?output directory}" updates="${2:-600}" hours="${MAX_HOURS:-6}"
mkdir -p "$out" Saved/Training
lib=Saved/Training/libmech_canyon_gym.so
[[ -f "$lib" ]] || c++ -std=c++17 -O3 -march=native -fPIC -shared -ISource/MechPrototype \
    tools/mech-ai/canyon_gym_c_api.cpp Source/MechPrototype/ChassisModel.cpp -o "$lib"
py="${PYTHON:-python3}"
pids=()
for seed in ${SEEDS:-1 2 3}; do
    for memory in ${MEMORIES:-none gru attn}; do
        name="${BASE:-vector}-$memory-$seed"
        timeout "${hours}h" "$py" -u tools/mech-ai/canyon_stage2.py --library "$lib" --base "${BASE:-vector}" --memory "$memory" \
            --seed "$seed" --out "$out/$name" --threads "${THREADS:-2}" --workers "${WORKERS:-2}" --updates "$updates" \
            --eval-every 100 --eval-fixtures 16 --final-fixtures 100 > "$out/$name.log" 2>&1 & pids+=($!)
    done
done
status=0
for pid in "${pids[@]}"; do wait "$pid" || status=1; done
echo "stage2 finished status=$status" | tee "$out/DONE"
