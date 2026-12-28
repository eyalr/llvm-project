#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 4 ]]; then
  echo 'Usage: build.sh PREPARED_EARLY_BENCH MAIN_LLVM_LIB TUNED_LLVM_LIB OUTPUT' >&2
  exit 2
fi
input=$1
main_lib=$2
tuned_lib=$3
out=$4
mkdir -p "$out"
target="$input/x86-64-v3"
profile="$target/profiles/late-ir/merged.profdata"
driver="$target/scan.driver.o"
for variant in main tuned tuned128; do
  lib=$tuned_lib
  if [[ $variant == main ]]; then lib=$main_lib; fi
  set --
  if [[ $variant == tuned128 ]]; then set -- -mprefer-vector-width=128; fi
  binary="$out/$variant.scan"
  test -f "$lib/libLLVM.so.24.0"
  env LD_LIBRARY_PATH="$lib:$LD_LIBRARY_PATH" \
    clang -O3 -march=x86-64-v3 "$@" -gline-tables-only -DNDEBUG -fno-pic -fno-pie \
    -fprofile-use="$profile" -Rpass=loop-vectorize -c "$input/src/kernels.c" \
    -o "$binary.o" 2>"$out/$variant.remarks"
  clang -no-pie "$binary.o" "$driver" -o "$binary"
  llvm-objdump --disassemble-symbols=git_blank_bounded,jsonb_text_bounded \
    --no-show-raw-insn --x86-asm-syntax=intel "$binary" >"$out/$variant.asm"
done
sha256sum "$profile" "$driver" "$main_lib/libLLVM.so.24.0" "$tuned_lib/libLLVM.so.24.0" |
  cut -d ' ' -f 1 >"$out/input-digests"
