#!/usr/bin/env bash
set -euo pipefail

if (( $# < 3 )); then
  echo "Usage: validate.sh WORK_DIR FRESH_CODEGEN_LIB VARIANT=FRESH_OPT_LIB [...]" >&2
  exit 2
fi
work=$(realpath "$1")
codegen_lib=$(realpath "$2")
shift 2

for spec in "$@"; do
  name=${spec%%=*}
  library=${spec#*=}
  prefix="$work/scope/$name"
  LD_LIBRARY_PATH="$library:${LD_LIBRARY_PATH:-}" \
    opt -passes='default<O3>' -S "$work/scope/frontend.bc" -o "$prefix.fresh.ll"
  LD_LIBRARY_PATH="$codegen_lib:${LD_LIBRARY_PATH:-}" \
    llc -O3 -mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64-v3 \
    -relocation-model=static -filetype=obj "$prefix.fresh.ll" -o "$prefix.fresh.o"
  printf '%s original=%s fresh=%s\n' "$name" \
    "$(sha256sum "$prefix.o" | cut -d' ' -f1)" \
    "$(sha256sum "$prefix.fresh.o" | cut -d' ' -f1)"
  cmp "$prefix.o" "$prefix.fresh.o"
done
