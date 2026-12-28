# Full-vector hit exit probe

This experiment changes only the post-O3 IR of `git_blank_bounded` from the [adaptive late-trained compiler](../scan-tuning/README.md). On a vector hit, an additional branch checks whether the full 32-byte vector is in the logical input range. If so, the boolean scanner returns immediately. On a hit in a partially padded vector, the original lane and logical-length check still determines whether the hit is real. The original source, profile and LLVM implementation remain unchanged.

The unmodified replay and probe both use the same llc and driver. The replay has identical `.text` and `.rodata` to the direct-Clang adaptive executable, including the same linked Git disassembly and addresses. Its debug line table differs by four bytes. The probe passes the LLVM verifier. Its x86 assembly performs the comparison and branch before `tzcnt`, with `tzcnt` only on the partial-vector hit path. Git machine code grows by 16 B, from 229 to 245 B. The ELF file size is unchanged.

| Late-trained Git input | Probe / unmodified replay (95% interval) | Probe / tuned (95% interval) |
| --- | ---: | ---: |
| 31-byte late hit | 0.868× (0.801–1.109) | 4.402× (3.115–5.509) |
| 32-byte late hit | 0.985× (0.959–1.225) | 0.938× (0.813–1.139) |
| 33-byte no hit | 0.886× (0.639–1.019) | 0.862× (0.817–1.015) |
| 4,096-byte late hit | 0.752× (0.608–1.076) | 0.798× (0.641–1.188) |

The branch did not establish a speedup on the 32-byte late-hit target. The 4,096-byte late-hit median also fell versus replay, with an interval that includes parity. All 76 paired rounds matched full and timed digests. The [build hashes](build-hashes.json) and [raw timing results](results.json) record the observations.

## Reproduce

Supply the same restored scanner source, late IR profile, driver and records as the adaptive experiment. Use the adaptive DSO for Clang and the compatible unmodified upstream DSO for llc. Run from the same workspace if comparing debug hashes.

```bash
EARLY=/path/to/early-bench-build
BUILD=/path/to/probe-build
RECORDS=/path/to/staged-records
LLVM_ADAPTIVE=/path/to/adaptive-lib
LLVM_UPSTREAM=/path/to/up-lib
TUNED=/path/to/tuned-late-ir.scan
PROFILE="$EARLY/x86-64-v3/profiles/late-ir/merged.profdata"
mkdir -p "$BUILD"

LD_LIBRARY_PATH="$LLVM_ADAPTIVE:${LD_LIBRARY_PATH:-}" clang -O3 -gline-tables-only -DNDEBUG \
    -fno-pic -fno-pie -march=x86-64-v3 -fprofile-use="$PROFILE" -emit-llvm -S \
    "$EARLY/src/kernels.c" -o "$BUILD/base.ll"
python3 git-hit-probe/rewrite.py "$BUILD/base.ll" "$BUILD/probe.ll"
opt -passes=verify -disable-output "$BUILD/probe.ll"
for mode in base probe; do
    LD_LIBRARY_PATH="$LLVM_UPSTREAM:${LD_LIBRARY_PATH:-}" llc -O3 -filetype=obj \
        "$BUILD/$mode.ll" -o "$BUILD/$mode.scan.o"
    clang -no-pie "$BUILD/$mode.scan.o" "$EARLY/x86-64-v3/scan.driver.o" -o "$BUILD/$mode.scan"
done

python3 scan-tuning/pilot.py --records "$RECORDS" --profile late-ir --merged-profile "$PROFILE" \
    --variant "replay=$BUILD/base.scan" --variant "probe=$BUILD/probe.scan" \
    --variant "tuned=$TUNED" --baseline replay --control tuned --cpu 8 --pairs 19 --target-ms 125 \
    --only git-bounded:git-n31-last --only git-bounded:git-n32-last \
    --only git-bounded:git-n33-none --only git-bounded:git-long-last --output git-hit-probe/results.json
```
