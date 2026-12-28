#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build=${BENCH_BUILD_DIR:-/tmp/llvm-byteclass-bench}
arch=${BENCH_MARCH:-x86-64-v3}
clang=${CLANG:-clang}
llc=${LLC:-llc}
jobs=${BENCH_BUILD_JOBS:-2}

sqlite_rev=8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0
cjson_rev=v1.7.19
php_rev=php-7.4.33
sqlite_src="$build/src/sqlite-$sqlite_rev"
sqlite_build="$build/sqlite-build"
cjson_src="$build/src/cJSON-${cjson_rev#v}"
php_src="$build/src/${php_rev}_zend_operators.c"

fetch() {
    local url=$1 archive=$2 digest=$3
    if [[ ! -f "$archive" ]]; then
        curl --fail --location --silent --show-error --retry 2 "$url" -o "$archive.tmp"
        mv "$archive.tmp" "$archive"
    fi
    printf '%s  %s\n' "$digest" "$archive" | sha256sum --check --status
}

prepare() {
    mkdir -p "$build/src" "$sqlite_build"
    fetch "https://codeload.github.com/sqlite/sqlite/tar.gz/$sqlite_rev" "$build/sqlite.tar.gz" 65a092606a83af0f76c44b75e84029b7fcda3812b0598066301ec70ee131eebf
    fetch "https://codeload.github.com/DaveGamble/cJSON/tar.gz/refs/tags/$cjson_rev" "$build/cJSON.tar.gz" 7fa616e3046edfa7a28a32d5f9eacfd23f92900fe1f8ccd988c1662f30454562
    fetch "https://raw.githubusercontent.com/php/php-src/$php_rev/Zend/zend_operators.c" "$php_src" 6f0ff68bb198a81a6263bb5e9f4ec1411846b9982d66303cb1ac2aa4603bf764

    if [[ ! -d "$sqlite_src" ]]; then
        tar -xzf "$build/sqlite.tar.gz" -C "$build/src"
    fi
    if [[ ! -d "$cjson_src" ]]; then
        tar -xzf "$build/cJSON.tar.gz" -C "$build/src"
    fi
    if [[ ! -s "$sqlite_build/sqlite3.c" || ! -s "$sqlite_build/sqlite3.h" ]]; then
        (
            cd "$sqlite_build"
            "$sqlite_src/configure" --disable-shared --disable-readline
            make -j"$jobs" sqlite3.c
        )
    fi

    mkdir -p "$build/$arch"
    python3 "$here/extract_php.py" "$php_src" "$build/$php_rev.c"
    local flags=(-O3 -gline-tables-only -DNDEBUG -fno-pic -fno-pie "-march=$arch")
    "$clang" "${flags[@]}" -Xclang -disable-llvm-passes -emit-llvm -c \
        "$sqlite_build/sqlite3.c" -o "$build/$arch/sqlite.input.bc"
    "$clang" "${flags[@]}" -Xclang -disable-llvm-passes -emit-llvm -c \
        "$cjson_src/cJSON.c" -o "$build/$arch/cjson.input.bc"
    "$clang" "${flags[@]}" -Xclang -disable-llvm-passes -emit-llvm -c \
        "$build/$php_rev.c" -o "$build/$arch/php.input.bc"
    "$clang" "${flags[@]}" -DBENCH_SQLITE -I"$sqlite_build" -c \
        "$here/workloads.c" -o "$build/$arch/sqlite.driver.o"
    "$clang" "${flags[@]}" -I"$cjson_src" -c \
        "$here/workloads.c" -o "$build/$arch/cjson.driver.o"
    "$clang" "${flags[@]}" -DBENCH_PHP -c \
        "$here/workloads.c" -o "$build/$arch/php.driver.o"
}

optimize() {
    local name=$1 opt=$2
    shift 2
    for library in sqlite cjson php; do
        local prefix="$build/$arch/$name.$library"
        python3 "$here/compile_metrics.py" "$prefix.opt-usage.json" \
            "$opt" -passes='default<O3>' -pass-remarks=loop-vectorize "$@" \
            "$build/$arch/$library.input.bc" -o "$prefix.bc" 2>"$prefix.remarks.txt"
        python3 "$here/compile_metrics.py" "$prefix.llc-usage.json" \
            "$llc" -O3 -filetype=obj "$prefix.bc" -o "$prefix.o"
        "$clang" -no-pie "$prefix.o" "$build/$arch/$library.driver.o" \
            -pthread -ldl -lm -o "$prefix"
    done
}

compile_directly() {
    local name=$1 llvm_lib=$2
    local flags=(-O3 -gline-tables-only -DNDEBUG -fno-pic -fno-pie "-march=$arch")
    local sources=("$sqlite_build/sqlite3.c" "$cjson_src/cJSON.c" "$build/$php_rev.c")
    local libraries=(sqlite cjson php)
    for i in "${!sources[@]}"; do
        local library=${libraries[i]}
        local prefix="$build/$arch/$name.$library"
        LD_LIBRARY_PATH="$llvm_lib:${LD_LIBRARY_PATH:-}" \
            python3 "$here/compile_metrics.py" "$prefix.clang-usage.json" \
            "$clang" "${flags[@]}" -Rpass=loop-vectorize -c "${sources[i]}" \
            -o "$prefix.o" 2>"$prefix.remarks.txt"
        "$clang" -no-pie "$prefix.o" "$build/$arch/$library.driver.o" \
            -pthread -ldl -lm -o "$prefix"
    done
}

query_driver() {
    local name=$1 driver=$2 label=$3
    local source="$build/$arch/$name.sqlite"
    local query="$build/$arch/$name.$label"
    "$clang" -O3 -gline-tables-only -DNDEBUG -fno-pie "-march=$arch" \
        -I"$sqlite_build" -c "$here/$driver.c" -o "$build/$arch/$driver.driver.o"
    ln -sfn "$name.sqlite.o" "$query.o"
    "$clang" -no-pie "$source.o" "$build/$arch/$driver.driver.o" \
        -pthread -ldl -lm -o "$query"
}

case "${1:-}" in
    prepare)
        prepare
        ;;
    variant)
        shift
        optimize "$@"
        ;;
    direct)
        shift
        compile_directly "$@"
        ;;
    integration)
        shift
        query_driver "$1" mixed_sql sqlite-query
        ;;
    real-data)
        shift
        query_driver "$1" real_sql sqlite-source
        ;;
    *)
        printf 'Usage: %s prepare | variant <name> <opt> [opt flag ...] | direct <name> <LLVM library directory> | integration <name> | real-data <name>\n' "$0" >&2
        exit 2
        ;;
esac
