#!/usr/bin/env bash
set -euo pipefail

if (( $# < 2 )); then
  echo "Usage: link.sh WORK_DIR LABEL=SCOPE_OBJECT [...]" >&2
  exit 2
fi
work=$(realpath "$1")
shift
cc=${CC:-clang}
flags='-O3 -march=x86-64-v3 -gline-tables-only -fno-pic -fno-pie'
mkdir -p "$work/bin"
"$cc" -c -x c /dev/null -o "$work/scope/empty.o"

for spec in "$@"; do
  name=${spec%%=*}
  object=${spec#*=}
  # The linked object defines both translation units. Retain the archive
  # member names and supply an empty object in the ctype slot.
  cp "$object" "$work/source/blame.o"
  cp "$work/scope/empty.o" "$work/source/ctype.o"
  make -C "$work/source" -j1 CC="$cc" NO_GETTEXT=YesPlease \
    CFLAGS="$flags" LDFLAGS=-no-pie git >&2
  cp "$work/source/git" "$work/bin/git-$name"
done
