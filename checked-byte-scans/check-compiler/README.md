# Loop-vectorizer cost on SQLite

The measurement starts at the loop-vectorizer input of a complete SQLite amalgamation in the O3 pipeline. All variants used the same 6,046,776 bytes of bitcode. Each row shows 15 alternating pairs of fresh opt processes on a single logical CPU on an AMD EPYC 9V74. Other tests ran concurrently. Bootstrap intervals cover paired ratios and show substantial CPU variability.

| Reference | Process CPU ratio and 95% interval | Loop-vectorizer CPU ratio and 95% interval | Peak RSS ratio and 95% interval |
| --- | ---: | ---: | ---: |
| [Upstream](vs-upstream.json) | 1.226 (0.814–1.356) | 1.021 (0.751–1.189) | 1.0008 (0.9992–1.0021) |
| [Profiled scans](vs-parent.json) | 0.919 (0.806–1.101) | 0.974 (0.779–1.304) | 0.9988 (0.9959–0.9994) |

The tested compiler was [106ef78](https://github.com/eyalr/llvm-project/commit/106ef78ff48e7bde385c6e4f52ed0878545c9e35) on the [pinned LLVM base](https://github.com/llvm/llvm-project/commit/c0d4a97f991185906495e98afd967911d9efbd83). This benchmark isolates compiler overhead. The [application results](../check-bench/README.md) use the reciprocal ratio to show runtime speedup.

The ratio is candidate divided by reference, so lower is better. Every CPU interval includes 1. Median RSS was 194,176 KiB for upstream and 194,344 KiB for the candidate in the first series. The second series recorded 194,324 and 194,024 KiB. The median of the paired ratios can differ from the quotient of the medians.

The process measurement includes library loading, bitcode parsing and the pass pipeline `require<globals-aa>,function(loop-vectorize)`. It excludes the frontend, code generation, output writing and verifier. `-time-passes` supplies the individual pass measurements.

## Reproduction

Prepare the [SQLite input](../check-bench/README.md) and use matched opt and LLVM shared-library builds. The runner can also prepare a new pre-vectorization input from the SQLite frontend bitcode. Point `--baseline-lib` to the parent build for the second comparison.

```bash
python3 bench/pass_cost.py --opt /path/to/opt \
  --baseline-lib /path/to/upstream/lib --patched-lib /path/to/candidate/lib \
  --frontend-bitcode "$EARLY_BUILD_DIR/x86-64-v3/sqlite.input.bc" \
  --target x86-64-v3 --cpu 4 --pairs 15 \
  --llvm-revision c0d4a97f991185906495e98afd967911d9efbd83 --output cost.json
```
