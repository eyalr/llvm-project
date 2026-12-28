# Profile evidence for the first-byte check

[Branch weights](profile-weights.json) come from the exact pre-Loop Vectorize
IR of the bounded and local scanners. The pairs below are early exit and
continuation weights. For each workload the bounded and local functions have
the same pair.

| Late or real PGO input | Git early exit / continue | JSONB early exit / continue | JSONB latch trip estimate |
|---|---:|---:|---:|
| CITM distinct lengths at or above 32 | 13,261 / 22,177 | 0 / 554,383 | 33 |
| Original real corpus split | 13,261 / 22,177 | 0 / 563,256 | 34 |
| Twitter real corpus split | 13,261 / 22,177 | 0 / 5,402,185 | 328 |
| Late-hit training | 16,416 / 67,223,520 | 16,416 / 67,223,520 | unavailable |
| Mixed training | 14,135 / 8,534,255 | 4,160 / 8,941,910 | 715 |

The profiled Git real-corpus loops did not qualify for the original SIMD
transform. The three JSONB real-corpus loops did, and training recorded no
early exits in them. The nonzero early exit gate preserves SIMD and omits the
scalar precheck on those profiles. Late and mixed training still enable the
check. In the same complete scanner module, the nonzero gate removes 23 to 39
bytes from the affected JSONB symbols. The [object hashes and symbol
sizes](symbol-sizes.json) show identical late- and mixed-profile objects.
The latch-based estimate alone misses the distinction. Twitter averages
328 iterations, while the controlled late tests exit on iteration 4096 through
the byte condition and never take the latch exit.

A considered runtime alternative kept the original VF32 minimum and put the
precheck behind a second length guard. Inputs of 32 to 63 bytes would branch
directly to the vector preheader, and inputs of 64 bytes or longer would run
the precheck. This changes only the entry path, so it adds a comparison and a
branch to all vector-length calls. It also gives up the first-byte fast path
on the one-vector inputs. The profile gate avoids both that runtime cost and
the added check's code size for no-exit training. It leaves the possible
one-vector regression for calls that differ from late-exit training.

## Reproduce

Use the LLVM 24 tools on the path, the tested compiler's shared library, and
the prepared scanner workspace. Save the pre-vectorization IR for each of the
five exact IR-PGO profiles, then extract the two branches per scanner with the
parser.

```sh
export LD_LIBRARY_PATH="$CHECK_LLVM_LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
mkdir -p "$DUMPS"
for profile in real-distinct32-ir real-ir real-twitter-ir late-ir mixed-ir; do
  clang -O3 -march=x86-64-v3 -gline-tables-only -fno-discard-value-names \
    -fno-pic -fno-pie -DNDEBUG -emit-llvm -S \
    -fprofile-use="$EARLY_BENCH_BUILD/x86-64-v3/profiles/$profile/merged.profdata" \
    -mllvm -filter-print-funcs=git_blank_bounded,git_blank_local,jsonb_text_bounded,jsonb_text_local \
    -mllvm -print-before=loop-vectorize -mllvm -print-module-scope \
    "$EARLY_BENCH_BUILD/src/kernels.c" -o /dev/null 2>"$DUMPS/$profile.dump"
done
python3 check-crossover/profile-weights.py "$DUMPS"
```

## Runtime threshold probe

The experiment edits the two late-profile functions just after Loop Vectorize,
runs the common O3 suffix, and links all three versions with the same original
driver and common kernel object. The control and both experimental scans
retain VF32. Disassembly shows a separate compare with 64 on the vector
path, with the original 32-byte dispatch on all three builds.

| Symbol text size | Previous SIMD | First-byte check | Two-vector threshold |
|---|---:|---:|---:|
| Git bounded | 201 B | 218 B | 218 B |
| JSONB bounded | 227 B | 262 B | 259 B |

The CPU probe pins to CPU 5 and uses seven order-rotated rounds targeting
65 ms of previous-SIMD process CPU time per case. It checks both the complete
and timed digests in every round. The same prepared boundary inputs are used
for 31, 32 and 33 bytes. The 64-byte inputs use the same generator and oracles.
The 4096-byte inputs are the prepared late-profile fixture shapes. All variants
use the same iteration count per case.

Paired median speedups and 95% bootstrap intervals are shown below. Values above
1 favor the named variant. The [raw timings](runtime-results.json) also cover
31, 33 and 64 bytes.

| Kernel | Bytes | Hit | First-byte vs previous | Two-vector vs previous | Two-vector vs first-byte |
|---|---:|---|---:|---:|---:|
| Git | 32 | first | 1.87× [1.21, 2.22] | 1.05× [0.59, 1.37] | 0.54× [0.48, 0.75] |
| Git | 32 | last | 0.85× [0.71, 1.07] | 0.84× [0.70, 1.18] | 0.87× [0.78, 1.40] |
| Git | 4096 | first | 1.71× [1.59, 1.74] | 1.46× [1.41, 1.55] | 0.89× [0.84, 0.92] |
| Git | 4096 | last | 1.16× [1.14, 1.26] | 1.18× [1.12, 1.23] | 1.02× [0.97, 1.06] |
| JSONB | 32 | first | 1.83× [1.50, 1.93] | 0.91× [0.78, 1.00] | 0.52× [0.41, 0.58] |
| JSONB | 32 | last | 0.82× [0.63, 1.35] | 1.02× [0.88, 1.27] | 1.40× [1.16, 1.55] |
| JSONB | 4096 | first | 1.85× [1.29, 2.18] | 1.32× [1.24, 1.72] | 0.83× [0.67, 1.01] |
| JSONB | 4096 | last | 1.08× [1.01, 1.13] | 1.02× [1.00, 1.04] | 0.98× [0.89, 1.01] |

The runtime threshold did not recover the Git 32-byte late-hit slowdown. SQLite
JSONB had better 32-byte late-hit timings, but the threshold traded away most
of the first-hit speedup at both 32 and 33 bytes for both kernels. Long first hits
still benefited versus the previous SIMD version and were slower than the
current check. These are short microbenchmark runs on one host with separate
kernel objects, and alignment and code layout can differ from the complete
binary. Keep the compile-time nonzero-profile gate without this runtime
threshold.

Run the build and timing steps with the inputs above and the existing first-byte
benchmark directory. Use the previous SIMD, first-byte-check, and shared code
generation compiler libraries. The script saves all raw points, checksums,
symbol sizes, and paired median CPU speedups with bootstrap intervals.

```sh
taskset -c 5 bash check-crossover/build.sh \
  "$EARLY_BENCH_BUILD" "$CHECK_BENCH_BUILD" "$PARENT_LLVM_LIB" \
  "$CHECK_LLVM_LIB" "$CODEGEN_LLVM_LIB" "$PROBE_OUTPUT"
taskset -c 5 python3 check-crossover/run.py \
  "$CHECK_BENCH_BUILD" "$PROBE_OUTPUT" check-crossover/runtime-results.json
```
