#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 3 ]]; then
  printf 'Usage: %s EARLY_BUILD_DIR UPSTREAM_LLVM_LIB_DIR EARLY_LLVM_LIB_DIR\n' "$0" >&2
  exit 2
fi

here=$(cd -- "$(dirname -- "$0")" && pwd)
build=$(cd -- "$1" && pwd)
upstream_lib=$(cd -- "$2" && pwd)
early_lib=$(cd -- "$3" && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/llvm-early-peel.XXXXXX")
original_ld=${LD_LIBRARY_PATH:-}
export PYTHONDONTWRITEBYTECODE=1
export LD_LIBRARY_PATH="$early_lib:$original_ld"
input="$build/x86-64-v3"
profile="$input/profiles/late-ir/merged.profdata"

clang -O3 -march=x86-64-v3 -gline-tables-only -fno-pic -fno-pie -DNDEBUG \
  -fprofile-use="$profile" -mllvm -print-before=loop-vectorize \
  -mllvm -print-module-scope \
  -mllvm -filter-print-funcs=git_blank_bounded,jsonb_text_bounded \
  -emit-llvm -S "$build/src/kernels.c" -o "$work/whole.ll" \
  2>"$work/pre-dumps.txt"

python3 - "$work" <<'PY'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
dumps = (work / "pre-dumps.txt").read_text()
for name in ("git_blank_bounded", "jsonb_text_bounded"):
    marker = rf"^; \*\*\* IR Dump Before LoopVectorizePass on {name} \*\*\*\n"
    module = re.search(marker + r"(.*?)(?=^; \*\*\* IR Dump|\Z)", dumps, re.M | re.S)
    if not module:
        raise SystemExit(f"No pre-vectorization dump for {name}")
    (work / f"{name}.module.ll").write_text(module[1])
PY

for name in git_blank_bounded jsonb_text_bounded; do
  llvm-extract --keep-const-init --func="$name" "$work/$name.module.ll" \
    -S -o "$work/$name.before.ll"
  opt -passes='loop-unroll<O3>' -disable-advanced-peeling=false \
    -unroll-force-peel-count=1 -unroll-runtime=false -unroll-allow-partial=false \
    -verify-each -pass-remarks=loop-unroll -S "$work/$name.before.ll" \
    -o "$work/$name.peeled-raw.ll"
done

python3 - "$work" <<'PY'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
for name in ("git_blank_bounded", "jsonb_text_bounded"):
    body = (work / f"{name}.peeled-raw.ll").read_text()
    if name.startswith("json"):
        # Entry rejects zero. Expose the remaining bound to SCEV explicitly.
        first_iv = re.search(r"(%\w+) = add nuw nsw i64 0, 1\b", body)[1]
        body, changes = re.subn(
            rf"icmp eq i64 {first_iv}, (%\w+)", r"icmp ule i64 \1, 1", body
        )
        assert changes == 1, name
        starts = [("i64", "0")]
    else:
        starts = [("i32", "%1"), ("ptr", "%0")]
    (work / f"{name}.peeled.ll").write_text(body)
    for ty, start in starts:
        pattern = rf"(phi {ty}[^\n]*\[ )%\w+(, %.peel.newph \])"
        body, changes = re.subn(pattern, rf"\g<1>{start}\2", body)
        assert changes == 1, name
    (work / f"{name}.precheck.ll").write_text(body)
PY

printf 'target triple = "x86_64-unknown-linux-gnu"\n' |
  opt -passes='default<O3>' -print-pipeline-passes -disable-output \
  >"$work/o3.pipeline"
suffix=$(python3 - "$work/o3.pipeline" <<'PY'
from pathlib import Path
import sys
pipeline = Path(sys.argv[1]).read_text().strip()
print("function(" + pipeline[pipeline.index("loop-vectorize<"):])
PY
)

llvm-objcopy --localize-symbol=git_blank_bounded \
  --localize-symbol=jsonb_text_bounded "$input/early-late-ir.scan.o" "$work/common.o"
for mode in upstream before peeled precheck; do
  lib=$early_lib
  ir=$mode
  if [[ $mode = upstream ]]; then
    lib=$upstream_lib
    ir=before
  fi
  for name in git_blank_bounded jsonb_text_bounded; do
    LD_LIBRARY_PATH="$lib:$original_ld" opt -passes="$suffix" \
      -verify-each -vplan-verify-each -pass-remarks=loop-vectorize \
      -S "$work/$name.$ir.ll" -o "$work/$name.$mode.optimized.ll"
    if [[ $mode = upstream ]]; then
      if grep -q 'load <32 x i8>' "$work/$name.$mode.optimized.ll"; then
        printf 'Expected a scalar upstream loop for %s\n' "$name" >&2
        exit 1
      fi
    else
      grep -q 'load <32 x i8>' "$work/$name.$mode.optimized.ll"
    fi
    llc -O3 -relocation-model=static -filetype=obj \
      "$work/$name.$mode.optimized.ll" -o "$work/$name.$mode.o"
    printf '%s ' "$mode"
    llvm-nm -S --radix=d "$work/$name.$mode.o" | awk -v name="$name" '$4 == name'
    llvm-objcopy --localize-symbol=sane_ctype --localize-symbol=jsonIsOk \
      "$work/$name.$mode.o" "$work/$name.$mode.local.o"
  done
  clang -no-pie "$work/git_blank_bounded.$mode.local.o" \
    "$work/jsonb_text_bounded.$mode.local.o" "$work/common.o" "$input/scan.driver.o" \
    -o "$work/$mode.scan"
done

python3 "$here/compare.py" "$work" "$build" "$here/../early-bench/run.py"
printf 'Artifacts: %s\n' "$work"
