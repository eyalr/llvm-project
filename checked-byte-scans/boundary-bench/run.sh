#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 6 ]]; then
  echo "Usage: $0 EARLY_BUILD ADAPTIVE_LIB CODEGEN_LIB CHECKED_SCANNER RECORDS OUTPUT" >&2
  exit 2
fi

early=$1
adaptive_lib=$2
codegen_lib=$3
checked=$4
records=$5
output=$6
root=$(cd "$(dirname "$0")/.." && pwd)
profile="$early/x86-64-v3/profiles/late-ir/merged.profdata"
driver="$early/x86-64-v3/scan.driver.o"
cpu=${CPU:-8}

mkdir -p "$output"
LD_LIBRARY_PATH="$adaptive_lib:${LD_LIBRARY_PATH:-}" clang -O3 -gline-tables-only \
  -DNDEBUG -fno-pic -fno-pie -march=x86-64-v3 -fprofile-use="$profile" \
  -emit-llvm -S "$early/src/kernels.c" -o "$output/replay.ll"

for mode in hybrid remaining clipped end-relative floor; do
  python3 "$root/boundary-bench/rewrite.py" "$mode" "$output/replay.ll" "$output/$mode.ll"
done
python3 "$root/boundary-bench/rewrite.py" --omit-first-check hybrid \
  "$output/replay.ll" "$output/hybrid-no-first.ll"

for mode in replay hybrid remaining clipped hybrid-no-first end-relative floor; do
  LD_LIBRARY_PATH="$codegen_lib:${LD_LIBRARY_PATH:-}" opt -passes=verify -disable-output "$output/$mode.ll"
  LD_LIBRARY_PATH="$codegen_lib:${LD_LIBRARY_PATH:-}" llc -O3 -filetype=obj \
    "$output/$mode.ll" -o "$output/$mode.scan.o"
  clang -no-pie "$output/$mode.scan.o" "$driver" -o "$output/$mode.scan"
  clang -O2 -fno-vectorize -fno-slp-vectorize -no-pie \
    "$root/rounded-verify/verify.c" "$output/$mode.scan.o" -o "$output/$mode.verify"
  "$output/$mode.verify"
done

common=(--records "$records" --merged-profile "$profile" --baseline replay
        --control checked --cpu "$cpu" --pairs 9
        --variant "replay=$output/replay.scan" --variant "checked=$checked"
        --case git-bounded:git-n31-last:8000000 --case git-bounded:git-n32-last:8000000
        --case git-bounded:git-n33-none:8000000)

python3 "$root/scan-tuning/shared-iterations.py" \
  --case git-bounded:git-n3-last:8000000 "${common[@]}" \
  --case git-bounded:git-long-last:400000 \
  --variant "remaining=$output/remaining.scan" --variant "hybrid=$output/hybrid.scan" \
  --output "$output/initial-results.json"

python3 "$root/scan-tuning/shared-iterations.py" "${common[@]}" \
  --case git-bounded:git-n32-first:8000000 --case git-bounded:git-long-first:400000 \
  --case git-bounded:git-long-last:400000 \
  --variant "clipped=$output/clipped.scan" --variant "hybrid-no-first=$output/hybrid-no-first.scan" \
  --output "$output/followup-results.json"
