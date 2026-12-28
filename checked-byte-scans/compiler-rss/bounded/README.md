# Bounded scalar remainder control

The tested unroll2 build emitted a 453-byte `probe_count` symbol. All 14
[IR verification and FileCheck commands](control-tests.log) passed.
The default O3 pipeline fully unrolled the bounded scalar remainder,
and `-disable-loop-unrolling` retained its scalar latch. The vectorizer
removes its own runtime-unroll disable hint when it proves the trip bound.
It preserves original unrolling directives and leaves the choice to the
unroller.

The remainder's reachable predecessors both prove a length of one to
three bytes for a `noundef` trip count. The new counter terminates at that
length and leaves the address induction in place.

## Results

The ratios divide unroll2 cost by the reference cost. Each interval is the
95% bootstrap interval for the median paired ratio across 21 alternating
pairs.

| Reference | Process CPU | LoopVectorize CPU | Peak RSS | Peak RSS medians, reference / unroll2 |
| --- | ---: | ---: | ---: | ---: |
| Control | 0.944× [0.852–0.995] | 0.905× [0.776–1.000] | 1.0117× [1.0116–1.0120] | 167,544 / 169,508 KiB |
| Tail | 0.944× [0.888–1.074] | 1.010× [0.856–1.110] | 1.0072× [1.0070–1.0076] | 168,288 / 169,504 KiB |

In three paired vectorizer `smaps` runs, the sampled peak rose by 1,980 KiB
versus control. File-backed LLVM pages accounted for 1,900 KiB of that
difference. Anonymous heap was 28 KiB lower. The parse-only control already
showed 1,560 KiB more file-backed LLVM pages, with equal heap.

[Wait4 control comparison](wait4-control-vs-unroll2.json) · [Wait4 tail comparison](wait4-tail-vs-unroll2.json) · [Mapping summary and hashes](results.json) · [Raw mapping samples](samples.tsv)

## Reproduce

Run from the repository workspace. The wait4-only comparisons run 21
alternating pairs on CPU 5. Each uses the same bitcode, globals-AA
requirement and loop-vectorization pipeline as the prior compiler check.

```sh
source ws/env
export TMPDIR="$PWD/ws/rss-scratch"
for reference in control tail; do
  python3 bench/pass_cost.py --opt "$LLVM_BIN/opt" --cpu 5 --pairs 21 \
    --baseline-lib "ws/$reference-lib" --patched-lib ws/unroll2-lib \
    --prevector-bitcode ws/controls/before-vect.bc \
    --output "compiler-rss/bounded/wait4-$reference-vs-unroll2.json"
done
python3 compiler-rss/probe.py --opt "$LLVM_BIN/opt" \
  --bitcode ws/controls/before-vect.bc --scratch ws/rss-scratch \
  --cpu 5 --rounds 3 --pipeline vectorize parse_only \
  --output compiler-rss/bounded --variant control=ws/control-lib \
  --variant unroll2=ws/unroll2-lib --variant tail=ws/tail-lib
```
