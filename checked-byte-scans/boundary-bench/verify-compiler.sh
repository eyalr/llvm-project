#!/usr/bin/env bash
set -euo pipefail

if [[ $# < 3 || $# > 4 ]]; then
  echo "Usage: $0 EARLY_BUILD CANDIDATE_LIB OUTPUT [FILECHECK_TEST]" >&2
  exit 2
fi

early=$1
candidate=$2
output=$3
root=$(cd "$(dirname "$0")/.." && pwd)
profile="$early/x86-64-v3/profiles/late-ir/merged.profdata"
test_file=${4:-"$root/boundary-src/llvm/test/Transforms/LoopVectorize/X86/early-exit-padded-byte-scan.ll"}
export LD_LIBRARY_PATH="$candidate:${LD_LIBRARY_PATH:-}"

mkdir -p "$output"
opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell \
  -force-vector-width=32 -force-vector-interleave=1 -verify-each -verify-dom-info \
  -verify-loop-info -vplan-verify-each -S "$test_file" -o "$output/validated.ll"
FileCheck "$test_file" < "$output/validated.ll"

clang -O3 -march=x86-64-v3 -gline-tables-only -fno-discard-value-names \
  -fno-pic -fno-pie -DNDEBUG -fprofile-use="$profile" -mllvm -verify-dom-info \
  -mllvm -verify-loop-info -mllvm -verify-loop-lcssa -mllvm -verify-scev \
  -mllvm -vplan-verify-each -c "$early/src/kernels.c" -o "$output/candidate.scan.o"
clang -O2 -fno-vectorize -fno-slp-vectorize -no-pie \
  "$root/rounded-verify/verify.c" "$output/candidate.scan.o" -o "$output/candidate.verify"
"$output/candidate.verify"
