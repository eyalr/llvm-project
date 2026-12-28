#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 3 ]]; then
  echo 'Usage: build.sh TIP_BENCH_TARGET COMBINED_BENCH_TARGET OUTPUT' >&2
  exit 2
fi
tip=$1
combined=$2
output=$3
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$output"
python3 - "$tip" "$combined" "$output" <<'PY'
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

tip, combined, out = map(Path, sys.argv[1:])
objects = {
    "main": tip / "upstream.sqlite.o",
    "tuned": tip / "candidate.sqlite.o",
    "combined": combined / "candidate.sqlite.o",
}
report = {}
for variant, obj in objects.items():
    manifest = json.loads(Path(str(obj).removesuffix(".o") + ".build.json").read_text())
    sha = hashlib.sha256(obj.read_bytes()).hexdigest()
    if manifest["rebuilt"]["object"] != sha or manifest["mode"] != "no-profile":
        raise SystemExit(f"Found the wrong benchmark object for {variant}")
    symbols = subprocess.check_output(["llvm-nm", "-S", "--radix=d", obj], text=True)
    size = re.search(r"^\d+ (\d+) t wherePathSatisfiesOrderBy$", symbols, re.M)
    report[variant] = {
        "object_sha256": sha,
        "object_bytes": obj.stat().st_size,
        "planner_symbol_text_bytes": int(size[1]),
        "llvm_library_hashes": manifest["compiler_libraries"],
    }
(out / "build-evidence.json").write_text(json.dumps(report, indent=2) + "\n")
PY
for variant in main tuned combined; do
  obj=$tip/candidate.sqlite.o
  if [[ $variant == main ]]; then obj=$tip/upstream.sqlite.o; fi
  if [[ $variant == combined ]]; then obj=$combined/candidate.sqlite.o; fi
  clang -O2 -Wall -Wextra -Werror -fno-pie -no-pie -I"$here/../early-bench" \
    "$here/prepare.c" "$obj" -pthread -ldl -lm -o "$output/$variant"
  llvm-objdump --disassemble-symbols=wherePathSatisfiesOrderBy --no-show-raw-insn \
    --x86-asm-syntax=intel "$output/$variant" >"$output/$variant.asm"
  if [[ $variant != tuned ]]; then
    clang -O2 -Wall -Wextra -Werror -fno-pie -no-pie -DVERIFY_PREPARE_PATH \
      -I"$here/../early-bench" "$here/prepare.c" "$obj" -pthread -ldl -lm \
      -o "$output/$variant.trace"
    llvm-objdump --disassemble-symbols=wherePathSatisfiesOrderBy --no-show-raw-insn \
      --x86-asm-syntax=intel "$output/$variant.trace" >"$output/$variant.trace.asm"
  fi
done
