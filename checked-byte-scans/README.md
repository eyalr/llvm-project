# Automatic SIMD byte classification in LLVM

## Automatic eight-lane counts

[Compiler change](https://github.com/eyalr/llvm-project/commit/3d2c0a795c4028ae39dfbdfb585650fe91c2905b) · [Results, verification and reproduction](eight-verify/README.md) · [Natural line lengths](eight-lines/README.md)

The compiler now considers eight lanes for eligible 64-bit counts. On [LLVM d1929c33](https://github.com/llvm/llvm-project/commit/d1929c33734a1adefdb8427f0bf9e29cc213f001), the tested count function shrank from 674 to 578 bytes and ran 1.61×–1.88× as fast as main on whole inputs. The first per-line comparison measured 1.15×–1.27× speedups over 23,440 real lines. Standalone peak RSS differed by at most one 4 KiB page.

The four-lane cleanup removes the extra scalar work in the first prototype. Some fixed-length calls still regressed, especially at 4 and 8 bytes. The separate padded-scanner experiments remain outside this compiler branch. The LLVM suite on [06475276](https://github.com/llvm/llvm-project/commit/06475276a76032d5ad3a039ed5c1a23e1b4eea37) recorded no unexpected lit results. The same five socket unit tests failed with permission errors on main and the candidate.

## Earlier byte classification changes

[Compiler branch](https://github.com/eyalr/llvm-project/tree/simd/checked-byte-scans) · [Benchmarks and reproduction](check-bench/README.md) · [Compiler cost](check-compiler/README.md) · [Runtime verification](check-verify/README.md)

**[Earlier results and reproduction](next-check/README.md)** compare two follow-ups with [LLVM 06475276](https://github.com/llvm/llvm-project/commit/06475276a76032d5ad3a039ed5c1a23e1b4eea37). They are independent branches off the [checked compiler](https://github.com/eyalr/llvm-project/commit/106ef78ff48e7bde385c6e4f52ed0878545c9e35).

* [Multi-flag byte predicates](https://github.com/eyalr/llvm-project/commit/5abe9df9217b7820f3b2a3315a8362483a3e716e) replace indexed lookups when only the zero test of the result matters. The [Git blame loop](flag-bench/README.md) ran 1.64×–2.31× faster on whole files. [Linked Git](git-blame/README.md) saved 5,968 bytes of machine code with the table visible across two translation units. Whole-command CPU results were inconclusive and very short inputs remain a risk.
* [Adaptive short scans](https://github.com/eyalr/llvm-project/commit/0123ec831ed1b31b59229b15219623a64d07fc40) brought the three-byte last-hit case above main at 1.09×. The [32-byte Git last hit](scan-tuning/README.md) still trails checked scans, so the rounded loop remains experimental.
* [Wider alphanumeric counts](count-probe/README.md) were initially an experiment with compiler flags. Eight lanes improved long inputs and produced the smallest code in this test.

The full LLVM suite and original measurements below describe the checked compiler. The [earlier short-scan experiments](#short-scans-and-mask-reuse) document how the three-byte regression arose. See the [eight-lane report](eight-verify/README.md) for the updated tests.

## Complete SQL queries and full traversal

On [LLVM main at 91ad302a](https://github.com/llvm/llvm-project/commit/91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b), the automatic transformation sped up a real SQLite query that runs `instr(lower(body), 'sqlite3_malloc')`. Each compiler built the unchanged SQLite amalgamation. The input was 7,732,847 bytes of SQLite source. Both builds and an independent oracle found the same 59 matching files and 193 matching lines. The case conversion comes from the [first compiler patch](https://github.com/eyalr/llvm-project/commit/b7b732ec9785af181a36706cfa8c051d02f16f52). The newer early-exit changes preserve that gain.

| Query | Speedup vs main and 95% interval | Median peak RSS in KiB, main → fork |
| --- | ---: | ---: |
| [One row per file, 149 rows](tip-validation/full/source-query-results.json) | 1.305× (1.248–1.409) | 11,952 → 11,952 |
| [One row per line, 227,045 rows](tip-validation/full/source-query-results.json) | 1.080× (1.057–1.152) | 12,392 → 12,392 |
| [Mixed generated SQL, 768 rows](tip-validation/full/mixed-query-results.json) | 1.130× (0.998–1.159) | 2,596 → 2,600 |

The linked source-search executable grew by 640 bytes of code and 288 bytes of read-only data. The fresh file result confirms the [earlier run](bench/source-query-results.json). The earlier line-search interval included parity. The mixed query remains inconclusive. The [PHP controls](tip-validation/full/control-results.json) measured 13.34× for lowercase with copying and 10.72× for in-place lowercase on plain ASCII. Those are isolated PHP 7.4.33 routines. The cJSON object and executable were identical across compilers. See the [fresh measurements and reproduction steps](tip-validation/full/README.md) and [rebuild hashes](tip-validation/full/rebuild-hashes.json).

## Profiled byte scans

**The main new result is a 3.03× speedup over the earlier SIMD compiler in an extracted SQLite JSONB scanner that copies into a local array.** The test used 82 held-out records of length 32–55, with 30 distinct strings and no strings shared with training. With a profile covering all string lengths, the three compilers produced the same executable. The complete SQLite JSONB validation API also showed no clear end-to-end change.

## Compiler changes

1. [First-byte check](https://github.com/eyalr/llvm-project/commit/f16793dedf5cf65c83019207f9625ddee57d2b61). A late-hit profile can be a poor predictor of how a scan will start on new data. On the vector path LLVM can test the scalar first byte before setting up SIMD. If it continues, the vector loop starts at its original index, keeping a full vector at 32 bytes on this target. The check is limited to cheap, read-only, two-block scan headers with supported instructions. It preserves exit values and excludes freeze, observable loads, size-optimized functions and unsupported plans.
2. [Merged bounds](https://github.com/eyalr/llvm-project/commit/f8de9bea1b9ccce1ba3dde8fac7946e1f9bc35e2). Paths produced by specializing a memcpy can establish a readable range without a single obvious loop guard. When a profiled byte classifier has exactly one outstanding source load, LLVM can use path-sensitive range information at the preheader. It requires a stable nonzero count, a zero-based unit-stride byte index and a buffer provably readable over the whole inferred interval. A profile alone never establishes memory safety.
3. [Require a recorded early exit for the first-byte check](https://github.com/eyalr/llvm-project/commit/106ef78ff48e7bde385c6e4f52ed0878545c9e35). The first build slowed the bounded CITM and Twitter scans by doing an extra check that never succeeded during training. The final change omits the check when the early-exit edge has zero weight. The SIMD loop and its exit remain. The [profile evidence](check-crossover/profile-weights.json) shows why the average loop length alone was a poor discriminator.

## Measured output on AMD EPYC 9V74

Values above 1× mean less process CPU time per operation. Parent refers to [9fe45e8](https://github.com/eyalr/llvm-project/commit/9fe45e895922ef5fabaaea11b29797e16ac1a874) built with the same upstream changes. Intervals are paired bootstrap 95% intervals. Peak RSS is the median per process, in KiB. The size columns compare the complete linked benchmark executable against upstream and include all scanner functions in that build. A positive number means the section grew. Rows sharing one binary share its size change.

| Input and profile | Speedup vs main (95% interval) | Speedup vs parent (95% interval) | RSS main → final | Δ .text | Δ .rodata |
| --- | ---: | ---: | ---: | ---: | ---: |
| [CITM local buffer, ≥32-byte training and test](check-bench/tuned-real-distinct32-ir-results.json) | 3.08× (3.04–3.12) | 3.03× (2.96–3.21) | 980 → 980 | +48 B | +144 B |
| [CITM bounded array, same profile and test](check-bench/tuned-real-distinct32-ir-results.json) | 3.59× (3.23–3.62) | 1.00× (0.96–1.04) | 980 → 980 | +48 B | +144 B |
| [CITM local buffer, all lengths](check-bench/final-real-all-ir-results.json) | Identical ELF | Identical ELF | 2,068 → 2,068 | 0 B | 0 B |
| [Git patch lines, bounded array](check-bench/tuned-real-ir-results.json) | 0.84× (0.77–1.14) | 0.99× (0.92–1.07) | 1,932 → 1,932 | 0 B | +144 B |
| [Twitter strings, bounded array](check-bench/tuned-real-twitter-ir-results.json) | 6.53× (6.01–7.12) | Identical ELF | 668 → 668 | +48 B | +144 B |
| [Full SQLite, CITM, no profile](check-bench/tuned-sqlite-upstream-repeat-results.json) | 1.02× (0.99–1.05) | Identical ELF | 3,184 → 3,184 | +640 B | +288 B |
| [Full SQLite, held-out CITM, IR PGO](check-bench/tuned-sqlite-mixed-ir-results.json) | Identical ELF | Identical ELF | 1,988 → 1,988 | 0 B | 0 B |

The wrapper measurements use the original Git or SQLite loop body. The local-buffer measurement includes the checked copy into a 4,096-byte stack array. The bounded wrapper exposes the same readable extent through a C static array parameter. The full SQLite measurement runs prepared `json_valid(?1,8)` calls against an unchanged amalgamation. In the unprofiled full application the previous branch already accounted for all size differences. The final and parent binaries were identical with and without IR PGO.

The distinct CITM experiment used 103 unique training values and 30 unique test values. All-length training used 204 unique training values and 52 unique test values, with 353 test records. The older occurrence split shared 49 of its 56 test records with training. Its [results](check-bench/tuned-real-ir-results.json) serve as a diagnostic only. The Twitter holdout contains only five distinct strings. The 320 Git records come from held-out patch fixtures and can repeat common lines. Bootstrap intervals measure timing variability on these fixed inputs. They do not estimate variation across applications.

## Profile mismatches and remaining regressions

| Controlled workload trained on late hits | Speedup vs main | Speedup vs parent |
| --- | ---: | ---: |
| [Git, 4,096 bytes, first hit](check-bench/final-late-long-results.json) | 1.06× (0.70–1.35) | 1.54× (1.09–1.77) |
| [JSONB, 4,096 bytes, first hit](check-bench/final-late-long-results.json) | 1.28× (1.04–1.45) | 2.20× (1.75–2.49) |
| [Git, 31 bytes, last hit](check-bench/tuned-n31-late-upstream-repeat-results.json) | 0.68× | 1.31× |
| [JSONB, 31 bytes, last hit](check-bench/tuned-n31-late-upstream-repeat-results.json) | 0.71× | 1.08× |
| [Git, 32 bytes, last hit](check-bench/repeat-single-vector-results.json) | 3.48× | 0.96× |
| [Git, 33 bytes, last hit](check-bench/repeat-single-vector-results.json) | 2.93× | 0.91× |
| [JSONB, 32 bytes, no hit](check-bench/repeat-single-vector-results.json) | 5.03× | 0.89× |

The new check runs only on the vector edge. With long-scan training, both SIMD compilers retain a one-byte scalar loop below 32 bytes. Upstream unrolls Git eight ways and JSONB four ways on the 31-byte test. [Removing the runtime-unroll restriction](check-probes/README.md) left Git unchanged and grew the JSONB function from 262 to 432 bytes. [Checking for two full vectors at runtime](check-crossover/README.md) lost about half the 32-byte first-hit throughput and did not reliably recover the Git late-hit cost. Neither experiment is in the compiler. A no-hit profile also omits the precheck if future data turns out to hit immediately.

The late-trained scanner executable contains 400 additional bytes of code and 272 additional bytes of read-only data vs main. The extra check accounts for 96 additional code bytes vs the parent across that executable. The late-trained Git and JSONB bounded functions grew by 17 and 35 bytes respectively vs the parent. In the distinct CITM build the local JSONB function grew by 9 bytes vs the parent and the bounded function was unchanged.

The [128-bit vector experiment](short-probe/README.md) reduced the threshold to 16 bytes. It still lost to upstream on Git at 31 bytes and retained only 37–52% of the 256-bit throughput at 4,096 bytes. [Forcing two or four scalar iterations](short-unroll/README.md) failed to recover the full 31-byte deficit and increased the two symbol sizes by about 33% or 65%. Both changes were rejected.

## Build and measurement details

The upstream comparison was pinned to [llvm/llvm-project at c0d4a97f](https://github.com/llvm/llvm-project/commit/c0d4a97f991185906495e98afd967911d9efbd83). The fork retains the original branch ancestry. Its first two patches start at [d79044f](https://github.com/llvm/llvm-project/commit/d79044f545fd3c332dcc5b283621ba84d77ced6e). For the measurements and full test run, the feature patches were applied over the pinned upstream changes. These are incremental LLVM 24 release builds with assertions disabled. They reuse unchanged components of snapshot `204332915b12`. Changed LLVM translation units were rebuilt, including the RISC-V selector and updated floating-point analysis sources. This is a local Linux x86-64 test. Arm validation covers compilation and machine verification only.

| LLVM build | Shared library SHA-256 |
| --- | --- |
| Upstream | `09e63dbfde74d9d0ba3620c90cf2d5d9099148bd1301098bd0b0b68d0753e9b1` |
| Parent | `b6f4e5d2ff36c5276188eab3a17bcada41d239a558b94b537a0fb21a07464e10` |
| Initial first-byte and bounds build | `0e7f26d39b96785792d1687fd491e17a2d8c100274c1c6ba59db3d63a2eab7ca` |
| Final | `858db6bf7d4d809cce8c9aa0258645ea588b7e35e05e7e58bb57a79a56b665dd` |

The benchmark uses O3, x86-64-v3, shared training profiles and the same upstream code generator. [Object and executable hashes](check-bench/tuned-scanner-hashes.json) show that the last tuning change left the no-profile, first-hit, late-hit, mixed and all-length scanner modes byte-identical to the previous measurement build. We used the timed runs from those exact binaries, rebuilt and timed the three changed scanner modes, and tested both complete SQLite builds. The runner times identical executables once per round. Independent programs rotate order, including an alternating schedule for two distinct executables. [Compiler-side measurements](check-compiler/README.md) are separate from the runtime results.

## Correctness and test coverage

The final compiler passed 1,123,527 runtime comparisons. The [first-byte and merged-bounds harness](check-verify/README.md) covers 79,620 cases including live-outs, guard pages and the end of the readable range. The [early-exit harness](early-verify/run.sh) covers 805,571 cases across six byte classes. The [full traversal and alias harness](verify/run.sh) covers 238,336 AVX2, AVX-512 and overlap cases.

The complete LLVM regression suite had [70,879 distinct tests](check-verify/llvm-lit.json), with 68,558 passes, 158 expected failures, 2,163 unsupported and zero unexpected outcomes. The [coverage comparison](check-verify/lit-coverage.json) found all 70,876 prior statuses unchanged and three new passes. Tests were run with llvm-lit in groups because the available scratch filesystem could not hold all test inputs and outputs together. Three tests killed under memory pressure passed when rerun individually. One register-allocation test timed out when the split left its AMDGPU input unstaged. Restoring that fixture resolved it. All four reruns used the same final compiler. The aggregate includes each test once.

All [89 LLVM unit-test executables](check-verify/UNIT-RESULTS.md) ran. There were 13,214 passes, 18 skips and five failures. The five `raw_socket_streamTest` cases returned `Operation not permitted` on this host. Replaying the exact tests against upstream, the parent and the final LLVM libraries produced the same five failures in each. The full per-suite totals match the prior run. The OpenMP test translation unit that initially ran out of memory compiled on a serial retry, and all 1,623 frontend unit tests passed.

## Recheck against newer main

Upstream advanced [three commits](https://github.com/llvm/llvm-project/compare/c0d4a97f991185906495e98afd967911d9efbd83...91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b) during the full test run. We pinned [91ad302a](https://github.com/llvm/llvm-project/commit/91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b) for a final comparison. The changes affect the RISC-V and common GlobalISel legalizers, the separate Sandbox Vectorizer and llvm-profgen. We verified all 17 changed files against upstream, rebuilt the affected objects and relinked all three LLVM libraries. To reproduce, use the same cherry-picks below on that newer base and follow the [artifact comparison instructions](tip-validation/README.md).

Every [scanner](tip-validation/scan-hashes.json) and [SQLite](tip-validation/sqlite-hashes.json) object and executable matched its corresponding timed build byte for byte. That covers eight scanner configurations and two complete SQLite configurations for each of upstream, the previous fork and the final fork. The CPU and memory figures above come from the original runs of those identical executables. Input profiles were held fixed. Compiler CPU and RSS were measured only on the earlier base.

The newer build passed the same 1,123,527 runtime comparisons, all [295 targeted unit tests](tip-validation/unit.md) and the following targeted llvm-lit rerun. The full run above remains tied to `c0d4a97f`.

| LLVM test directory | Pass | Expected failure | Unsupported |
| --- | ---: | ---: | ---: |
| Transforms/LoopVectorize | 1,239 | 0 | 393 |
| Transforms/SandboxVectorizer | 39 | 0 | 3 |
| CodeGen/RISCV/GlobalISel | 569 | 0 | 2 |
| tools/llvm-profgen | 75 | 1 | 5 |
| **Total** | **1,922** | **1** | **403** |

All 2,322 previously covered results matched. Four new tests passed, covering an atomic NAND operation, two atomic and volatile vectorizer cases and [indirect tail-call profiles](tip-validation/profgen.md). The existing RISC-V `legalizer-info-validation.mir` needs assertions and remained unsupported in this release build. We ran its two non-debug FileCheck commands separately for RV32 and RV64. Both passed. The two debug-only commands remain untested.

## Short scans and mask reuse

### Changes tested separately

All measurements in this section use the same upstream changes through `91ad302a`. The reports call the checked compiler at `106ef78` “tuned” or “current”. There are two related experiments.

* [Rounding the final vector](https://github.com/eyalr/llvm-project/commit/547d240351c7afeb9c8d571ce1833563789ce0a3) lets a narrow set of profiled scans read a complete vector when the trip count falls short of a vector boundary. LLVM must prove the rounded extent is readable, restrict the address and loop shape, and prove the arithmetic safe. It freezes the loaded bytes, drops metadata that would make unwarranted promises about padding and checks that the first hit is inside the logical input. A hit in padding follows the no-match exit. See the [initial IR probe](padded-probe/README.md), [compiler measurements](rounded-bench/README.md) and [guard-page tests](rounded-verify/README.md).
* [Reusing the mask](https://github.com/eyalr/llvm-project/commit/8bbbb4e8fc5f2c6264cb8742adb6491274f838c6) lets InstCombine find the first matching byte from an existing scalar bitcast of a fixed vector of predicates. It checks the data layout, legal integer width, dominance and absence of poison at the use, and preserves the zero-input behavior. On these AVX2 scans the result uses `vpmovmskb` and `tzcnt`. This saved 48 bytes in the bounded Git function and 51 bytes in JSONB relative to rounding alone. We also built the [standalone fold](https://github.com/eyalr/llvm-project/commit/36115581fc9c780736f1e3f41f283efb005fd0d8) directly on checked scans. See the [mask probe](mask-probe/README.md), [two compiler builds](mask-bench/README.md) and [scalar oracle](mask-verify/README.md).

The combined variant slowed two-byte Git inputs. The [two-byte cutoff commit](https://github.com/eyalr/llvm-project/commit/0b5ecaa325bcab688fedfbbe7a098859f44234d6) keeps up to two bytes scalar. After a first-byte test this leaves at most one more byte to classify. This version is confined to [simd/rounded-byte-scans-experiment](https://github.com/eyalr/llvm-project/tree/simd/rounded-byte-scans-experiment).

### What improved and what still regressed

The [two-byte cutoff comparison](tiny-bench/README.md) covers 58 late-trained controlled cases and 10 mixed-profile holdouts. The rows below use the 25-pair confirmation for two and three bytes and the initial seven paired rounds for the longer controls. Each speedup compares the two-byte-cutoff build with the specified reference. Intervals are paired 95% bootstrap estimates on fixed inputs. The short initial runs were noisy and the intervals do not adjust for testing multiple cases.

| Late-hit training, bounded scanner | Speedup vs main | Speedup vs checked scans | Median peak RSS in KiB, main → experiment |
| --- | ---: | ---: | ---: |
| [Git, 2 bytes, last hit](tiny-bench/threshold-repeat-results.json) | 0.93× (0.76–1.06) | 1.17× (1.02–1.30) | 780 → 780 |
| [Git, 2 bytes, no hit](tiny-bench/threshold-repeat-results.json) | 1.04× (0.94–1.12) | 1.01× (0.94–1.24) | 776 → 780 |
| [Git, 3 bytes, last hit](tiny-bench/three-byte-repeat-results.json) | 0.88× (0.84–0.93) | 1.02× (0.94–1.09) | 780 → 780 |
| [Git, 31 bytes, last hit](tiny-bench/late-results.json) | 4.50× (3.06–5.31) | 4.62× (4.56–5.09) | 776 → 776 |
| [JSONB, 31 bytes, last hit](tiny-bench/late-results.json) | 4.67× (3.93–7.22) | 6.00× (5.45–9.01) | 776 → 780 |
| [Git, 32 bytes, last hit](tiny-bench/late-results.json) | 2.16× (1.94–3.91) | 0.54× (0.51–0.72) | 776 → 776 |
| [JSONB, 33 bytes, no hit](tiny-bench/late-results.json) | 3.61× (3.00–4.09) | 0.68× (0.63–0.79) | 776 → 780 |

The 31-byte results reverse the losses in the primary build. The three-byte Git loss against main persisted on repetition in this build. The [adaptive cutoff](scan-tuning/README.md) subsequently reversed it. Several 32- and 33-byte controls lost to checked scans even though they beat main. The late-trained executable contains 3,413 bytes of code and 1,343 bytes of read-only data, up 368 and 240 bytes vs main, respectively. Both sections are 32 bytes smaller than in checked scans. These controls measure the extracted functions, with the hit position chosen deliberately. They do not estimate whole-program Git or SQLite speedups.

The same [full SQLite objects and executables](tiny-bench/sqlite-hashes.json) came out of all three mask builds. We [repeated the SQL search](mask-sql/README.md) with the combined compiler. One row per file retained a 1.27× speedup vs main (1.14–1.34). The per-line result was inconclusive at 1.00× (0.87–1.16). The mask change saved 64 bytes of code and 32 bytes of read-only data vs checked scans. No further whole-query speedup was established. In the [query planner test](sql-order/README.md), the changed function shrank by 54 bytes. All eight query plans matched. The 40-term prefix test reached the changed instructions and its confidence interval included parity. Some short queries varied even though they did not reach the changed instructions.

### Validation and reproduction of the experiments

The two-byte cutoff compiler passed 2,517,995 runtime comparisons. These include the three primary harnesses above, 65,028 guarded rounded-scan checks and 1,329,440 comparisons with the scalar mask oracle. [Targeted llvm-lit results](tiny-bench/llvm-lit.md) cover LoopVectorize, InstCombine, SandboxVectorizer, RISC-V GlobalISel and llvm-profgen. There were 3,886 passes, 404 unsupported, one expected failure and zero unexpected results. The large `trunc-extractelement.ll` test ran on its own. The standalone mask build had 4,290 targeted results because it omits the padded-loop test. These experimental builds received targeted testing only. The complete suite figures above apply to the primary branch.

For the experiments start with the five primary commits listed below applied over `91ad302a`. Fetch the two branches from the fork. For the rounded series cherry-pick `547d240351c7afeb9c8d571ce1833563789ce0a3`, `8bbbb4e8fc5f2c6264cb8742adb6491274f838c6` and `0b5ecaa325bcab688fedfbbe7a098859f44234d6` in that order. Stop after each pick to reproduce the intermediate builds. For the standalone mask build start at the same five-commit primary state and cherry-pick only `36115581fc9c780736f1e3f41f283efb005fd0d8` from [simd/reuse-byte-mask-experiment](https://github.com/eyalr/llvm-project/tree/simd/reuse-byte-mask-experiment).

The mask probe uses the first rounded compiler, before the fold. To generate its two reference inputs, put that build's tools and library on the path and use the [same prepared training data](check-bench/README.md). Run the commands below in Bash, then follow [the probe instructions](mask-probe/README.md).

```bash
mkdir -p "$ROUND_LOGS"
profile="$EARLY_BENCH_BUILD/x86-64-v3/profiles/late-ir/merged.profdata"
flags=(-O3 -march=x86-64-v3 -gline-tables-only -fno-discard-value-names
       -fno-pic -fno-pie -DNDEBUG -fprofile-use="$profile"
       -mllvm -enable-padded-byte-scans)
clang "${flags[@]}" -emit-llvm -S "$EARLY_BENCH_BUILD/src/kernels.c" -o "$ROUND_LOGS/smoke.ll"
clang "${flags[@]}" -c "$EARLY_BENCH_BUILD/src/kernels.c" -o "$ROUND_LOGS/probe.o"
```

## Reproduce from a clean checkout

The compiler-only branch is `simd/checked-byte-scans`. To reproduce the matched base, start with upstream `c0d4a97f`, fetch the fork branch, then cherry-pick the commits below in order. Stop after the second pick for the parent build. Upstream itself needs no picks.

```bash
git fetch https://github.com/eyalr/llvm-project.git simd/checked-byte-scans
git cherry-pick b7b732ec9785af181a36706cfa8c051d02f16f52 \
  9fe45e895922ef5fabaaea11b29797e16ac1a874 \
  f16793dedf5cf65c83019207f9625ddee57d2b61 \
  f8de9bea1b9ccce1ba3dde8fac7946e1f9bc35e2 \
  106ef78ff48e7bde385c6e4f52ed0878545c9e35
cmake -G Ninja -S llvm -B build -DCMAKE_BUILD_TYPE=Release \
  -DLLVM_ENABLE_PROJECTS=clang -DLLVM_INCLUDE_TESTS=ON \
  -DLLVM_BUILD_LLVM_DYLIB=ON -DLLVM_LINK_LLVM_DYLIB=ON
ninja -C build clang check-llvm
```

Use a separate build tree for each compiler. The conventional command above runs the LLVM suite. Test counts can differ with enabled targets, host capabilities, tool versions and optional dependencies. The measurements here cover LLVM core, with Clang as the frontend for benchmarks. The other monorepo projects have separate suites.

From the evidence directory, pass the final build's absolute bin directory to the three runtime checks.

```bash
CHECK_VECTORIZATION=1 ./check-verify/run.sh "$LLVM_BIN"
./early-verify/run.sh "$LLVM_BIN"
./verify/run.sh "$LLVM_BIN" all
```

The last command needs AVX2 and AVX-512BW/VL. Use its `auto` mode for a narrower host. Follow the [benchmark setup](check-bench/README.md) to build the scanner and full application with the same training profiles and driver.
