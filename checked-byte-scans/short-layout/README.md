# Short count layout benchmark

This benchmark uses the count source, verified Git v2.48.0 classification
table, and fixed-address linker from [eight-bench](../eight-bench/README.md).
By default it times calls over the first 4, 7, 8, 9, 15, and 31 bytes of a
Git patch. Every worker checks all prefixes through 64 bytes against a scalar
ASCII oracle, and checks the sum of every timed batch.

```sh
PYTHONDONTWRITEBYTECODE=1 python3 short-layout/run.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "packing=$PACKING_LIB" \
  --variant "tail=$EIGHT_TAIL_LIB" --variant "candidate=$CANDIDATE_LIB" \
  --compare main:main --compare main:packing --compare main:tail \
  --compare main:candidate --compare tail:candidate \
  --cpu 6 --trials 32 --calls 200000 --output short-layout/measure
```

The count routine is linked at offsets 0, 16, 32, and 48 from the same fixed
entry base. The non-PIE executables link the same driver object and use the
same addresses for the driver, input, and classification table. The direct
call displacement varies with the count entry address. All workers map
the same file-backed input page, so separate processes also share its
physical page.

For each length and address pair, the runner alternates ABBA and BAAB
blocks across trials. The persistent workers run on one CPU and warm up
with one eighth of the measured call count before each chunk. Each trial
shuffles the length and address pairs with a recorded seed. The main/main
control runs the same executable in two workers, so it includes the same
process handoff as a compiler comparison. The main/packing comparison also
checks equivalence between compiler builds when the count bytes agree. Start
with 200,000 calls per chunk. Increase to 400,000 if the A/A median absolute
deviation is large and the chunks still take only a few milliseconds. Repeat
a noisy comparison on another available CPU with the same pair and settings.

`results.json` reports speedup as reference CPU time divided by candidate
CPU time, with a geometric mean of each side's two chunks per block and
the median across blocks. The central intervals are descriptive and assume
independent blocks. All samples contribute to the summaries. Check
`timing.tsv` for individual CPU and wall durations.

The `entry` comparison matches entry addresses. The `vf4` comparison matches
the actual four-lane loop header modulo 64 bytes. It can pair different
entry phases and can leave different scalar loop addresses. The benchmark
deduplicates address pairs shared by the two match modes. Matching the VF4
phase controls alignment while leaving branch displacements, preheader
padding, and complete virtual addresses free to vary. For 31-byte counts
the VF4 phase alone also leaves the main loop's placement free to vary.

The loop records in `results.json` contain addresses, function offsets,
instruction counts including the backedge branch, and byte spans for each
backward branch. For the older eight-lane AVX2 kernel the VF4 loop has one YMM
64-bit accumulation. The newer kernels use a scalar popcount and still advance by four bytes. Inspect the linked disassembly under
`disassembly/` when checking a new code-generation shape. Ambiguous or
absent VF4 loops are omitted from VF4 pairing and the report records pairs
with no common phase.

## A/A calibration

At 32 trials and 200,000 calls per chunk, all 24 median intervals included
parity on each tested CPU. CPU 6 medians ranged from 0.982× to 1.020× and
CPU 8 medians from 0.983× to 1.025×. The median absolute deviation across
the 24 cell summaries was 0.034 on CPU 6 and 0.030 on CPU 8.
[CPU 6](calibration-shared-6/results.json) · [CPU 8](calibration-shared-8/results.json)
