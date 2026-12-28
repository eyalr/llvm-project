#!/usr/bin/env bash
set -euo pipefail

if (( $# < 4 )); then
  echo "Usage: build.sh GIT_TARBALL WORK_DIR CODEGEN_LIB VARIANT=OPT_LIB [...]" >&2
  exit 2
fi
archive=$(realpath "$1")
work=$(realpath -m "$2")
codegen_lib=$(realpath "$3")
shift 3
scripts=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$work"/{source,scope,bin}

cc=${CC:-clang}
flags='-O3 -march=x86-64-v3 -gline-tables-only -fno-pic -fno-pie'
build=(make -C "$work/source" CC="$cc" NO_GETTEXT=YesPlease)
if [[ ! -f "$work/source/Makefile" ]]; then
  tar -xzf "$archive" --strip-components=1 -C "$work/source"
fi
if [[ ! -f "$work/scope/frontend.bc" ]]; then
  "${build[@]}" -j1 CFLAGS="$flags -emit-llvm -Xclang -disable-llvm-passes" blame.o ctype.o
  llvm-link "$work/source/blame.o" "$work/source/ctype.o" -o "$work/scope/frontend.bc"
  rm "$work/source/blame.o" "$work/source/ctype.o"
fi

if [[ ! -x "$work/bin/git-native" ]]; then
  "${build[@]}" -j"${JOBS:-2}" CFLAGS="$flags" LDFLAGS=-no-pie git
  cp "$work/source/git" "$work/bin/git-native"
fi

for spec in "$@"; do
  name=${spec%%=*}
  library=${spec#*=}
  prefix="$work/scope/$name"
  LD_LIBRARY_PATH="$library:${LD_LIBRARY_PATH:-}" \
    opt -passes='default<O3>' -S -pass-remarks=loop-vectorize \
    "$work/scope/frontend.bc" -o "$prefix.ll" 2>"$prefix.remarks"
  awk '/^define .*@blame_entry_score\(/ { show=1 }
       show { print }
       show && /^}/ { exit }' "$prefix.ll" |
    sed -E 's/ !dbg ![0-9]+//g; s/, ![[:alnum:]_.]+ ![0-9]+//g' >"$prefix.score.ll"
  test -s "$prefix.score.ll"
  LD_LIBRARY_PATH="$codegen_lib:${LD_LIBRARY_PATH:-}" \
    llc -O3 -mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64-v3 \
    -relocation-model=static -filetype=obj "$prefix.ll" -o "$prefix.o"
  "$scripts/link.sh" "$work" "$name=$prefix.o"
  printf '%s\n' "$name"
  printf '  table references %s\n' "$(awk '/@sane_ctype/ {n++} END {print n+0}' "$prefix.score.ll")"
  printf '  wide byte loads %s\n' "$(awk '/load <[0-9]+ x i8>/ {n++} END {print n+0}' "$prefix.score.ll")"
  sha256sum "$prefix.score.ll" | awk '{ print "  function SHA-256 " $1 }'
  llvm-nm -S --radix=d "$prefix.o" | awk '$NF == "blame_entry_score" {print "  function bytes " $2}'
  llvm-size --format=sysv "$prefix.o" | awk '$1 == ".text" {print "  scope text bytes " $2}'
  llvm-size --format=sysv "$work/bin/git-$name" | awk '$1 == ".text" {print "  binary text bytes " $2}'
done
