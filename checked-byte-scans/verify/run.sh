#!/usr/bin/env bash
set -euo pipefail

if (( $# > 2 )); then
  echo "usage: $0 [LLVM_BIN_DIRECTORY] [auto|avx2|avx512|all]" >&2
  exit 2
fi

mode=${2:-auto}
case "$mode" in
  auto|avx2|avx512|all) ;;
  *) echo "Unknown mode: $mode" >&2; exit 2 ;;
esac

if [[ $(uname -s) != Linux || $(uname -m) != x86_64 ]]; then
  echo "This harness requires x86-64 Linux." >&2
  exit 2
fi
if ! grep -qw avx2 /proc/cpuinfo; then
  echo "This harness requires AVX2." >&2
  exit 2
fi

avx512=false
if grep -qw avx512bw /proc/cpuinfo && grep -qw avx512vl /proc/cpuinfo; then
  avx512=true
fi
if [[ "$mode" == all || "$mode" == avx512 ]] && ! "$avx512"; then
  echo "The AVX-512 run requires AVX512BW and AVX512VL." >&2
  exit 2
fi

llvm_bin=${1:-}
if [[ -n "$llvm_bin" ]]; then
  llvm_bin=${llvm_bin%/}/
fi
clang="${llvm_bin}clang"
opt="${llvm_bin}opt"
llc="${llvm_bin}llc"
for tool in "$clang" "$opt" "$llc"; do
  if ! command -v "$tool" >/dev/null; then
    echo "LLVM tool not found: $tool" >&2
    exit 2
  fi
done

tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build=$(mktemp -d)
trap 'rm -rf -- "$build"' EXIT

python3 "$tests/gen-cases.py" "$build/cases.inc"
"$clang" -Wall -Wextra -Werror -std=c11 -I "$build" -O0 -DPREFIX=scalar_ \
  -c "$tests/classify.c" -o "$build/scalar.o"
"$clang" -Wall -Wextra -Werror -std=c11 -I "$build" -O2 \
  -c "$tests/check.c" -o "$build/check.o"
"$clang" -Wall -Wextra -Werror -std=c11 -O2 \
  -c "$tests/laa-run.c" -o "$build/laa-run.o"

run_classification() {
  local cpu=$1
  shift
  "$clang" --target=x86_64-unknown-linux-gnu -march="$cpu" -O0 \
    -Xclang -disable-O0-optnone -DPREFIX=vector_ -I "$build" \
    -emit-llvm -c "$tests/classify.c" -o "$build/classify.bc"
  "$opt" -passes='default<O3>' -verify-each -mcpu="$cpu" "$@" \
    "$build/classify.bc" -o "$build/optimized.bc"
  "$llc" -filetype=obj -relocation-model=pic "$build/optimized.bc" \
    -o "$build/optimized.o"
  "$clang" "$build/check.o" "$build/scalar.o" "$build/optimized.o" \
    -o "$build/check"
  printf '%s ' "$cpu"
  "$build/check"
}

if [[ "$mode" != avx512 ]]; then
  run_classification haswell
fi
if [[ "$mode" != avx2 ]] && "$avx512"; then
  run_classification skylake-avx512 -tail-folding-policy=prefer-fold-tail \
    -force-tail-folding-style=data -force-vector-width=32 \
    -force-vector-interleave=1
fi

"$opt" -passes=loop-vectorize -verify-each -mcpu=haswell \
  -force-vector-interleave=1 -enable-epilogue-vectorization=false \
  "$tests/call-buffer.ll" -o "$build/call-buffer.bc"
"$llc" -filetype=obj -relocation-model=pic "$build/call-buffer.bc" \
  -o "$build/call-buffer.o"
"$clang" "$build/laa-run.o" "$build/call-buffer.o" -o "$build/check-call-buffer"
"$build/check-call-buffer"
