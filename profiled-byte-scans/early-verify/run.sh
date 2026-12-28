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

"$clang" -Werror -Wall -Wextra -std=gnu11 -O0 -DPREFIX=scalar_ \
  -c "$tests/scan.c" -o "$build/scalar.o"
"$clang" -Werror -Wall -Wextra -std=gnu11 -O1 -DPREFIX=opt_ -march=haswell \
  -fno-vectorize -fno-slp-vectorize -fno-unroll-loops -emit-llvm -c "$tests/scan.c" -o "$build/input.bc"
"$opt" -passes='default<O3>' -verify-each "$build/input.bc" -o "$build/optimized.bc"
"$llc" -filetype=obj -relocation-model=pic "$build/optimized.bc" \
  -o "$build/optimized.o"
"$opt" -passes='default<O3>' -mcpu=haswell -verify-each "$tests/jsonb-or.ll" \
  -o "$build/jsonb-or.bc"
"$llc" -filetype=obj -relocation-model=pic "$build/jsonb-or.bc" -o "$build/jsonb-or.o"
"$clang" -Werror -Wall -Wextra -std=c11 -O2 "$tests/check.c" "$build/scalar.o" \
  "$build/optimized.o" "$build/jsonb-or.o" -o "$build/check"
"$build/check"
