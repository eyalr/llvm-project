# Multi-bit character classification benchmark

The kernels use Git v2.48.0's original `sane_ctype` macro and table. The runner
checks the archive SHA-256 and verifies the staged Git files and table input
against it. It extracts the `while (cp < ep)` loop from `blame_entry_score`
verbatim and initializes its unsigned score to 1. The wrapper supplies the
start and end of the entry directly. The original Git function also handles
entry lookup and cached scores. The table is visible in the kernel's
translation unit, as it can be with whole-program optimization.

The other kernels generate boolean byte maps for alphanumeric input and its
inverse, count alphanumeric bytes, and replace other bytes with periods. The
single-bit digit byte map provides a control. A scalar ASCII oracle checks
all implementations over full corpora, every byte value individually,
unaligned vectors, sizes 0–289 and 1023–1025, and every per-line blame record.
Both input and output buffers end at inaccessible guard pages in the boundary
tests.

Inputs include three Git patch fixtures, Git's whitespace source, three
additional pinned Git v2.48.0 source files, and the Twitter and CITM JSON
files. Blame measurements use whole files, individual lines including their
newline delimiters, and the subset of lines at most eight bytes long. The
first patch also provides prefixes that cover short counts and vector
boundaries. You can add a data file such as a staged SQLite amalgamation
with `--corpus`.

## Reproduce

```bash
# Set LLVM to the toolchain prefix and EB to the directory with the
# staged inputs, extracted Git v2.48.0 and LLVM shared library directories.
export PATH="$LLVM/bin:$PATH"
python3 flag-bench/run.py \
  --tools "$LLVM/bin" --inputs "$EB/early-bench/src" \
  --git-src "$EB/git-upstream" --git-archive "$EB/git-v2.48.0.tar.gz" \
  --scratch "$EB/flag-bench" --cpu 6 \
  --variant "up=$EB/up-lib" \
  --variant "checked=$EB/cache-lib" \
  --variant "flags=$EB/flags-lib" \
  --trials 12 --period-ms 16
```

Omit `--trials` for a build and correctness check, or add `--kernel blame` to
limit timing to the production loop. The first listed variant calibrates each
sample group. All variants use the same iteration count in each pair and
share one CPU-pinned executable. The runner rotates and reverses variant
order across trials. It measures process CPU time and reports median paired
ratios with a conservative order-statistic interval. A ratio above 1 favors
the named variant. Pair order can only partly control code layout and shared
machine effects. Treat small differences, especially for byte-identical
symbols, as inconclusive.

The scratch directory preserves the optimized IR, optimization remarks and
objects, raw `timing.tsv`, and summarized `results.json`. The report includes
the Git archive, compiler DSO and corpus hashes, symbol sizes and hashes of
unrelocated machine code, total object text size, peak compilation RSS, and
peak RSS of the shared benchmark executable. The runner also links and runs
each label separately, and records standalone ELF `.text` and process peak
RSS. Standalone runs repeat correctness checks and use a single timed
sample when timing is enabled. Both driver RSS fields come from Linux
`/proc/self/status` (`VmHWM`).


## Initial flags result

The initial comparison passed 259,242 oracle calls. The full object text
fell from 4,608 to 3,296 bytes. The symbol sizes below are also backed by
machine-code hashes. The three byte-identical functions showed timing
variation without a generated-code change.

| Kernel | Upstream / checked text | Initial flags text |
| --- | ---: | ---: |
| Alphanumeric map | 796 B | 524 B |
| Inverse map | 796 B | 364 B |
| Alphanumeric count | 674 B | 674 B |
| Filter map | 986 B | 384 B |
| Digit control | 304 B | 304 B |
| Git blame | 1,024 B | 1,024 B |

Across nine complete inputs, the median CPU speedups over checked were
13.27× for the alphanumeric map, 11.21× for the inverse map, and 12.58×
for the filter map. All 27 paired intervals were above parity. At 2–65
bytes, the corresponding medians were 1.81×, 1.75× and 2.56×. The
intervals were above parity in 17 of 27 cases and crossed parity in the
other ten.

The short-calibration run produced an unstable 44.35× filter estimate on
`diff.c`. A focused follow-up with
`--only-corpus "$EB/git-upstream/diff.c" --kernel filter --no-prefixes --trials 12 --period-ms 400`
measured 11.21× versus checked (95% interval 8.54×–13.15×) and 12.30× versus
upstream (10.15×–22.69×). The checked and flags variants took a median
0.4672 and 0.0414 ns per byte. Disassembly shows the checked loop extracting
bytes for 32 indexed table loads per chunk, while the flags loop performs
one 32-byte load, two comparison groups, a blend, and one vector store.

In a diagnostic build, forcing VF16 or VF32 was sufficient to lower the
classification in Git blame and in the ordinary count reduction. The
default cost model chose smaller widths and kept their table access.

