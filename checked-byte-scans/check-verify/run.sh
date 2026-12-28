#!/usr/bin/env bash
set -euo pipefail

if (( $# > 1 )); then
  echo "usage: $0 [LLVM_BIN_DIRECTORY]" >&2
  exit 2
fi
if [[ $(uname -s) != Linux || $(uname -m) != x86_64 ]] ||
   ! grep -qw avx2 /proc/cpuinfo; then
  echo "This harness requires x86-64 Linux with AVX2." >&2
  exit 2
fi
llvm_bin=${1:-}
if [[ -n "$llvm_bin" ]]; then
  llvm_bin=${llvm_bin%/}/
fi
tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build=$(mktemp -d)
trap 'rm -rf -- "$build"' EXIT

opt="${llvm_bin}opt"
llc="${llvm_bin}llc"
clang="${llvm_bin}clang"
common=(-mtriple=x86_64-unknown-linux-gnu -mcpu=haswell)
"$opt" "${common[@]}" -passes=loop-vectorize -verify-each -vplan-verify-each \
  -verify-dom-info -verify-loop-info -S "$tests/scan.ll" -o "$build/optimized.ll"
sed -E 's/@(specialized_stack_copy|scan_bounded|scan_unbounded|poison_after_hit)\(/@scalar_\1(/g' \
  "$tests/scan.ll" > "$build/scalar.ll"

if [[ ${CHECK_VECTORIZATION:-0} == 1 ]]; then
  for name in specialized_stack_copy scan_bounded; do
    sed -n "/^define .* @$name(/,/^}/p" "$build/optimized.ll" > "$build/$name.ll"
    grep -q '^vector.first.check:' "$build/$name.ll"
    grep -q '^vector.early.exit:' "$build/$name.ll"
  done
  sed -n '/^define .* @scan_unbounded(/,/^}/p' "$build/optimized.ll" > "$build/unbounded.ll"
  if grep -q '^vector\.' "$build/unbounded.ll"; then
    echo "The scan with unknown readable extent was vectorized." >&2
    exit 1
  fi
fi
for mode in scalar optimized; do
  "$llc" "${common[@]}" -verify-machineinstrs -filetype=obj -relocation-model=pic \
    "$build/$mode.ll" -o "$build/$mode.o"
done
"$clang" -std=c11 -O2 -Wall -Wextra -Werror "$tests/check.c" "$build/scalar.o" \
  "$build/optimized.o" -o "$build/check"
"$build/check"
