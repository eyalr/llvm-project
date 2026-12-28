#!/usr/bin/env bash
set -eo pipefail
if [[ $# != 5 ]]; then
  echo 'Usage: build.sh EARLY_BENCH SHORT_PROBE ROUND_LOGS ROUND_LIB OUTPUT' >&2
  exit 2
fi
input=$1
upstream=$2
round_logs=$3
lib=$4
out=$5
here=$(dirname "$0")
mkdir -p "$out"
test -f "$lib/libLLVM.so.24.0"
export LD_LIBRARY_PATH="$lib:$LD_LIBRARY_PATH"
profile="$input/x86-64-v3/profiles/late-ir/merged.profdata"
driver="$input/x86-64-v3/scan.driver.o"
clang -O3 -march=x86-64-v3 -gline-tables-only -fno-discard-value-names -fno-pic -fno-pie -DNDEBUG \
  -fprofile-use="$profile" -mllvm -enable-padded-byte-scans -S -emit-llvm \
  "$input/src/kernels.c" -o "$out/round-full.ll"
python3 "$here/rewrite.py" "$out/round-full.ll" "$round_logs/smoke.ll" "$out/mask.ll"
opt -passes=verify -disable-output "$out/mask.ll"
llc -O3 -relocation-model=static -filetype=obj "$out/mask.ll" -o "$out/mask.scan.o"
clang -no-pie "$out/mask.scan.o" "$driver" -o "$out/mask.scan"
cp "$upstream/main.scan" "$out/main.scan"
cp "$upstream/main.scan.o" "$out/main.scan.o"
cp "$round_logs/probe.o" "$out/round.scan.o"
clang -no-pie "$out/round.scan.o" "$driver" -o "$out/round.scan"
for variant in main round mask; do
  llvm-objdump --disassemble-symbols=git_blank_bounded,jsonb_text_bounded \
    --no-show-raw-insn --x86-asm-syntax=intel "$out/$variant.scan.o" >"$out/$variant.asm"
done
test "$(grep -c '\<vpmovmskb\>' "$out/mask.asm")" = 2
test "$(grep -c '\<tzcnt\>' "$out/mask.asm")" = 2
if grep -q '\<vphminposuw\>' "$out/mask.asm"; then
  exit 1
fi
sha256sum "$profile" "$driver" "$lib/libLLVM.so.24.0" "$round_logs/smoke.ll" |
  cut -d ' ' -f 1 >"$out/input-digests"