The raw initial and focused timing data and results are preserved in the
correspondingly named files in this directory.


## Folded-cost candidate smoke

The four-way smoke in `foldcost-smoke.json` passed 345,656 oracle calls.
The folded-cost candidate emitted byte-identical code to the initial flags
candidate for all six kernels, including both reductions. The smoke covers
the same nine input files. The following sizes and RSS readings include
each label's separately linked driver, which completed all its checks.

| Label | Object text | Standalone ELF text | Clang peak RSS | Standalone peak RSS |
| --- | ---: | ---: | ---: | ---: |
| Upstream | 4,608 B | 10,736 B | 102,060 KiB | 4,756 KiB |
| Checked | 4,608 B | 10,736 B | 102,976 KiB | 4,756 KiB |
| Flags | 3,296 B | 9,424 B | 103,128 KiB | 4,792 KiB |
| Folded cost | 3,296 B | 9,424 B | 101,984 KiB | 4,752 KiB |

These are single-run peak RSS measurements. The combined smoke driver peaked
at 4,756 KiB.

## Packing and range-pair follow-up

The fixed-width packing and range-pair candidates both lower the production
Git blame scan at its default VF8. The baseline's 40 vector table accesses
are gone. Its scalar tail retains the original lookup. The two candidates
emit 736-byte blame symbols, down from 1,024 bytes, with different
register allocation and scheduling. The ordinary 64-bit count and the
single-bit digit control retain byte-identical code.

The follow-up compares checked, initial flags, packing and range-pair in the
same executable. To reproduce it, use the preceding command with these four
`--variant` labels, adding `--variant "packing=$EB/packing-lib"` and
`--variant "pair=$EB/pair-lib"`, and omitting the upstream label. Select
`--kernel blame --kernel filter --kernel digit --trials 12 --period-ms 120`
and pass one `--only-corpus` for each of the `git-t4100-apply3.patch`,
`diff.c`, and `twitter.json` files.

| Blame record | Packing vs checked median range | Pair vs checked median range |
| --- | ---: | ---: |
| Three whole files | 1.64×–2.31× | 1.69×–2.15× |
| Individual lines | 1.22×–1.33× | 1.16×–1.35× |
| Lines at most eight bytes | 0.77×–1.33× | 0.76×–0.88× |
| Patch prefixes, 2–65 bytes | 0.72×–1.79× | 0.80×–1.53× |

All six whole-file intervals favored the new variants. The packing
intervals for individual lines included parity. The low packing results
on the 4-byte prefix and short Twitter lines prompted a fixed-work
link-order check documented below. Full-file filter improved 9.71×–11.66×
over checked with packing. Pair did not consistently improve on packing.
All pair-to-packing whole-file blame intervals included parity.

The four-way follow-up passed 108,544 oracle calls. Packing and pair cut the
kernel object text from 4,608 bytes to 3,008 bytes, and standalone executable
text from 10,736 bytes to 9,136 bytes. Standalone peak RSS ranged from 2,144
to 2,148 KiB with the three selected corpora.

A separate smoke run on LLVM revision
`06475276a76032d5ad3a039ed5c1a23e1b4eea37` passed 345,656 oracle calls.
The current upstream, checked, packing and pair kernel objects rebuilt
byte for byte against their prior measured copies. The full object digests,
including the table contents and relocations, are in `current-smoke.json`.

### Fixed-work short-path check

The short-path check uses the current checked and packing DSOs. Each trial
executes 20 million calls for each fixed-length prefix and 20,000,160 calls
for the 204 eligible Twitter line records. The two layouts reverse only
the order of the linked kernel objects. Call order, input order, and
repetitions stay fixed.

| Blame input | Packing with forward link order | Packing with reversed link order |
| --- | ---: | ---: |
| 4-byte patch prefix | 0.893× [0.821, 0.977] | 0.915× [0.810, 1.039] |
| 8-byte patch prefix | 1.409× [1.190, 1.680] | 1.246× [0.757, 1.422] |
| Twitter lines of up to 8 bytes | 0.823× [0.608, 0.951] | 0.908× [0.824, 1.041] |

At four bytes, the two versions execute the same scalar instruction
sequence with a different accumulator register and different code and table
addresses. The sub-parity medians persist in both layouts for four bytes
and short Twitter lines. Their intervals include parity after relinking,
so the measured effect varies with layout and a short-input regression
remains possible. The eight-byte prefix can use the vector path and has a
higher median in both layouts.

Use the reproduction command with only the `checked` and `packing` labels
against the current DSOs. Replace the corpus selection with the patch and
Twitter files. Set `--short-blame-calls 20000000 --trials 12`. A second run
with `--reverse-link-order` exercises the other layout. Use different
scratch directories for the two runs.
