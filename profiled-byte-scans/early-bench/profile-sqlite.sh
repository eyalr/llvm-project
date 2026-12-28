#!/usr/bin/env bash
set -euo pipefail

build=${EARLY_BUILD_DIR:-/tmp/llvm-early-bench}
arch=${EARLY_MARCH:-x86-64-v3}
clang=${CLANG:-clang}
profdata=${LLVM_PROFDATA:-llvm-profdata}
runtime=${LLVM_PROFILE_RUNTIME:?Set LLVM_PROFILE_RUNTIME to the Clang profile runtime archive}
target_dir="$build/$arch"
input=${EARLY_SQLITE_INPUT:-"$target_dir/sqlite.input.bc"}
profile_dir="$target_dir/profiles/sqlite-mixed-ir"

if [[ $# != 3 ]]; then
    printf 'Usage: %s upstream-lib existing-lib early-lib\n' "$0" >&2
    exit 2
fi

names=(upstream existing early)
libraries=("$@")
original_ld=${LD_LIBRARY_PATH:-}
mkdir -p "$profile_dir"
flags=(-O3 -gline-tables-only -DNDEBUG -fno-pic -fno-pie "-march=$arch")

LD_LIBRARY_PATH="${libraries[0]}:$original_ld" \
    "$clang" "${flags[@]}" -fprofile-generate -x ir -c "$input" -o "$profile_dir/train.o"
"$clang" -no-pie "$profile_dir/train.o" "$target_dir/sqlite.driver.o" \
    -Wl,-u,__llvm_profile_runtime "$runtime" -pthread -ldl -lm -o "$profile_dir/train"

training=()
for corpus in sql-citm-train sql-long-first sql-long-last; do
    case "$corpus" in
        sql-citm-train) iterations=12288 ;;
        *) iterations=2048 ;;
    esac
    path="$profile_dir/$corpus.profraw"
    LLVM_PROFILE_FILE="$path" "$profile_dir/train" sqlite "$build/$corpus.records" "$iterations"
    training+=("$path")
done
"$profdata" merge -o "$profile_dir/merged.profdata" "${training[@]}"

for i in "${!names[@]}"; do
    prefix="$target_dir/${names[i]}-mixed-ir.sqlite"
    LD_LIBRARY_PATH="${libraries[i]}:$original_ld" \
        "$clang" "${flags[@]}" -fprofile-use="$profile_dir/merged.profdata" -Rpass=loop-vectorize \
        -x ir -c "$input" -o "$prefix.o" 2>"$prefix.remarks.txt"
    "$clang" -no-pie "$prefix.o" "$target_dir/sqlite.driver.o" \
        -pthread -ldl -lm -o "$prefix"
done
