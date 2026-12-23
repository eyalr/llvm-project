#!/usr/bin/env bash
# Run from this directory with the LLVM tools on PATH.
set -eu
if [ "$#" -lt 5 ];then
  echo "usage: bash check.sh MAIN_OPT ALIGNED_OPT FETCH_OPT HYBRID_OPT CPU..." >&2
  exit 1
fi
main=$1 aligned=$2 fetch=$3 hybrid=$4
shift 4
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
flags=(-O3 -mprefer-vector-width=512 -Xclang -disable-llvm-passes -emit-llvm -c)
clang++ "${flags[@]}" -march=x86-64-v4 kernels.cpp -o "$d/raw.bc"
for v in base aligned fetch hybrid;do
  if [ "$v" = base ];then opt=$main;else opt=${!v};fi
  "$opt" -passes='default<O3>' -verify-each "$d/raw.bc" -o "$d/opt.bc"
  llvm-extract -func=stdcount "$d/opt.bc" -o "$d/one.bc"
  llc -O3 -relocation-model=pic -filetype=obj "$d/one.bc" -o "$d/$v-isolated.o"
done
for cpu in x86-64-v4 haswell znver4 skylake-avx512;do
  clang++ "${flags[@]}" -march="$cpu" variants.cpp -o "$d/var.bc"
  "$hybrid" -passes='default<O3>' -verify-each -verify-dom-info -verify-loop-info -vplan-verify-each "$d/var.bc" -o "$d/out.bc"
  llc -O3 -relocation-model=pic -filetype=obj "$d/out.bc" -o "$d/out.o"
  if [ "$cpu" = x86-64-v4 ] || [ "$cpu" = haswell ];then
    clang -O2 edges.c "$d/out.o" -o "$d/edges"
    "$d/edges"
  fi
done
src=$PWD
(cd "$d"; python3 "$src/paired.py" "$@"; python3 "$src/layout.py" "$@")
