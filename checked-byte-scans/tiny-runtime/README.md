# Native Git count tiny-path verifier

The verifier builds the unmodified Git v2.48.0 classification fixture
used by [eight-bench](../eight-bench/README.md). It checks the supplied
LLVM library is loaded by Clang, opt, and llc. It verifies the IR, VPlan,
dominator tree, LoopInfo, and ScalarEvolution while replaying the
default `-O3` pipeline.

The IR checks follow the entry branch and verify the zero-length guard,
the three guarded byte offsets, table lookup and accumulation dataflow,
and scalar exit. They also require the VF16 and VF4 loops. The checks
run immediately after vectorization and again after full optimization.
The verifier rejects an unexpected plan or a mismatch between the
direct Clang and opt/llc count symbol bytes. A separate run with POPCNT
disabled must omit the tiny ladder.

The native oracle places the input immediately before and after
inaccessible pages. It checks length zero, exhaustively enumerates
every one-, two-, and three-byte input at both edges, and checks
uniform and varying byte patterns for every length from four through
192. The oracle is compiled without loop or SLP vectorization.

## Reproduce

Use the pinned Git archive, sources, and benchmark input directory
described in [flag-bench](../flag-bench/README.md).

```sh
python3 tiny-runtime/run.py \
  --tools "$LLVM_BIN" --lib "$TINY_LIB" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --cpu 4 --output tiny-runtime/results.json
```

The [recorded run](results.json) passed 33,879,554 guard-page oracle
comparisons. The native count is 418 bytes and matches the standalone
replay byte for byte before relocation.
