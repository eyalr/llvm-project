#!/usr/bin/env bash
set -euo pipefail

# Usage: run.sh /path/to/bin /path/to/maskonly-lib /scratch/path [cpu]
tool_bin=$1
mask_lib=$2
scratch=$3
cpu=${4:-6}
here=$(cd -- "$(dirname -- "$0")" && pwd)
regression="$here/../rounded-src/llvm/test/Transforms/InstCombine/cttz-elts-reuse-mask.ll"
export LD_LIBRARY_PATH="$mask_lib:${LD_LIBRARY_PATH:-}"
mkdir -p "$scratch"
python3 "$here/generate.py" > "$scratch/input.ll"

run() { taskset -c "$cpu" "$@"; }
run "$tool_bin/opt" -passes=instcombine -verify-each -S \
  "$scratch/input.ll" -o "$scratch/folded.ll"
run "$tool_bin/opt" -passes=instcombine -verify-each -S \
  -data-layout=E-p:64:64-n8:16:32:64 "$scratch/input.ll" -o "$scratch/be.ll"
python3 - "$scratch/folded.ll" "$scratch/be.ll" <<'PY'
from pathlib import Path
import re
import sys

def verify(path, scalar):
    ir = Path(path).read_text()
    for width in (8, 16, 32, 64):
        for result in (8, 16, 32, 64):
            for guarded in (0, 1):
                name = f'mask_{width}_{result}_{guarded}'
                function = re.search(rf'define i64 @{name}\(.*?\n}}', ir, re.S)[0]
                scalar_intrinsic = f'@llvm.cttz.i{width}'
                vector_intrinsic = f'@llvm.experimental.cttz.elts.i{result}.v{width}i1'
                expected, excluded = ((scalar_intrinsic, vector_intrinsic) if scalar
                                      else (vector_intrinsic, scalar_intrinsic))
                assert expected in function and excluded not in function, function
                flag = 'true' if guarded else 'false'
                assert f'i1 {flag})' in function, function

verify(sys.argv[1], scalar=True)
verify(sys.argv[2], scalar=False)
print('IR: all 32 LE cases fold with the expected zero flag; all 32 BE cases stay vector.')
PY

run "$tool_bin/opt" -passes=instcombine -verify-each -S "$regression" |
  run "$tool_bin/FileCheck" "$regression" --check-prefixes=CHECK,LE
run "$tool_bin/opt" -passes=instcombine -verify-each -S \
  -data-layout=E-p:64:64-n8:16:32:64 "$regression" |
  run "$tool_bin/FileCheck" "$regression" --check-prefix=BE
echo 'IR regression: LE and BE passes confirmed, including the poison and use-count exclusions.'

run "$tool_bin/llc" -filetype=obj "$scratch/folded.ll" -o "$scratch/folded.o"
run "$tool_bin/clang" -O2 "$here/oracle.c" "$scratch/folded.o" -o "$scratch/oracle"
run "$scratch/oracle"
