#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build=${EARLY_BUILD_DIR:-/tmp/llvm-early-bench}
arch=${EARLY_MARCH:-x86-64-v3}
clang=${CLANG:-clang}
opt=${OPT:-opt}
llc=${LLC:-llc}
codegen_lib=${LLVM_CODEGEN_LIB:-}
target_dir="$build/$arch"

prepare() {
    python3 "$here/prepare.py" --build "$build" "$@"
    mkdir -p "$target_dir"
    local flags=(-O3 -gline-tables-only -DNDEBUG -fno-pic -fno-pie "-march=$arch")
    "$clang" "${flags[@]}" -Xclang -disable-llvm-passes -emit-llvm -c \
        "$build/src/kernels.c" -o "$target_dir/scan.input.bc"
    "$clang" "${flags[@]}" -c "$here/driver.c" -o "$target_dir/scan.driver.o"
    "$clang" "${flags[@]}" -DBENCH_SQLITE -c "$here/driver.c" -o "$target_dir/sqlite.driver.o"
}

compile() {
    local name=$1 optimizer_lib=$2 library=$3
    shift 3
    local original_ld=${LD_LIBRARY_PATH:-}
    local prefix="$target_dir/$name.$library"
    local input=${EARLY_SCAN_INPUT:-"$target_dir/$library.input.bc"}
    if [[ $library == sqlite ]]; then
        input=${EARLY_SQLITE_INPUT:-"$target_dir/sqlite.input.bc"}
    fi
    LD_LIBRARY_PATH="$optimizer_lib:$original_ld" \
        "$opt" -passes='default<O3>' \
        -pass-remarks=loop-vectorize "$@" "$input" -o "$prefix.bc" 2>"$prefix.remarks.txt"
    LD_LIBRARY_PATH="${codegen_lib:+$codegen_lib:}$original_ld" \
        "$llc" -O3 -filetype=obj "$prefix.bc" -o "$prefix.o"
    "$clang" -no-pie "$prefix.o" "$target_dir/$library.driver.o" \
        -pthread -ldl -lm -o "$prefix"
}

prepare_sqlite() {
    local archive=${1:-"$build/sqlite.tar.gz"}
    local src="$build/sqlite-source"
    local amalgamation="$build/sqlite-amalgamation"
    printf '%s  %s\n' 65a092606a83af0f76c44b75e84029b7fcda3812b0598066301ec70ee131eebf "$archive" |
        sha256sum --check --status
    mkdir -p "$src" "$amalgamation" "$target_dir"
    if [[ ! -s "$amalgamation/sqlite3.c" ]]; then
        tar -xzf "$archive" --strip-components=1 -C "$src"
        (
            cd "$amalgamation"
            "$src/configure" --disable-shared --disable-readline
            make -j2 sqlite3.c
        )
    fi
    "$clang" -O3 -gline-tables-only -DNDEBUG -fno-pic -fno-pie "-march=$arch" \
        -Xclang -disable-llvm-passes -emit-llvm -c "$amalgamation/sqlite3.c" \
        -o "$target_dir/sqlite.input.bc"
}

case "${1:-}" in
    prepare) shift; prepare "$@" ;;
    sqlite-input) shift; prepare_sqlite "$@" ;;
    variant) shift; compile "$@" ;;
    *) printf 'Usage: %s prepare [--sqlite-archive PATH] | sqlite-input [ARCHIVE] | variant NAME LLVM_DSO_DIR scan|sqlite [opt flag ...]\n' "$0" >&2; exit 2 ;;
esac
