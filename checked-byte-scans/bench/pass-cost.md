# Loop vectorizer compile cost on SQLite

This measurement runs LLVM's loop vectorizer on the complete SQLite amalgamation module immediately before loop vectorization in the ordinary O3 pipeline. Both toolchains received the same 6,046,776-byte bitcode input. The measured pass pipeline was `require<globals-aa>,function(loop-vectorize)` using the two shared libraries rebuilt at upstream `d79044f545fd3c332dcc5b283621ba84d77ced6e`.

Each observation ran in a fresh process pinned to CPU 8 and used no frontend work, code generation, output writing, or verifier passes. The process CPU and peak RSS measurements include opt startup, library loading, and bitcode loading. LLVM's `-time-passes` report also records CPU attributable to the loop vectorizer and loop access analysis. RSS is the peak for the whole opt process. The amd64 host was the same AMD EPYC 9V74 used for the runtime benchmarks.

## Reproduce

Prepare the LLVM input using the same pinned SQLite source and compiler flags as the other benchmarks. The runner can stop the O3 pipeline before loop vectorization and prepares the bitcode once outside the timed observations. It accepts already-prepared LLVM bitcode through `--prevector-bitcode`.

```bash
export BENCH_BUILD_DIR=/tmp/llvm-byteclass-bench
export BENCH_MARCH=x86-64-v3
./build.sh prepare
python3 pass_cost.py --opt /path/to/opt \
  --baseline-lib /path/to/baseline/lib --patched-lib /path/to/patched/lib \
  --frontend-bitcode "$BENCH_BUILD_DIR/$BENCH_MARCH/sqlite.input.bc" \
  --llvm-revision d79044f545fd3c332dcc5b283621ba84d77ced6e \
  --cpu 8 --pairs 15 --output pass-cost-results.json
```

Select an available and otherwise idle CPU when repeating the comparison on another machine. `pass-cost-results.json` records the input bitcode hash and all paired measurements.

Regenerating the pre-vectorization module from the prepared frontend bitcode with the final baseline reproduced the measured input's SHA-256 exactly.

## Results

| Metric | Baseline median | Patched median | Paired patched/baseline ratio and 95% bootstrap interval |
| --- | ---: | ---: | ---: |
| LoopVectorizePass CPU | 0.3288 s | 0.3455 s | 1.035 (0.854–1.218) |
| LoopAccessAnalysis CPU | 0.0011 s | 0.0010 s | 0.833 (0.818–0.909) |
| Whole opt process CPU | 1.545 s | 1.418 s | 0.925 (0.825–1.027) |
| Whole opt process peak RSS | 194,636 KiB | 194,272 KiB | 0.9993 (0.9980–1.0006) |

The 15 pairs did not show a clear CPU increase or peak RSS change. The loop vectorizer's interval still allows a material CPU change. LLVM reports LoopAccessAnalysis CPU to 0.1 ms here, so the apparent change represents very little CPU time and should not be extrapolated. These measurements isolate one pass pipeline on one module. They do not resolve the noisy full-compilation results.

An untimed run with `-verify-each` passed for both builds. Only the patched run reported vectorization of the SQLite `upper()` and `lower()` case-conversion loops, at width 32 and interleave count 4.
