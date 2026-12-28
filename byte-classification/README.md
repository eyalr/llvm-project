# Automatic SIMD byte classification in LLVM

[Compiler change](https://github.com/eyalr/llvm-project/commit/b7b732ec9785af181a36706cfa8c051d02f16f52) · [Upstream baseline](https://github.com/llvm/llvm-project/commit/d79044f545fd3c332dcc5b283621ba84d77ced6e) · [Benchmark methods and raw results](bench/README.md) · [Compiler cost](bench/pass-cost.md) · [Differential checks](verify/README.md)

This branch adds reproduction material to the four-file compiler change. The implementation lives on `simd/byte-classification` in the same fork.

## When it helps

A loop indexes an immutable table with an unsigned byte. A lookup can encode two resulting values, a set of flags consumed through a mask, or a conditional XOR of the input. When one of the two classes can be expressed in at most three contiguous ranges, LLVM costs vector comparisons on the target. The chosen vector plan can replace per-lane table accesses with comparisons, masks and integer operations. The scalar path retains the original lookup. The optimization respects function-level size optimization. It does not extend a loop's read bounds.

The x86-64-v3 measurements ran on an AMD EPYC 9V74 with Clang at `-O3`. All application code kept its original interfaces. The PHP cases use extracted functions from 7.4.33. The AArch64 checks examine emitted code only.

| SQLite query | Median paired CPU speedup | 95% bootstrap interval | Median process peak RSS, KiB |
| --- | ---: | ---: | ---: |
| Search the SQLite source, one file per row | 1.40× | 1.25–1.53× | 11,952 → 11,952 |
| Search the same source, one line per row | 1.07× | 0.91–1.15× | 12,396 → 12,392 |
| Filter and aggregate mixed JSON log records | 1.01× | 0.91–1.16× | 2,596 → 2,596 |

The file and line queries used the same 7,732,847 bytes of source. The results suggest that amortizing vector setup and SQL overhead across more bytes matters. The smaller rows and the mixed query did not show clear speedups. In the primary driver, SQLite's executable text grew by 640 bytes and read-only data by 320 bytes. Focused comparisons with size optimization enabled produced identical optimized IR on the original SQLite case routines and a separate classifier at `-Os` and `-Oz`. The cJSON object was identical. The executable text for the two PHP functions and their driver shrank by 976 bytes.

## How the builds and tests were matched

The comparison used the same Linux LLVM 24 package snapshot (`204332915b12`) for unchanged compiler objects. Updated LLVM translation units were compiled from upstream sources and relinked in both builds. The candidate also included the two changed files from the compiler commit. After a new upstream DAG combiner change arrived, all three measured x86 library objects and executables were rebuilt for both variants. Their hashes matched the original timing runs. See [the hash comparisons](bench/latest-main-rebuild.json). Full compile CPU timings varied between rebuilds.

The release configuration had assertions disabled. The LLVM lit tests ran in groups. The results below count each test once and use the last observed outcome. Original upstream tests were unchanged. The build used upstream ARM and MIPS defaults and the upstream AIX assembly printer for the affected target suites. This removed differences introduced by the distribution build. Reruns also covered restored test inputs, tools loaded with the correct shared library, and a memory-intensive MC test run by itself.

## Regression suite

| LLVM lit outcome | Distinct tests |
| --- | ---: |
| Passed | 68,553 |
| Expected failure | 158 |
| Unsupported in this build | 2,163 |
| Unexpected results after reruns | 0 |
| Total | 70,874 |

The [lit results by directory](verify/llvm-lit.json) identify tests recovered in the final groups of runs. See the [GoogleTest results](verify/UNIT-RESULTS.md) for the separate C++ suites on the upstream and patched compilers. All 89 configured executables ran on each build, with 13,214 passes and 18 skips per build. The same five Support tests on both builds could not create local sockets in this environment. The [differential runner](verify/README.md) covers 238,336 additional cases, including page boundaries and overlapping buffers.

To repeat the LLVM checks from a regular release build with LLVM tests enabled, build the `check-llvm` target. For a quicker verification after building the test tools, run the two new tests from the checkout root.

```bash
build/bin/llvm-lit -sv \
  llvm/test/Transforms/LoopVectorize/X86/byte-classification.ll \
  llvm/test/Transforms/LoopVectorize/AArch64/byte-classification.ll
```
