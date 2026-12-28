# Rounded AVX2 scans with readable padding

This post-Loop Vectorize IR experiment uses the exact bounded Git and SQLite
JSONB kernels and their existing late-hit profile. It keeps the zero-length
and upper-bound guards and the original first-byte check. The vector loop
uses `(n + 31) & -32`. With the existing `n <= 4096` guard, the bound is
at most 4096. The loop has no scalar tail. The first lane in the frozen hit
mask must produce an absolute index strictly below the logical length before
the result can use it. This adds a lane calculation to Git's boolean exit.
The rounded-one variant also returns the no-hit result when the first-byte
check succeeds and the length is exactly one.

## Legality and verification

The driver allocates and initializes all 4096 bytes of each record. This
experiment did not test concurrent writes or changing object lifetimes.
A compiler transform must independently prove the full rounded extent is
live and dereferenceable at the added accesses. It must exclude observable
accesses and drop metadata that is invalid for the padding bytes. The
prototype drops TBAA on the widened load and freezes before classification.
The [LLVM language reference](https://llvm.org/docs/LangRef.html#parameter-attributes)
describes the scope of a dereferenceability guarantee. The
[LLVM atomics guide](https://llvm.org/docs/Atomics.html) explains how the
optimizer treats speculative non-atomic loads and undefined values.

The guard-page harness passed 16,386 cases per scanner on each of rounded,
rounded-one, and rounded with explicit IR poison in lanes outside the
logical length. It covers every length through 4096 with NUL in the padding,
no hits, and first/middle/last hits. Executing the explicit-poison variant
checks its compiled result for the toolchain's choices of frozen values.

## Code size and measurement

| Symbol text size | LLVM main | Tuned | Rounded | Rounded-one |
|---|---:|---:|---:|---:|
| Git bounded | 219 B | 218 B | 224 B | 224 B |
| JSONB bounded | 199 B | 262 B | 217 B | 219 B |

Main and tuned use the refreshed LLVM tip binaries from the width probe.
The rounded builds reuse the other tuned kernels and the same driver.
Matching digests verify full and timed results in every CPU 5 round.
Measurements use seven order-rotated rounds and calibrate each executable
to about 65 ms of process CPU time. The 2, 3 and 4-byte inputs use the
same generator and oracles as the prepared boundary records. The isolated
relink can change code layout relative to the full reference builds.

## Results

Paired median process CPU speedups are listed as **first hit / last hit /
no hit**. The [rounded runs](results.json) and [one-byte runs](one-byte-results.json)
include the raw points, verified digests and 95% bootstrap intervals.

| Bytes | Rounded vs main, Git | Rounded vs main, JSONB | Rounded vs tuned, Git | Rounded vs tuned, JSONB |
|---|---:|---:|---:|---:|
| 1 | 1.33× / — / 0.72× | 1.42× / — / 0.66× | 1.74× / — / 0.67× | 1.33× / — / 0.75× |
| 7 | 1.41× / 1.18× / 1.39× | 1.00× / 1.69× / 1.22× | 1.73× / 1.38× / 1.49× | 1.36× / 1.99× / 1.82× |
| 15 | 1.40× / 1.54× / 2.03× | 1.24× / 2.57× / 2.50× | 1.63× / 2.32× / 2.77× | 1.53× / 3.64× / 4.23× |
| 31 | 1.51× / 3.57× / 3.52× | 1.16× / 4.65× / 4.71× | 1.66× / 5.45× / 5.74× | 1.32× / 6.04× / 6.88× |
| 32 | 1.29× / 3.33× / 4.64× | 1.18× / 4.39× / 5.73× | 1.06× / 0.96× / 1.17× | 1.05× / 0.98× / 1.01× |
| 33 | 1.39× / 2.42× / 2.94× | 1.27× / 4.50× / 4.06× | 1.23× / 0.65× / 0.72× | 0.98× / 0.70× / 0.79× |
| 4096 | 1.16× / 11.35× / 11.98× | 1.09× / 17.60× / 19.19× | 1.19× / 1.05× / 0.97× | 0.94× / 1.06× / 0.98× |

Rounding removes the inherited slowdown at 31 bytes. A 33-byte input
uses two vector chunks instead of one chunk and a one-byte scalar tail.
At 33 bytes the rounded late/no-hit paths still beat main and run 21–35%
slower than tuned. At 4096 bytes the rounded late/no-hit paths are within 7%
of tuned.

| Bytes | Rounded-one vs main, Git | Rounded-one vs main, JSONB |
|---|---:|---:|
| 1 | 1.45× / — / 1.32× | 1.50× / — / 1.00× |
| 2 | 1.34× / 0.70× / 0.81× | 1.39× / 1.07× / 0.84× |
| 3 | 1.44× / 0.78× / 0.88× | 1.50× / 1.32× / 1.05× |
| 4 | 1.38× / 0.85× / 0.97× | 1.24× / 0.91× / 0.93× |
| 7 | 1.46× / 1.30× / 1.33× | 1.10× / 1.69× / 1.37× |
| 31 | 1.34× / 3.34× / 3.40× | 1.16× / 4.81× / 3.95× |
| 32 | 1.17× / 3.00× / 3.84× | 1.12× / 4.50× / 5.21× |
| 33 | 1.42× / 2.66× / 2.75× | 1.10× / 3.82× / 3.21× |
| 4096 | 1.30× / 12.18× / 11.43× | 1.17× / 15.92× / 18.19× |

The one-byte escape restores the no-hit path to 1.32× main for Git and
1.00× for JSONB while preserving first-hit gains. Several 2–4-byte Git
cases remain slower than main. The equality branch reduces 4096-byte
late/no-hit throughput versus the original rounded prototype in the
separate paired run. The middle-length gains justify investigating cases
where the full rounded extent can be proved readable at the new load.
The shortest cases and 33-byte crossover still need separate
profitability decisions.


## Reproduce

Use the same prepared scanner workspaces and LLVM 24 libraries as the
[width probe](../short-probe/README.md). Use an absolute scratch path for
`PADDED_PROBE_BUILD` so the links for the second run resolve correctly.

```sh
taskset -c 5 bash padded-probe/build.sh \
  "$EARLY_BENCH_BUILD" "$SHORT_PROBE_BUILD" "$TUNED_LLVM_LIB" \
  "$MAIN_LLVM_LIB" "$PADDED_PROBE_BUILD"
taskset -c 5 python3 padded-probe/run.py \
  "$CHECK_BENCH_BUILD" "$PADDED_PROBE_BUILD" padded-probe/results.json

taskset -c 5 bash padded-probe/build.sh \
  "$EARLY_BENCH_BUILD" "$SHORT_PROBE_BUILD" "$TUNED_LLVM_LIB" \
  "$MAIN_LLVM_LIB" "$PADDED_PROBE_BUILD/one" --one-byte
ln -sfn "$PADDED_PROBE_BUILD/rounded.scan" "$PADDED_PROBE_BUILD/one/rounded.scan"
ln -sfn "$PADDED_PROBE_BUILD/rounded.scan.o" "$PADDED_PROBE_BUILD/one/rounded.scan.o"
taskset -c 5 python3 padded-probe/run.py \
  "$CHECK_BENCH_BUILD" "$PADDED_PROBE_BUILD/one" padded-probe/one-byte-results.json --one-byte

taskset -c 5 bash padded-probe/check-padding.sh "$PADDED_PROBE_BUILD" "$TUNED_LLVM_LIB"
```
