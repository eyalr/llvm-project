# Standalone diagnostic for the 64-bit Git alphanumeric count

This experiment uses the existing `count` kernel, Git character table, and
ASCII oracle from `flag-bench`. It compares the normal width selection with
three diagnostic builds that pass `-mllvm -force-vector-width=8`, `16` or
`32` to Clang. It leaves the interleave choice to LLVM in every build.
Compilation uses `-O3 -march=x86-64-v3` and the current packing DSO. These
flags are for the experiment. No compiler changes are part of it.

## Reproduce

Run from the workspace with the existing LLVM tools, shared library, and
prepared input directories. Set these environment variables to their paths.

```bash
python3 count-probe/run.py \
  --tools "$LLVM_TOOLS" \
  --lib "$PACKING_DSO_DIR" \
  --inputs "$FLAG_INPUTS" \
  --git-src "$GIT_SOURCE" \
  --git-archive "$GIT_ARCHIVE" \
  --cpu 6 --trials 12 --period-ms 80
```

The runner verifies the Git v2.48.0 archive and staged source, builds
separate kernel objects in a temporary directory, and links them into the
shared benchmark driver. It checks the emitted vectorization remarks and
counts table references in each optimized IR function. The reported symbol
sizes exclude neighboring functions and alignment padding. The driver
checks the shared ASCII oracle over guard-page boundaries and real files.
The timing cases use complete Git `diff.c`, a Git patch fixture and Twitter
JSON, plus 2- to 65-byte prefixes of the patch.

The CPU-pinned driver rotates and reverses variant order, keeping iteration
counts equal inside each pair. Ratios compare process CPU time with the
normal-width build. Above 1 favors the forced width. The report lists the
median paired ratio and a conservative interval for that median. The
whole-file comparisons are the primary diagnostic. The short timings help
spot tradeoffs and are sensitive to code layout.

## Results

All 108,544 oracle calls passed. The timing file contains 576 samples in 144
equal-work trial groups. The measured DSO and corpus hashes are in
`results.json`.

| Build | VF / interleave | Count text | IR table references |
| --- | ---: | ---: | ---: |
| Normal | 4 / 4 | 674 B | 21 |
| Forced VF8 | 8 / 2 | 386 B | 1 |
| Forced VF16 | 16 / 2 | 450 B | 1 |
| Forced VF32 | 32 / 1 | 402 B | 1 |

Each forced width uses vector byte loads. Its one table reference belongs to
the scalar tail.

| Whole input | VF8 vs normal | VF16 vs normal | VF32 vs normal |
| --- | ---: | ---: | ---: |
| Git patch (13,093 bytes) | 1.51× [1.46, 1.59] | 2.26× [2.16, 2.37] | 2.65× [2.55, 2.74] |
| `diff.c` (208,833 bytes) | 1.52× [1.27, 1.85] | 2.19× [1.96, 2.97] | 2.74× [2.41, 3.41] |
| Twitter JSON (631,515 bytes) | 1.70× [1.28, 2.36] | 2.55× [1.40, 3.23] | 2.90× [2.42, 3.52] |

The 16- and 32-lane builds both regressed at 16 and 17 bytes. Their
median ratios were 0.75× and 0.71× at 16 bytes, and 0.74× and 0.71× at
17 bytes. Their median intervals were entirely below parity in those
four cases. The 8-lane build had four short-prefix intervals above parity
and none below, and produced the smallest symbol. That makes VF8 a useful
candidate for testing a targeted profitability change, with the wider
widths available to evaluate for long-trip-count profiles. This
forced-width experiment does not establish an automatic policy.
