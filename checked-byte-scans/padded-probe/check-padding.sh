#!/usr/bin/env bash
set -eo pipefail
if [[ $# != 2 ]]; then
  echo 'Usage: check-padding.sh PADDED_PROBE_BUILD TUNED_LIB' >&2
  exit 2
fi
out=$1
tuned=$2
here=$(dirname "$0")
test -f "$tuned/libLLVM.so.24.0"
export LD_LIBRARY_PATH="$tuned:$LD_LIBRARY_PATH"
python3 "$here/rewrite.py" "$out" --poison-padding
for f in git_blank_bounded jsonb_text_bounded; do
  stem="$out/$f.poison"
  llvm-extract --keep-const-init --func="$f" "$stem.module.ll" -o "$stem.bc"
  opt -passes='function(simplifycfg,instcombine),verify' -verify-each "$stem.bc" -o "$stem.opt.bc"
  llc -O3 -relocation-model=static -filetype=obj "$stem.opt.bc" -o "$stem.o"
  llvm-objcopy --localize-symbol=sane_ctype --localize-symbol=jsonIsOk "$stem.o"
done
for variant in rounded poison; do
  clang -no-pie -O2 "$here/verify-padding.c" \
    "$out/git_blank_bounded.$variant.o" "$out/jsonb_text_bounded.$variant.o" \
    -o "$out/$variant.padding"
  "$out/$variant.padding"
done
if [[ -f "$out/one/git_blank_bounded.rounded-one.o" ]]; then
  clang -no-pie -O2 "$here/verify-padding.c" \
    "$out/one/git_blank_bounded.rounded-one.o" "$out/one/jsonb_text_bounded.rounded-one.o" \
    -o "$out/one/rounded-one.padding"
  "$out/one/rounded-one.padding"
fi
