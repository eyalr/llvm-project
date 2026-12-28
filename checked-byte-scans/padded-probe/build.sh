#!/usr/bin/env bash
set -eo pipefail
if [[ $# != 5 && ( $# != 6 || $6 != --one-byte ) ]]; then
  echo 'Usage: build.sh PREPARED_EARLY_BENCH SHORT_PROBE_BUILD TUNED_LIB CODEGEN_LIB OUTPUT [--one-byte]' >&2
  exit 2
fi
input=$1
controls=$2
tuned=$3
codegen=$4
out=$5
variant=rounded
if [[ $# == 6 ]]; then variant=rounded-one; fi
shift 5
mkdir -p "$out"
profile="$input/x86-64-v3/profiles/late-ir/merged.profdata"
driver="$input/x86-64-v3/scan.driver.o"
case "$controls" in /*) ;; *) controls=$PWD/$controls ;; esac
for control in main tuned; do
  ln -sfn "$controls/$control.scan" "$out/$control.scan"
  ln -sfn "$controls/$control.scan.o" "$out/$control.scan.o"
done
original_ld=$LD_LIBRARY_PATH
test -f "$tuned/libLLVM.so.24.0"
test -f "$codegen/libLLVM.so.24.0"
export LD_LIBRARY_PATH="$tuned:$original_ld"
clang -O3 -march=x86-64-v3 -gline-tables-only -fno-discard-value-names -fno-pic -fno-pie -DNDEBUG \
  -fprofile-use="$profile" -mllvm -filter-print-funcs=git_blank_bounded,jsonb_text_bounded \
  -mllvm -print-after=loop-vectorize -mllvm -print-module-scope -emit-llvm -S \
  "$input/src/kernels.c" -o /dev/null 2>"$out/post-LV.dump"
python3 "$(dirname "$0")/rewrite.py" "$out" "$@"
suffix=$(printf 'target triple = "x86_64-unknown-linux-gnu"\n' |
  opt -passes='default<O3>' -print-pipeline-passes -disable-output |
  python3 -c 'import re,sys; print("function(" + re.split(r"loop-vectorize<[^>]+>,",sys.stdin.read().strip(),1)[1])')
llvm-objcopy --localize-symbol=git_blank_bounded --localize-symbol=jsonb_text_bounded \
  "$controls/tuned.scan.o" "$out/common.o"
for fn in git_blank_bounded jsonb_text_bounded; do
  stem="$out/$fn.$variant"
  llvm-extract --keep-const-init --func="$fn" "$stem.module.ll" -o "$stem.bc"
  opt -passes="$suffix" -verify-each -S "$stem.bc" -o "$stem.opt.ll"
  grep -q 'load <32 x i8>' "$stem.opt.ll"
  if grep -q 'scalar.ph:\|while.body.i:' "$stem.opt.ll"; then
    echo 'Prototype unexpectedly retained a scalar scan' >&2
    exit 1
  fi
  LD_LIBRARY_PATH="$codegen:$original_ld" llc -O3 -relocation-model=static \
    -filetype=obj "$stem.opt.ll" -o "$stem.o"
  llvm-objcopy --localize-symbol=sane_ctype --localize-symbol=jsonIsOk "$stem.o"
done
ld -r "$out/git_blank_bounded.$variant.o" "$out/jsonb_text_bounded.$variant.o" \
  "$out/common.o" -o "$out/$variant.scan.o"
clang -no-pie "$out/$variant.scan.o" "$driver" -o "$out/$variant.scan"
for model in main tuned "$variant"; do
  llvm-objdump --disassemble-symbols=git_blank_bounded,jsonb_text_bounded \
    --no-show-raw-insn --x86-asm-syntax=intel "$out/$model.scan" >"$out/$model.asm"
done
sha256sum "$profile" "$driver" "$tuned/libLLVM.so.24.0" "$codegen/libLLVM.so.24.0" |
  cut -d ' ' -f 1 >"$out/input-digests"
