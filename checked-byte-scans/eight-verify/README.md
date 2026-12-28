# Automatic eight-lane selection for 64-bit counts

[Compiler commit](https://github.com/eyalr/llvm-project/commit/3d2c0a795c4028ae39dfbdfb585650fe91c2905b) · [Patch on the multi-flag branch](eight-tail.patch) · [Count benchmark](../eight-bench/README.md) · [Runtime verifier](../eight-runtime/README.md)

## What changed

A 64-bit accumulator ordinarily limits a 256-bit vector to four lanes. On the tested target that left an indexed byte-table load for every input byte. The cost model now considers eight lanes when it finds one read-only, single-block count with a consecutive input and an eligible constant table. The addition must count the zero or nonzero result of a byte test, optionally masked. The target must allow the reduction split into two vector parts. The wider plan must remove the lookup, pass the ordinary checks and win the cost comparison. Explicit user controls remain available.

On Haswell the main loop processes two groups of eight bytes at a time. It keeps 64-bit accumulators throughout. The four-lane cleanup loop starts at four bytes, and the main loop starts at 16. This removes the extra scalar iterations in the [first prototype](eight.patch) at lengths such as 7, 15 and 31. It leaves at most three scalar iterations. The four-lane cleanup still uses the table.

## Matched comparisons

The benchmark compiles unmodified Git classification data into a 64-bit alphanumeric counter. It scans the entire Git patch, Git's `diff.c`, and Twitter JSON. The driver measures the count function separately from file I/O. These ratios are reference process CPU time divided by candidate time. Larger is faster. The host was a shared AMD EPYC 9V74 using x86-64-v3, with each timing series pinned to a logical CPU. The intervals are descriptive and unadjusted for multiple tests. Code position and other host activity affected the measurements.

The primary comparison and full LLVM suite used [06475276](https://github.com/llvm/llvm-project/commit/06475276a76032d5ad3a039ed5c1a23e1b4eea37), the upstream snapshot at the start of testing. The five-way run used 30 balanced trials, a 60 ms calibration target on main, three million calls per short sample and 285,210 successful oracle calls. No vectorization flags were supplied.

| Input | vs main | vs checked | vs multi-flag | vs adaptive |
| --- | ---: | ---: | ---: | ---: |
| Git patch, 13,093 bytes | 1.475× | 1.524× | 1.532× | 1.406× |
| Git diff.c, 208,833 bytes | 1.437× | 1.689× | 1.849× | 1.658× |
| Twitter JSON, 631,515 bytes | 1.529× | 1.381× | 1.369× | 1.531× |

The main comparison intervals were 1.234–1.610×, 1.200–2.432× and 1.130–2.005× in table order. The Twitter interval versus the multi-flag parent included parity at 0.805–2.101×. [Summary](all-branches/results.json) · [Raw timings](all-branches/timing.tsv)

| Build | Count function | Git score function | Object text | Linked text | Standalone peak RSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Main | 674 B | 1,024 B | 4,608 B | 8,736 B | 1,148 KiB |
| Checked | 674 B | 1,024 B | 4,608 B | 8,736 B | 1,152 KiB |
| Multi-flag | 674 B | 736 B | 3,008 B | 7,136 B | 1,148 KiB |
| Adaptive | 674 B | 1,024 B | 4,608 B | 8,736 B | 1,152 KiB |
| Eight-lane | 578 B | 736 B | 2,912 B | 7,040 B | 1,152 KiB |

The count saves 96 bytes, or 14.2%, over both main and the parent. The other object-level savings were already in the multi-flag branch. The executable measurements include the count-only benchmark driver. All pre-relocation baseline count function hashes match one another. All standalone RSS values were within one 4 KiB page. In [separate per-input processes](../eight-bench/final-rss/results.json) candidate and main respectively used 688 and 692 KiB, 768 and 768 KiB, and 1,152 and 1,152 KiB. There is no demonstrated memory improvement.

### Rebuild after upstream moved

Upstream advanced two commits to [d1929c33](https://github.com/llvm/llvm-project/commit/d1929c33734a1adefdb8427f0bf9e29cc213f001) during testing. I rebuilt the new suffix-array implementation, outliner, generated code-generation options and VPlan construction, then linked all five variants on top of that snapshot. I applied the VPlan change to both the upstream and fork sources. The compiler branch retains its original ancestry. [Library hashes](latest-llvm-sha256.txt)

The matched [30-trial repeat](latest-count/results.json) again used 285,210 oracle calls and 2,700 timing samples. [Raw timings](latest-count/timing.tsv)

| Input | vs main, interval | vs checked | vs multi-flag | vs adaptive |
| --- | ---: | ---: | ---: | ---: |
| Git patch | 1.613× (1.345–1.758) | 1.368× | 1.597× | 1.500× |
| Git diff.c | 1.646× (1.401–1.778) | 1.740× | 1.745× | 1.692× |
| Twitter JSON | 1.884× (1.349–2.294) | 1.540× | 1.504× | 1.732× |

All five variants reproduced their earlier count and Git score symbol hashes, plus identical text sizes. The spread between timing runs is measurement variation. The count branch's standalone RSS was 1,152 KiB versus 1,148 KiB for main and 1,152 KiB for its parent. The [five additional application executables](latest-app-sha256.txt) and their objects for both main and the count branch matched their respective earlier builds. The short prefixes remain a concern. At four and eight bytes the median speedups versus main were 0.822× (0.754–0.997) and 0.909× (0.809–0.965). Against the multi-flag parent the 4-, 8-, 9- and 15-byte cases all had intervals below parity.

### Real line lengths

I ran the same 64-bit counter on all 23,440 LF-delimited records, preserving the order and bytes in each corpus. Of these, 4,533 records had 1–15 bytes. Lengths 4, 7, 9 and 15 occurred 199, 131, 448 and 103 times. Each of two link orders used 30 trials and 117,200 scalar-oracle comparisons. [Harness](../eight-lines/README.md) · [Normal order](../eight-lines/results/results.json) · [Reversed order](../eight-lines/reverse/results.json)

| Records | vs main | vs main, reverse | vs multi-flag | vs multi-flag, reverse |
| --- | ---: | ---: | ---: | ---: |
| Git patch, all 567 | 1.152× | 1.156× | 1.204× | 1.204× |
| Git diff.c, all 7,391 | 1.274× | 1.212× | 1.345× | 1.236× |
| Twitter JSON, all 15,482 | 1.199× | 1.367× | 1.157× | 1.364× |
| Git patch, short | 1.101× | 0.974× | 1.176× | 0.986× |
| Git diff.c, short | 1.058× | 1.054× | 1.226× | 1.034× |
| Twitter JSON, short | 1.009× | 0.944× | 0.758× | 0.931× |

All three complete line sets had intervals above parity versus main in the first run. The reversed Twitter interval included parity (0.843–1.820×). The two short Git patch intervals versus main were 1.025–1.237× and 0.903–1.053×. All other short-set intervals versus main included parity. The Twitter short-set interval versus the parent was 0.664–1.146× in the first link order and 0.679–1.092× in reverse. Every 16+ byte subset had an interval above parity versus main in both orders.

## Short inputs and decisions

The remaining differences vary with code placement. The main and multi-flag count functions have the same bytes before relocation. The two baselines and the candidate use the same four-lane loop instructions for 4–15 bytes. The candidate moves that loop from offset 0x200 to 0x1a0. Matching function entry addresses leaves a 32-byte change in the loop position modulo a 64-byte cache line.

* The five-way driver measured four bytes at 0.827× (0.571–0.916) versus main. Other short sizes had no interval wholly below parity versus main in that run.
* [36 paired trials](layout-repeat/count-layout-results.json) at four matched function addresses used ten million calls per sample. At 7 bytes and offset 16 the candidate measured 0.870× (0.677–0.964) versus main and 0.864× (0.623–0.954) versus the multi-flag parent. The earlier 15-byte loss at offset 32 did not repeat. [Raw timings](layout-repeat/count-layout-timing.tsv)
* [48 paired trials](layout-confirm/count-layout-results.json) with six million calls per sample again found a 7-byte loss at offset 16 versus the parent at 0.836× (0.681–0.898). The same length at offset 48 measured 1.206× (1.087–1.256). At 15 bytes and offset 16 the candidate measured 0.886× (0.790–0.993) versus main. At 4 bytes and offset 32 it measured 1.260× (1.107–1.643). The offset dependence makes a blanket regression-free claim unjustified. [Raw timings](layout-confirm/count-layout-timing.tsv)

I kept three alternatives out of the compiler branch.

* [One group of eight per iteration](eight-small.patch) saves another 96 bytes. It switches to its main loop at 8 bytes. Its 15-byte results were weaker in both original placement tests, and it lost at 33 bytes versus the selected version. The [32-trial repeat](small-layout/count-layout-results.json) improved 8-byte counts at several addresses but measured 0.801× (0.696–0.986) versus main at 15 bytes and offset 0. [Raw timings](small-layout/count-layout-timing.tsv) · [Size and timing details](../eight-bench/README.md)
* [Signed range comparisons](four.patch) can fold the sign-bit flip into the subtraction and replace four indexed lookups with a single contiguous load. The count stayed at 578 bytes. All four direct FileCheck commands and the [guarded verifier](four-runtime.json) passed. [20 paired trials](four-paired/results.json) showed losses at 4 and 9 bytes versus main. The [first layout trial](four-layout/count-layout-results.json) was inconclusive for short inputs. The [48-trial confirmation](layout-confirm/count-layout-results.json) still showed a loss at 7 bytes and offset 16. [Shared-driver samples](four-paired/timing.tsv) · [Layout samples](four-layout/count-layout-timing.tsv)
* The [remaining-count](boundary.patch) and [floor](floor.patch) versions of the separate padded scanner passed 65,028 guard-page comparisons each. The first hurt long scans. The second regressed both long scans and 31- and 32-byte late hits. See the [experiments](../boundary-bench/README.md). The published count branch uses checked scans. All [five profiled scan objects and executables](scan-hashes.json) matched checked scans exactly. The 32-byte regression on the separate adaptive branch remains open.

## Applications and compiler costs

On the primary comparison the five linked SQLite, cJSON and PHP test programs and their objects matched the multi-flag parent byte for byte. The Git v2.48.0 executable linking the combined blame and classification translation units also matched that parent. This counter change adds no measured whole-program gain to those builds. The Git score loop uses a 32-bit counter. [Application hashes](app-sha256.txt) · [Git hashes](git-sha256.txt) · [Application sizes](app-size.tsv) in bytes, ordered by program name, text, read-only data and file size.

* The [SQLite source queries](sqlite-source.json) search 7,732,847 bytes in 149 files. With one row per file, the median ratio versus main was 1.605× (1.115–2.358). With one row per line, it was 1.151× (0.933–1.382). The respective peak RSS medians were 11,952 and 12,392 KiB on both compilers' outputs. The [mixed query](sqlite-mixed.json) measured 1.031× (0.757–1.197). These gains over main are inherited.
* [45 additional cases](app-controls.json) used 11 pairs per case. The only interval below parity was short cJSON parsing at 0.890×. Those binaries have identical SHA-256 hashes. An [isolated 41-pair repeat](cjson-control.json) measured 1.028× (0.847–1.189). The 45 median peak RSS differences were at most 4 KiB in either direction. Versus main, SQLite text grew by 640 bytes, PHP text shrank by 976 bytes and cJSON text was unchanged. The parent has the same sizes.

The following ratios divide candidate cost by baseline cost, so smaller is better. Each comparison timed 15 alternating pairs of `opt` on pre-vectorization SQLite bitcode. This measures the pass pipeline and process overhead. A full Clang compilation includes many other passes.

| Reference | Vectorizer CPU | Process CPU | Peak RSS |
| --- | ---: | ---: | ---: |
| [Main](compiler-vs-main.json) | 0.998 (0.921–1.616) | 1.125 (0.852–1.339) | 0.9954 (0.9932–0.9967) |
| [Multi-flag](compiler-vs-packing.json) | 0.991 (0.729–1.492) | 1.023 (0.839–1.192) | 0.9970 (0.9961–0.9976) |

CPU intervals include parity and also allow material increases. Peak RSS was slightly lower. The host was shared with other builds and LLVM tests.

## Validation

The full test run covered LLVM core on the eight-lane compiler, using the original pinned main snapshot. We used incremental LLVM 24 Release builds on Linux without assertions, with unchanged components from the packaged `204332915b12` snapshot. The rebuild included the changed LLVM sources and dependencies. Compiler objects were built with `-O1 -DNDEBUG` and the measured workloads with `-O3`. These results do not cover separate monorepo projects such as Clang or libc++. [Library hashes](llvm-sha256.txt)

| Suite | Passed | Skipped or unsupported | Expected failures | Unexpected failures |
| --- | ---: | ---: | ---: | ---: |
| LLVM lit, 70,885 distinct paths | 68,575 | 2,152 | 158 | 0 |
| LLVM unit tests, 13,238 cases | 13,215 | 18 | 0 | 5 |

I ran lit in batches, compared the sorted list of relative paths against a separate discovery pass, and checked for omissions and duplicates. The [directory totals](llvm-lit.json) include the content hashes of those lists. The [non-passing inventory](lit-exceptions.tsv) records expected failures and unsupported tests. I corrected test setup paths to target descriptions and a manual page, supplied missing command-line utilities, and matched lit's compression features to the linked LLVM build. I also enabled the registered M68k and Xtensa targets, verified curl support and built the LLVM linker plugin against the binutils 2.44 header. I retried the unsupported cases after matching those features. The positive zlib and zstd tests ran and passed. The tests requiring those libraries to be absent were unsupported. The [changed results](lit-reruns.tsv) give initial status, final status and relative test path.

[All 89 unit executables](unit-tests.tsv) ran. 76 used the candidate shared library, and 13 linked static archives with the corresponding replacement objects. I split compilation of the largest OpenMP test into bitcode generation and native code generation to stay within the machine's memory limit. All 1,623 frontend tests passed. The [five socket failures](socket-failures.txt) reported `Operation not permitted` on both builds. [Support tests on main and the candidate](support-test-controls.tsv) matched at 1,854 passed, 13 skipped and five failed. The unit suite is still red in this environment.

The [new guarded verifier](../eight-runtime/results.json) passed 2,050,664 scalar comparisons on x86-64, including 387,491 unsigned wraparounds. Six eligible Haswell cases used two eight-byte loads and a four-lane cleanup. An irregular table stayed at four lanes. Baseline x86-64 and AArch64 were checked by IR verification and object generation only. The [existing runtime checks](runtime.txt) added 1,123,527 comparisons, for 3,174,191 total before benchmark oracles.

The later d1929c33 build received a separate [1,646-test rerun](latest-lit.tsv) covering LoopVectorize and the changed code-generation tests. It recorded 1,252 passes, 394 unsupported and no unexpected outcomes. Both [new suffix-array unit tests](latest-suffix-tests.txt) passed. The full-suite totals above belong to the earlier snapshot.

## Reproduction

Use a separate checkout and build for each variant. Start with upstream `06475276a76032d5ad3a039ed5c1a23e1b4eea37` or `d1929c33734a1adefdb8427f0bf9e29cc213f001`. Use the [primary picks](../README.md#reproduce-from-a-clean-checkout) for checked, then apply the [multi-flag or adaptive changes](../next-check/README.md) to separate copies. For the final candidate apply [eight-tail.patch](eight-tail.patch) on the multi-flag version or cherry-pick `3d2c0a795c4028ae39dfbdfb585650fe91c2905b` from `simd/eight-lane-byte-counts`. The full LLVM suite can be run with `ninja -C build check-llvm`. Enabled targets and optional libraries affect discovery and support.

Apply [the initial version](eight.patch) or [the one-group alternative](eight-small.patch) independently on the multi-flag parent. The [signed comparison](four.patch) goes on the final candidate. Apply each of the [padded scan alternatives](../boundary-bench/README.md) independently on adaptive.

The [count instructions](../eight-bench/README.md) describe inputs, tools and measurement definitions. From `checked-byte-scans` run the following command with the library paths from the relevant snapshot. Use `eight-verify/latest-count` for the second run.

```sh
PYTHONDONTWRITEBYTECODE=1 python3 eight-bench/run.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "checked=$CHECKED_LIB" \
  --variant "packing=$PACKING_LIB" --variant "adaptive=$ADAPTIVE_LIB" \
  --variant "eight_tail=$EIGHT_TAIL_LIB" --cpu 8 --count-only \
  --trials 30 --period-ms 60 --short-calls 3000000 \
  --output eight-verify/all-branches
```

For the signed comparison use the same command with main, packing, eight_tail and four in that order, 20 trials, a 40 ms period and four million short calls. For the address-controlled measurements use `eight-bench/count-layout.py` with the same input options, the rows below and `--entry-offset 0 16 32 48`. Here tail means the final eight-lane candidate.

| Directory | Variants in order | CPU | Trials | Calls per sample | Lengths |
| --- | --- | ---: | ---: | ---: | --- |
| layout-repeat | main, packing, tail | 6 | 36 | 10,000,000 | 4, 7, 15, 31 |
| four-layout | main, packing, tail, four | 6 | 24 | 7,000,000 | 4, 7, 15, 31 |
| layout-confirm | main, packing, tail, four | 6 | 48 | 6,000,000 | 4, 7, 9, 15 |
| small-layout | main, packing, tail, small | 8 | 32 | 5,000,000 | 4, 7, 8, 9, 15, 16 |

The [natural-line instructions](../eight-lines/README.md) give both link orders. The [application and pass-cost commands](../next-check/README.md) use `eight-tail` as the patched build here. The application runs used CPU 8 and the pass-cost tests CPU 6. For application controls use 11 pairs and omit the query selector, or use 15 pairs and `--mixed-query` for the mixed query. The short cJSON repeat used 41 pairs, `--only cjson:parse:short` and `--target-ms 170`.
