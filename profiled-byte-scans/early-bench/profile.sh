#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build=${EARLY_BUILD_DIR:-/tmp/llvm-early-bench}
arch=${EARLY_MARCH:-x86-64-v3}
clang=${CLANG:-clang}
profdata=${LLVM_PROFDATA:-llvm-profdata}
profile_runtime=${LLVM_PROFILE_RUNTIME:?Set LLVM_PROFILE_RUNTIME to the Clang profile runtime archive}
kind=${EARLY_PROFILE_KIND:-source}
target_dir="$build/$arch"

if [[ $# != 4 ]]; then
    printf 'Usage: %s PROFILE upstream-lib existing-lib early-lib\n' "$0" >&2
    exit 2
fi

profile=$1
upstream=$2
existing=$3
early=$4
case "$profile" in
    first|late|real|real-all|real-distinct32|real-twitter|mixed) ;;
    *) printf 'Unknown training profile %s\n' "$profile" >&2; exit 2 ;;
esac

case "$kind" in
    source) label=$profile; generate=-fprofile-instr-generate ;;
    ir) label=$profile-ir; generate=-fprofile-generate ;;
    *) printf 'EARLY_PROFILE_KIND must be source or ir\n' >&2; exit 2 ;;
esac

profile_dir="$target_dir/profiles/$label"
mkdir -p "$profile_dir"
flags=(-O3 -gline-tables-only -DNDEBUG -fno-pic -fno-pie "-march=$arch")
original_ld=${LD_LIBRARY_PATH:-}

# All three final executables share this one instrumented trainer and profile.
LD_LIBRARY_PATH="$upstream:$original_ld" \
    "$clang" "${flags[@]}" "$generate" -c "$build/src/kernels.c" \
    -o "$profile_dir/train.o"
"$clang" -no-pie "$profile_dir/train.o" "$target_dir/scan.driver.o" \
    -Wl,-u,__llvm_profile_runtime "$profile_runtime" -o "$profile_dir/train"

training=()
train() {
    local scanner=$1 scope=$2 corpus=$3 iterations=$4
    local path="$profile_dir/$scanner-$scope-$corpus.profraw"
    LLVM_PROFILE_FILE="$path" \
        "$profile_dir/train" "$scanner-$scope" "$build/$corpus.records" "$iterations"
    training+=("$path")
}

for scanner in git json; do
    if [[ $scanner == git ]]; then real=git-apply-train; else real=json-citm-train; fi
    if [[ $scanner == json ]]; then
        case "$profile" in
            real-all) real=json-citm-all-train ;;
            real-distinct32) real=json-citm-all-train-atleast32 ;;
            real-twitter) real=json-twitter-train ;;
        esac
    fi
    for scope in bounded local; do
        case "$profile" in
            first) train "$scanner" "$scope" "$scanner-long-first" 16384 ;;
            late) train "$scanner" "$scope" "$scanner-long-last" 16384 ;;
            real|real-all|real-distinct32|real-twitter) train "$scanner" "$scope" "$real" 16384 ;;
            mixed)
                train "$scanner" "$scope" "$real" 12288
                train "$scanner" "$scope" "$scanner-long-first" 2048
                train "$scanner" "$scope" "$scanner-long-last" 2048
                ;;
        esac
    done
    case "$profile" in
        first) train "$scanner" fixed "$scanner-long-first" 16384 ;;
        late) train "$scanner" fixed "$scanner-long-last" 16384 ;;
        mixed)
            train "$scanner" fixed "$scanner-long-first" 8192
            train "$scanner" fixed "$scanner-long-last" 8192
            ;;
    esac
done

"$profdata" merge -o "$profile_dir/merged.profdata" "${training[@]}"
if [[ $kind == source ]]; then
    LD_LIBRARY_PATH="$upstream:$original_ld" \
        "$clang" "${flags[@]}" -fprofile-instr-use="$profile_dir/merged.profdata" \
        -Xclang -disable-llvm-passes -emit-llvm -c "$build/src/kernels.c" \
        -o "$profile_dir/profile.input.bc"

    export EARLY_SCAN_INPUT="$profile_dir/profile.input.bc"
    export LLVM_CODEGEN_LIB="${LLVM_CODEGEN_LIB:-$upstream}"
    "$here/build.sh" variant "upstream-$label" "$upstream" scan
    "$here/build.sh" variant "existing-$label" "$existing" scan
    "$here/build.sh" variant "early-$label" "$early" scan
else
    names=(upstream existing early)
    libraries=("$upstream" "$existing" "$early")
    for i in "${!names[@]}"; do
        prefix="$target_dir/${names[i]}-$label.scan"
        LD_LIBRARY_PATH="${libraries[i]}:$original_ld" \
            "$clang" "${flags[@]}" -fprofile-use="$profile_dir/merged.profdata" \
            -Rpass=loop-vectorize -Rpass-missed=loop-vectorize -c "$build/src/kernels.c" \
            -o "$prefix.o" 2>"$prefix.remarks.txt"
        "$clang" -no-pie "$prefix.o" "$target_dir/scan.driver.o" -o "$prefix"
    done
fi
