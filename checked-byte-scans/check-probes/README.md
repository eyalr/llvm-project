# Scalar fallback unrolling

The first-byte check runs after the minimum vector trip count check succeeds.
Both the previous SIMD compiler and the first-byte variant use a one-byte
scalar loop for inputs shorter than 32 bytes in the two AVX2 scanner kernels.
With the same late IR-PGO profile, upstream uses scalar runtime unrolling by
eight for Git and by four for SQLite JSONB. This accounts for most of the
instruction-count difference on a 31-byte late hit or input with no hit.

The probe extracts each bounded scanner after Loop Vectorize. It removes the
`llvm.loop.unroll.runtime.disable` marker from only the scalar latch in the
comparison, runs the rest of the O3 function pipeline in both cases, and emits
x86-64-v3 objects. The two inputs have the same vector loop, first-byte check
and branch weights.

| Kernel | Original text size | Allow scalar runtime unroll | Effect |
|---|---:|---:|---|
| Git whitespace | 218 B | 218 B | One byte per scalar iteration |
| SQLite JSONB text | 262 B | 432 B | Scalar runtime unroll factor of four |

These are symbol sizes from the extracted objects. The probe does not time
either object. The metadata change adds 170 B to SQLite and does not recover
Git's runtime-unrolled loop.

## Reproduce

Use the LLVM 24 tools on the path, the compiler library with the first-byte
transformation, and the source and late profile from the scanner benchmark.
The output directory holds scratch IR, objects and the JSON result.

```sh
python3 check-probes/scalar-unroll.py "$CHECK_LLVM_LIB" \
  "$EARLY_BENCH_BUILD/src/kernels.c" \
  "$EARLY_BENCH_BUILD/x86-64-v3/profiles/late-ir/merged.profdata" \
  "$PROBE_OUTPUT"
```
