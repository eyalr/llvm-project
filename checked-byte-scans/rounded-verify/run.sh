#!/usr/bin/env bash
set -eo pipefail
if [[ $# != 3 ]]; then
  echo 'Usage: run.sh PREPARED_EARLY_BENCH ROUNDED_LLVM_LIB OUTPUT' >&2
  exit 2
fi
input=$1
lib=$2
out=$3
here=$(dirname "$0")
test -f "$lib/libLLVM.so.24.0"
export LD_LIBRARY_PATH="$lib:$LD_LIBRARY_PATH"
mkdir -p "$out"
profile="$input/x86-64-v3/profiles/late-ir/merged.profdata"

clang -O3 -march=x86-64-v3 -gline-tables-only -fno-discard-value-names -fno-pic -fno-pie -DNDEBUG \
  -fprofile-use="$profile" -mllvm -enable-padded-byte-scans \
  -mllvm -print-after=loop-vectorize -mllvm -filter-print-funcs=git_blank_bounded,jsonb_text_bounded \
  -mllvm -verify-dom-info -mllvm -verify-loop-info -mllvm -verify-loop-lcssa \
  -mllvm -verify-scev -mllvm -vplan-verify-each \
  -c "$input/src/kernels.c" -o "$out/scanners.o" 2>"$out/post-LV.txt"
python3 - "$out/post-LV.txt" <<'PY'
from pathlib import Path
import re
import sys

dump = Path(sys.argv[1]).read_text()
for function in ("git_blank_bounded", "jsonb_text_bounded"):
    match = re.search(
        rf"^; \*\*\* IR Dump After LoopVectorizePass on {function} \*\*\*\n"
        rf".*?^define [^\n]* @{function}\(.*?^\}}", dump, re.M | re.S
    )
    if not match:
        raise SystemExit(f"Missing post-LV IR for {function}")
    ir = match[0]
    load = re.search(r"^\s*(%\S+) = load <32 x i8>[^\n]+", ir, re.M)
    if not load or re.search(r"!(?!dbg\b)\w+\s+!", load[0]):
        raise SystemExit(f"Missing untagged VF32 load in {function}")
    if not re.search(r"freeze <32 x i8> " + re.escape(load[1]) + r"\b", ir):
        raise SystemExit(f"Missing byte freeze in {function}")
    if ("vector.padding.exit:" not in ir or "llvm.experimental.cttz.elts" not in ir
            or not re.search(r"and i\d+ %\S+, -32\b", ir)):
        raise SystemExit(f"Rounded exit not reached in {function}")
    print(f"{function}: rounded VF32, untagged wide load and byte freeze")
PY
clang -O2 -fno-vectorize -fno-slp-vectorize -no-pie "$here/verify.c" \
  "$out/scanners.o" -o "$out/rounded-verify"
"$out/rounded-verify"
