# Short inputs in 64-bit classified byte counts

[Compiler branch](https://github.com/eyalr/llvm-project/tree/simd/eight-lane-byte-counts) · [Builds, code size and reproduction](METHOD.md) · [Earlier measurements](../eight-verify/README.md)

## Bounded remainder at 8705ba69

The previous eight-lane branch, 3d2c0a79, sometimes ran behind main at 4, 7, 8, 9 and 15 bytes. A 16-byte main loop and four-byte cleanup now classify the bytes with vector operations and accumulate scalar population counts. The count stays at 64 bits. The reduction uses a target cost check. The small-loop bypass executes the original scalar computation only on the bytes reached at lengths zero through three. After checking both vector exits, the scalar remainder keeps its memory induction and counts up to a maximum of three iterations. The ordinary unroller decides whether to unroll it.

Speedup divides reference process CPU by candidate process CPU. These are ranges of medians across two link orders. The full-file results measure the count loop alone. End-to-end application speedups depend on time spent in that loop.

| Workload | Compared with main | Compared with 3d2c0a79 |
| --- | ---: | ---: |
| Entire Git patch | 4.86–5.44× | 3.09–3.19× |
| Entire Git diff.c | 4.71–5.04× | 3.10–3.26× |
| Entire Twitter JSON file | 4.81–5.05× | 3.07–3.14× |
| All 23,440 lines, by corpus | 1.86–2.30× | 1.63–1.83× |
| 4,533 lines of 1–15 bytes, by corpus | 1.21–1.46× | 1.32–1.47× |

[Full files and prefixes](bounded/forward/results.json) · [Reverse](bounded/reverse/results.json) · [Natural lines](bounded/lines-forward/results.json) · [Reverse](bounded/lines-reverse/results.json)

Count size was 453 bytes, down from 674 bytes on main and 578 at the previous fork tip. The standalone executable text sizes were 6,912, 8,736 and 7,040 bytes respectively. The largest per-corpus peak RSS was 1,152 KiB on all three. [All variants](verified/rss/results.json)

## Placement and negative results

The [80-case comparison](bounded/layout/results.json) sampled 20 lengths at four matching function addresses, 48 trials each. For both main and the previous fork, 74 out of 80 comparisons had a 95% interval entirely above parity. One comparison versus main was below parity. None versus the previous fork were below parity.

The [96-trial repeat](bounded/repeat/results.json) of 4, 7, 8, 9, 11 and 15 bytes improved over main at all four placements. At entry offset 48, seven and eleven bytes now beat the old fork by 1.20× and 1.23×. The [earlier guarded implementation](repeat/results.json) gave 0.946× and 0.952× there. The bounded remainder trades some performance at lengths leaving one byte for the stronger three-byte tails. See the `tiny` comparisons.

The four-byte result is sensitive to placement. One reverse-linked run gave 0.937× versus main. The [48-round repeat](verified/reverse/results.json) gave 0.965× with interval 0.938–1.022. The [other order](verified/forward/results.json) gave 1.057× with interval 1.011–1.088. Both repeats used 8 ms periods and 1,300,000 short calls. In the fixed-address repeat one four-byte case was 0.985× against the previous fork. Its repeat on a second CPU was 1.019×.

At five bytes, the [128-trial confirmation](verified/check/results.json) found 0.955× and 0.981× versus main at offsets zero and 48. The [second CPU](verified/alternate/results.json) reproduced the first at 0.957× and gave 1.000× for the second. That CPU also found 0.969× against the old fork at offset 48. The second run used CPU 2, seed 224207, 112 trials, 320,000 calls and lengths 4, 5, 7, 8, 9, 11 and 15 with tail/tail, main/unroll and tail/unroll comparisons.

## Correctness and controls

* [Tiny input checks](verified/tiny-runtime.json) passed 33,879,554 guarded calls including every possible one-, two- and three-byte sequence against both page edges.
* [Full vector checks](verified/full-runtime.json) passed 9,644,800 native calls, including forced interleave, different seeds and wrapping counts. Baseline x86-64, AArch64 and Haswell without POPCNT retained the reference IR in these tests.
* [Randomized classes](verified/range-oracle.json) passed 15,805,440 comparisons on 63 tables with and without POPCNT.
* [SQLite](../sqlite-control/README.md) matched the independent oracle for all 504 timed queries. SQLite and cJSON output matched the earlier fork. SQLite text remains 656 bytes larger than main, inherited from upperFunc and lowerFunc.
* [Compiler costs](../compiler-rss/bounded/README.md) use a shared SQLite module at the loop-vectorization stage. Compiler peak RSS was 1.17% above the matched control and 0.72% above the prior fork. The measured extra pages were mostly file-backed, with essentially unchanged heap. The initial 9% observation on an intermediate build did not reproduce on [follow-up runs](../compiler-rss/README.md). These results measure the compiler and are separate from the generated code's RSS.

The assertion at the legacy VPlan recipe conversion used to reject VPWidenRecipe emitted by the classifier. A targeted diagnostic running that condition with the Release ABI reproduced the rejection and passed all 14 lit commands after accepting the widened recipe. The assertion-only change in [8705ba69](https://github.com/eyalr/llvm-project/commit/8705ba69fc8b4d84d24c906a902b4c99ba96a22d) produced the exact same Release LoopVectorize object as [199dd243](https://github.com/eyalr/llvm-project/commit/199dd2432f0821a514e22d1882997d32ad7dff56). This diagnostic does not cover a fully assertions-enabled build.
