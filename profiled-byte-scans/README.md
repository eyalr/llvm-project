# Profile-guided SIMD scans in LLVM

[Compiler commit](https://github.com/eyalr/llvm-project/commit/9fe45e895922ef5fabaaea11b29797e16ac1a874) · [Workloads and reproduction](early-bench/README.md) · [Compiler cost](bench/README.md) · [Correctness checks](early-verify/README.md) · [First-byte experiment](early-peel/README.md)

## Where it helps

LLVM can use byte comparisons in a read-only scan that exits on the first matching character. Two conditions matter. LLVM must prove that the input bytes it reads are accessible, and the original exit branch must have weights supporting a full vector of work. For the selected cases on this x86-64-v3 host the vector loop checked 32 bytes at a time. It preserves the earliest matching index. The scalar remainder still uses the original table.

The change builds on [the existing table classifier](https://github.com/eyalr/llvm-project/commit/b7b732ec9785af181a36706cfa8c051d02f16f52). It permits an indexed load from a known constant table to be considered during planning. Every deferred load must be replaced and must disappear from the vector plan. The transform never treats the index as proof of a safe speculative memory read. A same-byte exception such as the apostrophe check in SQLite can be combined with table membership to expose a small number of ranges.

## Results on the AMD EPYC 9V74

The speedups compare median paired **process CPU time** for the same input and profile. Values above 1× mean less CPU time. Each scanner is an extraction of upstream code called from a small benchmark wrapper. The bounded case supplies a readable 4,096-byte C array contract and checks the length. The local case includes copying into an ordinary local buffer. The complete SQLite rows use an unchanged amalgamation through prepared SQL statements.

| Profile and workload | Speedup over main, 95% bootstrap interval | Speedup over previous patch | Median peak RSS in KiB, main → candidate | Linked code and read-only data change from main |
| --- | ---: | ---: | ---: | ---: |
| [CITM, all eligible lengths, 353 held-out records](early-bench/pgo-citm-all-lengths-results.json) | Identical binary | Identical binary | 2,068 → 2,068 | 0 B |
| [CITM, 32 bytes or longer, 82 held-out records, bounded](early-bench/pgo-citm-distinct32-results.json) | 4.05× (3.44–5.79) | 3.96× | 976 → 980 | +32 B text, +144 B rodata |
| [Twitter sample, bounded](early-bench/pgo-twitter-results.json) | 6.01× (5.31–6.52) | 6.51× | 672 → 668 | +48 B text, +144 B rodata |
| [Twitter sample, local buffer](early-bench/pgo-twitter-results.json) | 4.33× (3.55–5.29) | 4.60× | 672 → 672 | Same executable as bounded |
| [Git blank-line scanner, genuine patch training and test lines](early-bench/pgo-results-real-ir.json) | Identical function code | Identical function code | 1,932 → 1,932 | Function unchanged |
| [Mixed training and mixed Git inputs, bounded](early-bench/pgo-mixed-heldout-results.json) | 7.65× (5.43–9.70) | 7.76× | 2,708 → 2,706 | +272 B text, +272 B rodata |
| [Mixed training and mixed JSONB inputs, bounded](early-bench/pgo-mixed-heldout-results.json) | 14.83× (11.65–17.29) | 14.32× | 2,704 → 2,708 | Same executable as mixed Git |
| [SQLite, profiled json_valid on held-out CITM](early-bench/sqlite-pgo-results.json) | Identical binary | Identical binary | 1,984 → 1,984 | 0 B |
| [SQLite, unprofiled json_valid on CITM](early-bench/sqlite-no-profile-results.json) | 1.05× (0.98–1.36) | Identical binary | 3,184 → 3,184 | +640 B text, +288 B rodata from the previous patch |

The two CITM rows and the Twitter rows separate training and evaluation by distinct string value. Only five different Twitter texts appear in the test set. The longer CITM split deliberately restricts both training and evaluation to a length bucket. The earlier occurrence-based split in the raw results repeats string values between training and evaluation. The speedups for the mixed workloads depend on the input mix. Three quarters of calls use held-out records, one eighth stop at the first byte of a 4 KiB buffer, and one eighth stop at the last byte. Long scans dominate the bytes examined.

Linked section changes are for the whole benchmark executable built with that profile. Several functions share it. The longer CITM binary stayed at 22,568 bytes on disk. The Twitter binary grew by 8 bytes to 22,520. The complete IR-profiled SQLite executable stayed at 2,172,608 bytes, with 820,290 bytes of text and 73,921 bytes of read-only data.

## Limits and regressions

The [unprofiled scanner](early-bench/no-profile-results.json) and the [first-hit trained scanner](early-bench/pgo-results-first-ir.json) produced identical machine code in all three builds. The real catalogue profile across all eligible lengths also produced no change. The complete SQLite API control did not benefit from this extension.

A stale or unrepresentative profile can still make performance worse. With [late-hit training](early-bench/pgo-results-late-ir.json), immediate hits measured 0.65× for Git and 0.76× for JSONB versus upstream, or about 54% and 32% more CPU respectively. The same trained builds reached 10.40× and 14.54× when the hit was at the end. There is also a code-size cost for profiled loops. Functions compiled for size are excluded.

The [scalar precheck study](early-peel/README.md) is a separate IR experiment. It suggests that checking byte zero before entering the vector loop can reduce sensitivity to the input distribution. A compiler implementation would need to reconstruct the original early-exit values safely. Peeling one iteration unconditionally made many 32-byte inputs lose vectorization.

## Baseline and build

The comparison used upstream [d79044f](https://github.com/llvm/llvm-project/commit/d79044f545fd3c332dcc5b283621ba84d77ced6e) at the start of this work. [b7b732e](https://github.com/eyalr/llvm-project/commit/b7b732ec9785af181a36706cfa8c051d02f16f52) is one commit ahead of that baseline. [9fe45e8](https://github.com/eyalr/llvm-project/commit/9fe45e895922ef5fabaaea11b29797e16ac1a874) adds the profiled scans. The production branch is `simd/profiled-byte-scans`. This branch adds the benchmark and validation material.

These are incremental release builds with assertions disabled. They reused unchanged LLVM 24 snapshot objects at `204332915b12` and rebuilt the affected LLVM translation units using the pinned sources. All three builds used matching backend and target defaults. The changes for the two experimental branches were compiled and linked separately. The [workload notes](early-bench/README.md) record the hashes of the three LLVM libraries used for timings. All performance measurements are local CPU results on x86-64 Linux. The Arm checks validate emitted IR and assembly only.

During the run, [52b6355](https://github.com/llvm/llvm-project/commit/52b6355dcf66a6c866ab4f657e629326c1789211) advanced LLVM libc and RISC-V GlobalISel. We regenerated the RISC-V selection tables and rebuilt the changed backend on both sides. The Linux host uses its system libc. The new RISC-V tests passed on RV32 and RV64 in each refreshed build. The updated x86-64 compilers reproduced all 20 measured objects and all 20 executables byte for byte, across eight scanner profiles and two SQLite configurations for each compiler. The timings above are the original paired runs. The hash comparison checks that the newer revision generates those same binaries. [Rebuild procedure](early-bench/rebuild-verification.md) · [Upstream SQLite hashes](early-bench/rebuild-latest-upstream-sqlite-mixed-ir.json) · [Candidate SQLite hashes](early-bench/rebuild-latest-early-sqlite-mixed-ir.json). All mode comparisons are under `early-bench/rebuild-latest-*.json`.

## Validation

Full LLVM release testing used the pinned build of the production commit. The two new lit tests passed, and every prior test retained its outcome. Each test was counted once using its final result. Two jobs were killed during concurrent testing under memory pressure. Both passed when rerun separately. The [lit summary](early-verify/llvm-lit.json) includes the paths and a breakdown by directory.

| LLVM lit outcome | Tests |
| --- | ---: |
| Passed | 68,555 |
| Expected failures | 158 |
| Unsupported on this build | 2,163 |
| Unexpected results | 0 |
| Total | 70,876 |

All 89 CMake GoogleTest executables ran with the final library or the matching static objects. There were 13,214 passes, 18 skips, and five failures in `raw_socket_streamTest` from the host denying socket operations. The five cases also failed on upstream and the previous patch. The final pass, skip and failure counts matched the previous branch in every executable. See [unit results](early-verify/UNIT-RESULTS.md) and the [earlier comparison with upstream](https://github.com/eyalr/llvm-project/blob/8f6ffda5791f979434e343e728883348f61a25b0/byte-classification/verify/UNIT-RESULTS.md).

The [early-exit runtime harness](early-verify/README.md) passed 805,571 comparisons on both the previous and final builds. The refreshed candidate repeated those checks and passed 238,336 cases in the [original classifier harness](https://github.com/eyalr/llvm-project/tree/8f6ffda5791f979434e343e728883348f61a25b0/byte-classification/verify). The newer revision received the targeted checks and binary comparisons described here. The full lit and unit sweeps were on the pinned revision.

To rerun the LLVM suite from a conventional build with tests enabled, use `ninja -C build check-llvm`. The focused tests can also be run from the checkout root.

```bash
build/bin/llvm-lit -sv \
  llvm/test/Transforms/LoopVectorize/X86/early-exit-byte-classification.ll \
  llvm/test/Transforms/LoopVectorize/AArch64/early-exit-byte-classification.ll
```
