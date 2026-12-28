#!/usr/bin/env bash
set -eo pipefail
if [[ $# != 6 ]]; then
  echo 'Usage: build.sh PREPARED_EARLY_BENCH CHECK_BENCH PARENT_LIB CHECK_LIB CODEGEN_LIB OUTPUT' >&2
  exit 2
fi
input=$1
existing=$2
parent=$3
candidate=$4
codegen=$5
out=$6
mkdir -p "$out"
profile="$input/x86-64-v3/profiles/late-ir/merged.profdata"
original_ld=$LD_LIBRARY_PATH
for variant in parent candidate; do
  lib=$parent
  if [[ $variant == candidate ]]; then lib=$candidate; fi
  test -f "$lib/libLLVM.so.24.0"
  LD_LIBRARY_PATH="$lib:$original_ld" clang -O3 -march=x86-64-v3 -gline-tables-only \
    -fno-discard-value-names -fno-pic -fno-pie -DNDEBUG -fprofile-use="$profile" \
    -mllvm -filter-print-funcs=git_blank_bounded,jsonb_text_bounded \
    -mllvm -print-after=loop-vectorize -mllvm -print-module-scope -emit-llvm -S \
    "$input/src/kernels.c" -o "$out/$variant.whole.ll" 2>"$out/$variant.dump"
done
export LD_LIBRARY_PATH="$candidate:$original_ld"
printf 'target triple = "x86_64-unknown-linux-gnu"\n' |
  opt -passes='default<O3>' -print-pipeline-passes -disable-output >"$out/pipeline"
python3 "$(dirname "$0")/rewrite.py" "$out"
suffix=$(cat "$out/suffix")
llvm-objcopy --localize-symbol=git_blank_bounded --localize-symbol=jsonb_text_bounded \
  "$existing/x86-64-v3/candidate-late-ir.scan.o" "$out/common.o"
for variant in parent candidate two_vectors; do
  for fn in git_blank_bounded jsonb_text_bounded; do
    stem="$out/$variant.$fn"
    llvm-extract --keep-const-init --func="$fn" "$stem.module.ll" -o "$stem.bc"
    opt -passes="$suffix" -verify-each -S "$stem.bc" -o "$stem.opt.ll"
    grep -q 'load <32 x i8>' "$stem.opt.ll"
    LD_LIBRARY_PATH="$codegen:$original_ld" llc -O3 -relocation-model=static \
      -filetype=obj "$stem.opt.ll" -o "$stem.o"
    llvm-objcopy --localize-symbol=sane_ctype --localize-symbol=jsonIsOk "$stem.o"
  done
  ld -r "$out/$variant.git_blank_bounded.o" "$out/$variant.jsonb_text_bounded.o" \
    "$out/common.o" -o "$out/$variant.scan.o"
  clang -no-pie "$out/$variant.scan.o" "$input/x86-64-v3/scan.driver.o" -o "$out/$variant.scan"
  llvm-objdump --disassemble-symbols=git_blank_bounded,jsonb_text_bounded --no-show-raw-insn \
    --x86-asm-syntax=intel "$out/$variant.scan" > "$out/$variant.asm"
done
sha256sum "$profile" "$input/x86-64-v3/scan.driver.o" "$out/common.o" |
  cut -d ' ' -f 1 >"$out/input-digests"
