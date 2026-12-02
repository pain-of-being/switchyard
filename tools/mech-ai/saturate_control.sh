#!/usr/bin/env bash
# E4 control retrain to saturation: keep training the current feed-forward pilot in blocks, score every block's
# candidate on fixed held-out arena fixtures against the v2 teacher, and stop once the score stops improving.
#
#   tools/mech-ai/saturate_control.sh [OUT_DIR]   (run from any directory; paths are relative to the repository)
# Environment (defaults in brackets):
#   THREADS [nproc]  BLOCK_ITERS [6]  EPISODES [64]  PATIENCE [3]  MAX_BLOCKS [40]  MAX_HOURS [12]
#   EVAL_FIXTURES [50]  FINAL_FIXTURES [200]  EVAL_SEED [7300001]  TRAIN_SEED [20171019]  VAL_PAIRS [16]
# A block counts as an improvement only if it beats the best score by at least one standard error.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$root"
out="${1:-$root/Saved/Training/saturation}"
mkdir -p "$out"
THREADS="${THREADS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}"
BLOCK_ITERS="${BLOCK_ITERS:-6}" EPISODES="${EPISODES:-64}" PATIENCE="${PATIENCE:-3}"
MAX_BLOCKS="${MAX_BLOCKS:-40}" MAX_HOURS="${MAX_HOURS:-12}"
EVAL_FIXTURES="${EVAL_FIXTURES:-50}" FINAL_FIXTURES="${FINAL_FIXTURES:-200}"
EVAL_SEED="${EVAL_SEED:-7300001}" TRAIN_SEED="${TRAIN_SEED:-20171019}" VAL_PAIRS="${VAL_PAIRS:-16}"
MAP=Content/CanyonAI/canyon_tactical_map.bin GEO=Content/CanyonAI/canyon_geometry.bin
log="$out/saturation.jsonl"

if [[ ! -x Saved/Training/bin/train_canyon_mappo || ! -x Saved/Training/bin/teacher_arena ]]; then
    mkdir -p Saved/Training/bin
    arch=-march=native; [[ "$(uname)" == Darwin ]] && arch=
    c++ -std=c++17 -O3 $arch -pthread -ISource/MechPrototype tools/mech-ai/train_canyon_mappo.cpp \
        Source/MechPrototype/ChassisModel.cpp -o Saved/Training/bin/train_canyon_mappo
    c++ -std=c++17 -O3 $arch -pthread -ISource/MechPrototype -Itools/mech-ai tools/mech-ai/teacher_arena.cpp \
        Source/MechPrototype/ChassisModel.cpp -o Saved/Training/bin/teacher_arena
fi

# score WEIGHTS FIXTURES TAG -> prints "score se"; keeps the arena summary beside the run.
score() {
    Saved/Training/bin/teacher_arena "$MAP" "$GEO" 8,12 "$2" "$EVAL_SEED" "$THREADS" "net=$1" v2 --quiet \
        --csv="$out/$3.csv" > "$out/$3.txt" 2>&1
    awk '/^ALL/ {print $4, $6}' "$out/$3.txt"
}

start=$(date +%s)
read -r best best_se < <(score Content/CanyonAI/pilot.bin "$EVAL_FIXTURES" block0-shipped)
best_path=Content/CanyonAI/pilot.bin
echo "{\"block\":0,\"weights\":\"shipped\",\"score\":$best,\"se\":$best_se}" | tee -a "$log"
prev="$best_path" stale=0

for ((b = 1; b <= MAX_BLOCKS; ++b)); do
    dir="$out/block$b"
    Saved/Training/bin/train_canyon_mappo --output-dir="$dir" --init="$prev" --bc-episodes=0 --iters="$BLOCK_ITERS" \
        --episodes-per-iter="$EPISODES" --team-size=mixed --threads="$THREADS" --seed=$((TRAIN_SEED + b)) \
        --eval-every=2 --val-pairs="$VAL_PAIRS" --test-pairs="$VAL_PAIRS" --geometry="$GEO" > "$dir.log" 2>&1
    cand="$dir/canyon_pilot_candidate.bin"
    read -r s se < <(score "$cand" "$EVAL_FIXTURES" "block$b")
    elapsed=$(( $(date +%s) - start ))
    better=$(awk -v s="$s" -v b="$best" -v e="$se" 'BEGIN {print (s >= b + e) ? 1 : 0}')
    if [[ "$better" == 1 ]]; then best="$s" best_se="$se" best_path="$cand" stale=0; else stale=$((stale + 1)); fi
    echo "{\"block\":$b,\"score\":$s,\"se\":$se,\"best\":$best,\"stale\":$stale,\"elapsed_s\":$elapsed}" | tee -a "$log"
    prev="$cand"
    (( stale >= PATIENCE )) && { echo "saturated after block $b" | tee -a "$out/summary.txt"; break; }
    (( elapsed >= MAX_HOURS * 3600 )) && { echo "stopped at the $MAX_HOURS h cap" | tee -a "$out/summary.txt"; break; }
done

cp "$best_path" "$out/control-best.bin"
echo "best $best_path score $best +- $best_se" | tee -a "$out/summary.txt"
for teacher in v1 v2; do
    Saved/Training/bin/teacher_arena "$MAP" "$GEO" 2,8,12 "$FINAL_FIXTURES" $((EVAL_SEED + 1)) "$THREADS" "net=$out/control-best.bin" \
        "$teacher" --quiet --csv="$out/final-$teacher.csv" 2>&1 | grep -E 'score' | tee -a "$out/summary.txt"
done
