# Scalar first-byte checks before SIMD scanning

This experiment reuses the existing late-exit IR-PGO profile and the bounded Git
`ws_blank_line` and SQLite JSONB text scans. It does not change LLVM sources or
the benchmark library sources. Both experimental variants retain AVX2 VF32.

- **Peel** executes the first iteration in scalar code and starts the remaining
  loop at byte 1. LLVM's peeling pass clones the iteration and its exits. For
  SQLite, the experiment also rewrites the post-peel length test from `n == 1`
  to `n <= 1`. The entry already excludes zero, and the latter shape lets SCEV
  prove that the remaining loop's read range is safe.
- **Precheck** executes the same first-byte check and returns on a hit. After a
  miss, it starts the remaining loop at byte 0. The first byte may be read
  twice. This preserves the original minimum vector length of 32 bytes.

## Results

The harness uses CPU 7 on the AMD EPYC 9V74 host and verifies both complete
output digests and timed digests. Each comparison uses the same unmodified
driver and common object. Only the two extracted scan symbols differ. The
three comparisons use 11, 9, and 13 alternating-order pairs, respectively,
calibrated for about 100 ms of baseline process CPU time. Values are paired
median CPU speedups with 95% bootstrap intervals. A ratio above 1 favors the
variant.

| Workload | Peel vs vector-only | Precheck vs vector-only | Precheck vs upstream scalar |
|---|---:|---:|---:|
| Git, long first hit | 1.73× [1.49, 1.95] | 1.41× [1.01, 1.87] | 1.27× [1.22, 1.43] |
| Git, long late hit | 0.85× [0.82, 1.04] | 0.92× [0.44, 1.47] | 9.97× [9.71, 14.44] |
| Git, apply corpus | 1.13× [0.80, 1.16] | 1.11× [0.62, 1.32] | 1.13× [1.04, 1.21] |
| JSONB, long first hit | 1.95× [1.85, 2.13] | 1.87× [1.00, 2.15] | 1.31× [1.10, 1.44] |
| JSONB, long late hit | 0.90× [0.64, 1.08] | 1.31× [0.64, 1.57] | 15.39× [13.17, 16.60] |
| JSONB, CITM corpus | 0.25× [0.19, 0.28] | 0.96× [0.68, 1.26] | 3.60× [3.41, 4.02] |

| Function .text | Upstream scalar | Vector-only | Peel | Precheck |
|---|---:|---:|---:|---:|
| Git bounded | 219 B | 201 B | 236 B | 233 B |
| JSONB bounded | 199 B | 227 B | 313 B | 283 B |

Peeling raises the minimum vector input from 32 to 33 bytes. This sends 43 of
56 CITM records to scalar code because those records are exactly 32 bytes.
The precheck preserves vectorization for that group and closes the observed
first-hit gap against upstream for both measured scans. The intervals versus
vector-only code remain wide, and the precheck adds 32 B for Git and 56 B for
JSONB. The first-hit workload deliberately differs from the late-hit training
profile. These are results for two profiled kernels and one machine.

## Reproduction

Prepare the scanner harness and train the late IR-PGO profile with
[the existing benchmark scripts](../early-bench/). Put the matched Clang and
LLVM tools on `PATH`, then run:

```bash
early-peel/reproduce.sh "$EARLY_BUILD_DIR" "$UPSTREAM_LLVM_LIB" "$EARLY_LLVM_LIB"
```

The arguments identify the benchmark directory, the upstream LLVM shared
library directory and the early-exit LLVM shared library directory. The script
expects `x86-64-v3/profiles/late-ir/merged.profdata` and
`x86-64-v3/early-late-ir.scan.o` from the prepared benchmark. It writes a
temporary directory containing the original and transformed IR, objects,
executables and raw timing pairs. `PEEL_CPU`, `PEEL_PAIRS` and
`PEEL_TARGET_MS` override the measurement settings.

The script extracts each function just before Loop Vectorize and runs a
matched O3 pipeline suffix. It uses the existing peeling pass and makes two
checked textual IR changes for these exact dumps. It verifies the IR and
VPlan, checks VF32, and relinks extracted functions into the same driver.
There is no compiler rebuild or general-purpose IR rewrite.

A production follow-on could put a scalar precheck on the successful vector
dispatch edge so that inputs below the vector threshold keep the existing
scalar path. An initial implementation would need to restrict the exit to a
simple read-only header test, capture the original induction starts, and
clone its condition and required live-out values. It would need to update
the exit PHIs and dominance and loop analyses, preserve sanitizer restrictions,
and reject cases involving unsupported side effects or exit paths.
