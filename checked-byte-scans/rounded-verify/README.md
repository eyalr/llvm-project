# Rounded-scan differential test

Run with the LLVM 24 tools on the path, the prepared early scanner benchmark
directory, and a shared LLVM library with the experimental rounded mode.

```sh
taskset -c 5 bash rounded-verify/run.sh \
  "$EARLY_BENCH_BUILD" "$ROUNDED_LLVM_LIB" "$ROUNDED_VERIFY_BUILD"
```

The script compiles the original bounded Git and SQLite JSONB wrappers at
O3 for x86-64-v3 using their existing late IR-PGO profile and
`-enable-padded-byte-scans`. It requires the actual post-Loop Vectorize IR of
both functions to have a rounded VF32 bound, a padding exit, a lane
calculation, and a frozen byte vector from a wide load with only debug
metadata. It enables the IR, VPlan, dominator-tree, LoopInfo, LCSSA and SCEV
checks during compilation.

The executable compares the compiled wrappers with independent scalar
oracles. It tests the entire range of logical lengths from 0 through 4096,
the rejected length 4097, every byte value at active and padding positions
around vector boundaries, and deterministic random data and hit positions.
The readable scratch buffer ends immediately before a guard page. NUL in
every padding byte of the exhaustive length tests creates a false hit for
each scanner. The exercised IR comes from Clang's actual rounded
transformation. The test does not modify the source scanners or model
concurrent deallocation.

The refreshed rounded compiler passed all 32,514 cases per scanner.
