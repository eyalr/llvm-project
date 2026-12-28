# Git blame byte classification

Git 2.48.0's `blame_entry_score` walks byte ranges and increments a score when
`sane_ctype[x] & (GIT_ALPHA | GIT_DIGIT)` is nonzero. The scope includes the
unmodified `blame.c` and `ctype.c`, so LLVM can see the table initializer.
Other translation units use the same ordinary Clang build in every linked
binary. The stock build uses the supplied Git tarball, no gettext, x86-64-v3,
and no PGO. Scoped codegen uses one common upstream LLVM backend.

The tests use five exact Git C files from each of five public releases, pinned
in `sources.sha256`. The repository commits these snapshots in release order.
The first workload runs `git blame -M -C` against all five paths at the last
snapshot. The second runs ordinary `git blame` against the same paths. The
copy workload adds a separate commit with the concatenated contents of the
original `blame.c`, `diff.c`, and `revision.c`. It runs `git blame -M -C -C`
so Git examines the original paths even though the copy commit does not
modify them. This repository represents five release snapshots and one
controlled copy operation. It omits Git's intervening commits.

## Reproduce

Set `PATH` to the LLVM 24 tools and `CC` to the matching Clang. The libraries
must be ABI-compatible with those executables. Run these commands from this
directory after setting the named paths. The fetch step is the only part that
uses the network. Set `CPU` to a logical core available to the run.

```sh
sha256sum -c archive.sha256
./fetch-sources.sh "$WORK/releases"
./history.sh "$WORK/releases" "$WORK/history"

./build.sh "$GIT_TARBALL" "$WORK" "$MAIN_LIB" \
  upstream="$MAIN_LIB" checked="$CHECKED_LIB" \
  packing="$PACKING_LIB" pair="$PAIR_LIB"

taskset -c "$CPU" python3 run.py "$WORK/history" \
  upstream="$WORK/bin/git-upstream" checked="$WORK/bin/git-checked" \
  packing="$WORK/bin/git-packing" pair="$WORK/bin/git-pair" --rounds 9 --repeat 2

./validate.sh "$WORK" "$FRESH_MAIN_LIB" \
  upstream="$FRESH_MAIN_LIB" checked="$FRESH_CHECKED_LIB" \
  packing="$FRESH_PACKING_LIB" pair="$FRESH_PAIR_LIB"

for variant in upstream checked packing pair; do
  ./link.sh "$WORK" "$variant-fresh=$WORK/scope/$variant.fresh.o"
  cmp "$WORK/bin/git-$variant" "$WORK/bin/git-$variant-fresh"
done
```

The archive check expects the pinned basename `git-v2.48.0.tar.gz` in the
current directory. It can be obtained from Git's v2.48.0 source archive at
`https://codeload.github.com/git/git/tar.gz/refs/tags/v2.48.0`.

The runner hashes length-delimited stdout for every command before measuring.
All binaries must match. It rotates variant order and records each child
process's user plus system CPU time and maximum RSS through `wait4`. For
each round it takes the peak RSS across all child invocations. Reported speedups
are medians of within-round CPU ratios against the first variant.

## Generated code

With both candidates, the function's VF8/UF4 loop uses contiguous byte loads
and vector comparisons. Its original narrow table lookup survives in the
scalar tail. Upstream and checked are byte-identical here, as are their
whole Git executables.

| Variant | `blame_entry_score` text | Scope `.text` | Linked Git `.text` |
| --- | ---: | ---: | ---: |
| Upstream | 1,181 B | 45,632 B | 2,845,854 B |
| Checked | 1,181 B | 45,632 B | 2,845,854 B |
| Packing-cost | 770 B | 39,664 B | 2,839,886 B |
| Paired-range | 770 B | 39,664 B | 2,839,886 B |

Both candidates reduce the function by 34.8% and the final executable's
`.text` by 5,968 B (0.21%). The candidate binaries differ in instruction
ordering. Fresh libraries rebuilt against LLVM
`06475276a76032d5ad3a039ed5c1a23e1b4eea37` reproduce each original scoped
object and linked Git binary byte for byte. The hash records are in
`compiler-libraries.txt`, `object-validation.txt`, and
`binary-validation.txt`.

## CLI measurements

Measurements ran on logical CPU 7 of an AMD EPYC 9V74, with nine rotated
rounds and two full workload repetitions per variant per round. All four
binaries produced identical output for each workload.

| Workload | Upstream median CPU | Checked paired speedup | Packing paired speedup | Paired-range paired speedup | Median peak RSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Release snapshots, `-M -C` | 411.188 ms | 1.041× | 1.019× | 0.964× | 15,312 KiB |
| Release snapshots, plain | 82.208 ms | 0.979× | 0.939× | 0.989× | 15,492 KiB |
| Controlled copy, `-M -C -C` | 415.215 ms | 1.115× | 1.076× | 1.299× | 18,556 KiB |

RSS is the same median for all variants in each row. The CPU measurements
vary substantially, including on the byte-identical checked binary. The first
sample does not establish a reliable end-to-end speedup or regression. Raw
samples and output digests are in `timings.json`.

A longer upstream versus packing check used thirteen rounds and four
repetitions per round, with the same CPU pin and output digests.

| Workload | Upstream median CPU | Packing median CPU | Packing paired speedup | Faster packing rounds | Median peak RSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Release snapshots, `-M -C` | 520.048 ms | 552.513 ms | 1.033× | 9 of 13 | 15,324 KiB |
| Controlled copy, `-M -C -C` | 252.299 ms | 261.717 ms | 1.006× | 7 of 13 | 17,672 KiB |

The medians of the paired ratios were near 1× and the ratios spanned 0.817×
to 2.082× and 0.779× to 1.277×, respectively. The standalone absolute
medians also favor upstream in this run, so the samples remain inconclusive
on CLI runtime. Peak RSS medians match within each workload. Raw samples
are in `timings-repeat.json`.

```sh
taskset -c "$CPU" python3 run.py "$WORK/history" \
  upstream="$WORK/bin/git-upstream" packing="$WORK/bin/git-packing" \
  --rounds 13 --repeat 4 --workload releases_copy_move --workload copied_source
```
