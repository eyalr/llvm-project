# Natural-line alphanumeric count

Each record is one LF-delimited line of a pinned Git patch, Git v2.48.0
`diff.c` or Twitter JSON. A terminating LF is included in its record length
and the final partial line is included when present. Records keep their
original offsets, bytes and order in all workloads.

The driver checks each variant's 64-bit alphanumeric count against the
scalar ASCII oracle once per record. It times all records, records of
1–15 bytes, and records of 16 bytes or more. Both subsets preserve the
original order. The report gives exact frequencies at 4, 7, 9 and 15 bytes,
plus the record count, byte total and record share of each workload by
corpus and across the three corpora. The runner verifies record coverage
and the number of oracle checks independently.

Use the same staged inputs, LLVM tools and matched libraries as
[eight-bench](../eight-bench/README.md).

```sh
PYTHONDONTWRITEBYTECODE=1 ./eight-lines/run.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "packing=$PACKING_LIB" \
  --variant "eight_tail=$EIGHT_TAIL_LIB" \
  --cpu 6 --trials 12 --period-ms 20 --output eight-lines/results
```

Every timed pair runs the same number of passes through the same records.
Each workload calibrates to at least the requested process CPU period
against the first variant. Optionally pass `--calls` to specify a target
number of calls per sample, rounded up to a whole pass. A zero-trial run
checks correctness and produces frequencies without timings. The raw
samples are in `timing.tsv`. The `results.json` file records the measured
variants, count CPU time per record, paired speed ratios, RSS, code sizes,
input digests and the aggregate correctness check.

## Results on d1929c33

The [recorded run](results/results.json) and [reverse link repeat](reverse/results.json) used 30 trials, a 60 ms target period and the five compilers in the order below. The commands above also work for an abbreviated three-way run. All inputs came from the staged Git and Twitter corpora. Both runs passed 117,200 oracle comparisons. See the [summary and interpretation](../eight-verify/README.md#real-line-lengths) and the raw timings in [normal](results/timing.tsv) and [reversed](reverse/timing.tsv) link order.

```sh
PYTHONDONTWRITEBYTECODE=1 ./eight-lines/run.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "checked=$CHECKED_LIB" \
  --variant "packing=$PACKING_LIB" --variant "adaptive=$ADAPTIVE_LIB" \
  --variant "eight_tail=$EIGHT_TAIL_LIB" --cpu 6 --trials 30 --period-ms 60 \
  --output eight-lines/results
```

For the reversed link order add `--reverse-link` and change the output directory to `eight-lines/reverse`.
