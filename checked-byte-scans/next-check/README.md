# Two follow-ups to automatic byte classification

Both compiler changes are in the fork. Each starts from [checked scans](https://github.com/eyalr/llvm-project/commit/106ef78ff48e7bde385c6e4f52ed0878545c9e35). We measured them separately against [LLVM main at 06475276](https://github.com/llvm/llvm-project/commit/06475276a76032d5ad3a039ed5c1a23e1b4eea37). Speedups compare the reference CPU time with the candidate CPU time. Higher is faster. The measurements used one AMD EPYC 9V74 host running Linux with x86-64-v3 code generation at O3. Shared-host variation affects short cases and whole-command results.

## Fix for very short profiled scans

[Adaptive cutoff](https://github.com/eyalr/llvm-project/commit/0123ec831ed1b31b59229b15219623a64d07fc40) keeps up to four bytes scalar for an exit controlled by one integer comparison at a fixed vector width of at least 32. Compound predicates retain the two-byte cutoff because duplicating the JSONB exit test four times bloated the scalar path. The earlier proof that the padded vector is readable remains mandatory.

| Git blank-line scan with last-byte hit | Adaptive vs main | Adaptive vs earlier two-byte cutoff | Adaptive vs checked |
| --- | ---: | ---: | ---: |
| 3 bytes | 1.091× | 1.108× | 1.220× |
| 4 bytes | 1.085× | 0.957× | 1.173× |
| 5 bytes | 1.202× | 1.020× | 1.370× |
| 32 bytes | 2.982× | 0.985× | 0.859× |

The [17-pair repeat](../scan-tuning/adaptive-repeat-results.json) put the three-byte result at 1.054×–1.095× against main and 1.066×–1.206× against the old cutoff, using 95% paired bootstrap intervals. The four-byte interval against the old cutoff includes parity. On the 32-byte case the interval against checked scans is 0.726×–0.911×. The [full-vector exit probe](../git-hit-probe/README.md) put a branch before the first-set-bit calculation. It added 16 bytes and measured 0.985× against replay, with an interval spanning 1. We dropped it.

The late-trained executable has 3,461 bytes of `.text`, 48 more than the previous cutoff, 16 more than checked and 144 fewer than a blanket four-byte cutoff. The three-byte peak RSS medians were 776 KiB for both upstream and adaptive. The [mixed-profile Git holdout](../scan-tuning/README.md#mixed-git-holdout-calibration) had an unstable timing calibration. With the same number of calls on both sides the two workloads measured 1.004× and 1.009× against main. Both intervals are wide.

## Multi-flag classification

[Byte table predicates](https://github.com/eyalr/llvm-project/commit/5abe9df9217b7820f3b2a3315a8362483a3e716e) handle a constant 256-byte table with many possible outputs when the only user of the value or masked value asks whether it is zero. The transform first tries the existing numeric classification, then classifies the observed boolean. It preserves the range limit and the original table path for other uses. The cost comparison includes the eliminated operations and, where appropriate, the cost of assembling scalarized lookup results into a fixed vector.

Git's test for alphabetic or numeric characters illustrates the difference. The two flags have different values yet the loop only counts whether either is set. Folding the comparison alone left Git's eight-lane loop unchanged. Including the packing cost let LLVM emit vector byte loads and comparisons with a table lookup only in the scalar tail. An alternative that pairs ranges with a shared bit difference showed no consistent additional benefit.

| Scope | Observation |
| --- | --- |
| [Git v2.48.0 blame loop](../flag-bench/README.md) | 1.64×–2.31× faster than checked across three whole inputs. The extracted wrapper shrank from 1,024 to 736 bytes. Per-line intervals included parity. |
| [Fixed-work short inputs](../flag-bench/README.md#fixed-work-short-path-check) | Four-byte prefixes measured 0.893× and 0.915× in two link orders. The forward interval was below parity. The reverse interval included parity. This remains a possible regression even though both variants run scalar code there. |
| [Linked Git CLI](../git-blame/README.md) | `blame_entry_score` shrank from 1,181 to 770 bytes. Linked `.text` fell from 2,845,854 to 2,839,886 bytes. Git output matched for release snapshots and a controlled copy. |
| [Longer CLI repeat](../git-blame/timings-repeat.json) | CPU ratios of 1.033× and 1.006× against main were inconclusive. Peak RSS medians matched in each pair at 15,324 and 17,672 KiB. |
| [Bulk filter diagnostic](../flag-bench/selected-results.json) | A filter using the same Git table ran 9.71×–11.66× faster than checked on whole files. This is an isolated operation. |

For the CLI test, `llvm-link` put Git's unmodified `blame.c` and `ctype.c` in one module before optimization so LLVM could inspect the initializer. Other Git objects were common. Separate compilation without that visibility cannot take this path. The history contains five public release snapshots of five Git files and a controlled copy. Main and checked produced byte-identical Git binaries. Their timing variation in the first run is a useful noise control.

## Further opportunity in 64-bit counts

In the [forced-width experiment](../count-probe/README.md), LLVM selected four lanes for a 64-bit alphanumeric count. At eight lanes the same source ran 1.51×–1.70× faster on the three whole files. The function shrank from 674 to 386 bytes. No short case had an interval wholly below parity. At 32 lanes the gain grew to 2.65×–2.90× on whole files, with losses at 16 and 17 bytes. A useful next step is to evaluate eight lanes in the vectorizer cost model for these reductions. Wider choices need evidence of sufficiently long trips. Neither branch forces vector width.

## Application controls and compile cost

The [application hashes](application-sha256.txt) match between checked, packing and the range-pair variant for the complete SQLite amalgamation, cJSON, the extracted PHP case conversion and both SQL drivers. Compared with upstream, the [linked code sizes](application-size.tsv) differ by +640 bytes in the SQLite source driver, zero in cJSON and −976 bytes in the PHP harness. The earlier changes account for those differences.

We [repeated the SQLite query](sqlite-source-results.json) for 15 pairs using the newly built main and packing compilers. One row per file measured 1.168× (1.072–1.378), with peak RSS of 11,952 KiB on both sides. One row per line measured 1.083× (0.895–1.774), with peak RSS of 12,392 KiB on both sides. These compare the complete stack to main. The new predicate patch contributed no further gain on SQLite.

We also measured `opt` with a pre-vectorization SQLite module and `require<globals-aa>,function(loop-vectorize)`. Ratios here are **candidate cost divided by reference cost**, so lower is better. Each comparison used 15 pairs. The intervals give no clear evidence of a compiler CPU or peak memory change.

| Reference | LoopVectorizePass CPU | Process CPU | Peak RSS |
| --- | ---: | ---: | ---: |
| [Checked](compiler-vs-checked.json) | 0.931 (0.804–1.063) | 0.954 (0.896–1.010) | 1.0003 (0.9991–1.0008) |
| [Main](compiler-vs-main.json) | 0.924 (0.595–1.094) | 0.920 (0.791–1.134) | 0.9992 (0.9974–1.0001) |

## Validation

We used incremental LLVM 24 Release builds with assertions disabled, reusing unchanged components from snapshot `204332915b12`. We rebuilt the changed LLVM sources and dependencies for the comparison. Some timing runs used pilot builds. The fresh pinned builds reproduced all 25 scanner objects and executables across five IR profiles. Compare [matched hashes](matched-scan-hashes.json) with the [pilot](../scan-tuning/adaptive-build-hashes.json). For each profile, the freshly built packing and paired-range variants also matched checked. The [Git binaries](../git-blame/binary-validation.txt), [Git objects](../git-blame/object-validation.txt) and [isolated kernels](../flag-bench/current-smoke.json) were checked separately.

| Build | Targeted llvm-lit passes | Unsupported | Unexpected outcomes | Runtime comparisons |
| --- | ---: | ---: | ---: | ---: |
| [Adaptive](adaptive-lit.tsv) | 4,250 | 413 | 0 | 2,517,995 |
| [Packing](packing-lit.tsv) | 2,287 | 412 | 0 | 1,123,527 |
| [Range-pair probe](pair-lit.tsv) | 1,956 | 401 | 0 | 1,123,527 |

All three runs covered LoopVectorize, SandboxVectorizer, LoopAccessAnalysis and RISC-V GlobalISel. The two branch runs added LoopIdiom, VectorCombine, LoopDistribute, LoopVersioning, LoopVersioningLICM and LoopLoadElim. Adaptive also covered InstCombine, running `trunc-extractelement.ll` separately. See the [runtime logs](runtime.txt) for guard-page, aliasing, early-exit and byte-class checks. The fresh multi-flag smoke run passed 345,656 oracle calls across four builds. The forced-width probe passed 108,544 more across its four variants.

[VectorizeTests and SandboxVectorizerTests](unit.tsv) passed all 81 and 121 cases respectively for main, checked, adaptive and packing. We compiled the VPlan test objects against the matching upstream or fork headers because the fork adds an optional argument to an internal function. These follow-ups received targeted validation. The [full-suite record](../README.md#correctness-and-test-coverage) belongs to the earlier checked build.

## Reproduce

Start separate build trees at `06475276a76032d5ad3a039ed5c1a23e1b4eea37`. Use the [five primary picks and build instructions](../README.md#reproduce-from-a-clean-checkout) with that revision to obtain checked. Main uses no picks. The source branches preserve their original ancestry.

* For packing, fetch [simd/byte-table-predicates](https://github.com/eyalr/llvm-project/tree/simd/byte-table-predicates) and apply `5abe9df9217b7820f3b2a3315a8362483a3e716e` over checked.
* For adaptive, fetch [simd/rounded-byte-scans-experiment](https://github.com/eyalr/llvm-project/tree/simd/rounded-byte-scans-experiment) and apply `547d240351c7afeb9c8d571ce1833563789ce0a3`, `8bbbb4e8fc5f2c6264cb8742adb6491274f838c6`, `0b5ecaa325bcab688fedfbbe7a098859f44234d6` and `0123ec831ed1b31b59229b15219623a64d07fc40` over checked. Stop before the last commit to obtain the old two-byte cutoff.
* For the diagnostic variants apply just one of [flags](flags.patch), [folded cost](foldcost.patch) or [range pair](pair.patch) over checked. Apply [blanket cutoff](cutoff.patch) over the old two-byte cutoff.

The [scanner](../scan-tuning/README.md), [multi-flag](../flag-bench/README.md), [Git CLI](../git-blame/README.md) and [count](../count-probe/README.md) directories give input preparation and timing commands. In scanner reports `tuned` is checked, `tiny` is the old cutoff, `four` is the blanket cutoff and `candidate` in the adaptive files is the latest cutoff.

For application controls, set `PATH` to the matching Clang and LLVM tools. Set `BENCH_BUILD_DIR` to a scratch directory, each library variable to its LLVM shared library directory, and `CPU` to an available logical processor. Run the following from the parent of this directory.

```bash
export BENCH_BUILD_DIR
bash bench/build.sh prepare
for spec in "main=$MAIN_LIB" "checked=$CHECKED_LIB" "packing=$PACKING_LIB" "pair=$PAIR_LIB"
do
  name=${spec%%=*}
  bash bench/build.sh direct "$name" "${spec#*=}"
  bash bench/build.sh real-data "$name"
  bash bench/build.sh integration "$name"
done
python3 bench/run.py --build "$BENCH_BUILD_DIR/x86-64-v3" \
  --baseline main --patched packing --cpu "$CPU" --pairs 15 --target-ms 150 \
  --source-dir "$BENCH_BUILD_DIR/src/sqlite-8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0/src" \
  --output "$BENCH_BUILD_DIR/query.json"
python3 bench/pass_cost.py --opt "$(command -v opt)" --baseline-lib "$MAIN_LIB" \
  --patched-lib "$PACKING_LIB" --cpu "$CPU" --pairs 15 \
  --frontend-bitcode "$BENCH_BUILD_DIR/x86-64-v3/sqlite.input.bc" \
  --llvm-revision 06475276a76032d5ad3a039ed5c1a23e1b4eea37 \
  --output "$BENCH_BUILD_DIR/compiler.json"
```

Repeat the final command with `CHECKED_LIB` as the reference and a different output name for the incremental compile-cost comparison.
