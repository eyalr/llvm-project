# Eight-lane alphanumeric count and short Git blame

The count kernel accumulates Git's `isalnum` results into a 64-bit unsigned
counter. The blame kernel uses the original score loop extracted from Git
v2.48.0 with its original 32-bit counter. Both use Git's unchanged byte
classification table. Each compiler selects vector width and interleave
count normally. The benchmark passes no vectorization override.

## Reproduce

Use matching Clang and LLVM tools and shared libraries. Supply absolute
paths to the inputs, extracted Git v2.48.0 sources and pinned archive.
The input directory used by [flag-bench](../flag-bench/README.md) contains
the Git classification sources, the Git patch fixture and Twitter JSON.
The scripts verify the archive, Git sources and classification table, and
record SHA-256 digests of the libraries and timed inputs.

```sh
cd eight-bench
PYTHONDONTWRITEBYTECODE=1 ./run.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "checked=$CHECKED_LIB" \
  --variant "packing=$PACKING_LIB" --variant "adaptive=$ADAPTIVE_LIB" \
  --variant "eight=$EIGHT_LIB" \
  --cpu 6 --trials 12 --period-ms 20 --short-calls 3000000 --output paired
```

Each timed group uses equal call counts, a warmup for every variant and
rotating and reversing call order. Whole-input and all-line workloads
calibrate against the first variant to at least 20 ms of process CPU time
per sample. Prefix and tiny-line groups use a fixed three million calls per
sample, rounded up to a whole pass through the selected line records. The
reported speedups are medians of within-trial CPU ratios with a central,
conservative interval for each median. Treat intervals as descriptive
because the suite makes multiple comparisons.

The oracle checks both kernels on every whole input and each line. It also
checks all 256 byte values individually, all lengths from zero to 289
against both guard-page boundaries, lengths near 1024, and lengths from
zero to 65 at each of 64 source alignments. Reported application peak RSS is
the process's high-water resident set from `/proc/self/status`. Standalone
executables use the same code, corpus loading and checks with one kernel
object at a time. Compile peak RSS comes from `wait4`. Function sizes
come from ELF symbols. The executable and object `.text` totals include
alignment padding.

## Initial automatic VF8 results

The shared run passed 285,200 oracle calls. The results below used CPU 6
on an AMD EPYC 9V74. The 64-bit count chose VF8/UF2 automatically and
replaced the vector-path table references with contiguous byte loads.
The one remaining table reference is on the scalar path. The new
compiler emitted the same 736-byte blame function as packing.

| Variant | Count VF/UF | Count bytes | Count IR table references | Blame bytes | Object `.text` | Standalone `.text` | Standalone peak RSS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Main | 4/4 | 674 | 21 | 1,024 | 4,608 B | 11,632 B | 1,508 KiB |
| Checked | 4/4 | 674 | 21 | 1,024 | 4,608 B | 11,632 B | 1,504 KiB |
| Packing | 4/4 | 674 | 21 | 736 | 3,008 B | 10,032 B | 1,508 KiB |
| Adaptive | 4/4 | 674 | 21 | 1,024 | 4,608 B | 11,632 B | 1,504 KiB |
| Eight | 8/2 | 626 | 1 | 736 | 2,960 B | 9,984 B | 1,504 KiB |

| Whole count input | Eight vs main | Eight vs checked | Eight vs packing | Eight vs adaptive |
| --- | ---: | ---: | ---: | ---: |
| git-t4100-apply3.patch | 1.558× [1.181, 2.693] | 1.583× [1.481, 2.402] | 1.499× [1.295, 1.966] | 1.487× [1.020, 1.861] |
| diff.c | 1.510× [1.126, 2.989] | 1.689× [1.040, 3.859] | 1.502× [0.866, 2.804] | 1.507× [0.682, 2.070] |
| twitter.json | 1.076× [0.869, 1.624] | 0.974× [0.697, 1.712] | 0.958× [0.604, 1.697] | 1.478× [1.035, 1.583] |

The first shared run found count slowdowns versus main at the 7-, 15-
and 31-byte prefixes. Its paired median intervals were entirely below
parity in those cases. At remainder lengths of seven, the VF8 version
runs seven scalar iterations where the main VF4 epilogue executes four
vectorized iterations and leaves three scalar iterations. These
boundaries were added to the fixed-address follow-up.

The four-byte blame prefix measured 1.148× [0.917, 1.665] against main
and 1.984× [0.688, 3.125] against checked. All-line blame workloads measured 1.470× on the Git patch, 1.277× on
`diff.c` and 1.624× on Twitter against main. Their paired median intervals
were above parity.

[Paired report](paired/results.json) · [Raw timings](paired/timing.tsv)

## Controlled four-byte blame layout

```sh
PYTHONDONTWRITEBYTECODE=1 ./scalar.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "checked=$CHECKED_LIB" --variant "packing=$PACKING_LIB" \
  --variant "eight=$EIGHT_LIB" \
  --cpu 6 --trials 16 --calls 6000000 --output scalar
```

The diagnostic runs the same four-byte Git prefix, `6af1`, at a fixed
address. Non-PIE executables fix the driver, function entry and identical
Git table at the same addresses in each comparison. The original
functions get four entry placements across a 64-byte cache line. These
placements keep the scalar loop's position relative to each function
unchanged.

The scalar replay extracts the actual entry dispatch and tail instructions
from each compiler's object. It relocates the entry jump and table
reference to common addresses and sets each version's scalar loop at the
same address. It runs two shared preheader layouts, one with the checked
compiler's 13-byte NOP and one with the packing compiler's 9-byte NOP.
This isolates the emitted accumulator register differences from function,
loop, table, input and call-site placement. These replay executables
exercise trips below eight bytes only and check each supported length
before timing. The original-code cases retain the complete compiler output.

The fixed-entry results for eight versus checked range from 0.764× to
1.322× across the four placements. In the shared nine-byte NOP replay
the ratio is 1.129× [0.630, 1.486]. In the shared thirteen-byte NOP
replay it is 0.897× [0.624, 1.102]. The paired packing and eight
control has the same machine instructions and matched placement, with
medians from 0.909× to 1.098× and intervals including parity throughout.
The measured slowdown depends on layout or run conditions. The replay
also shows that changing the preheader layout can materially affect
latency even with the loop itself fixed. It varies the NOP encoding and
the preheader entry address together.

[Scalar layout report](scalar/scalar-results.json) · [Raw timings](scalar/scalar-timing.tsv)

## Controlled short-count layout

```sh
PYTHONDONTWRITEBYTECODE=1 ./count-layout.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "packing=$PACKING_LIB" \
  --variant "eight=$EIGHT_LIB" --variant "forced_tail4=$EIGHT_LIB" \
  --epilogue-vf4 forced_tail4 \
  --cpu 6 --trials 16 --calls 5000000 --entry-offset 0 32 --output count-layout
```

This uses original count machine code from each compiler at matched
virtual addresses, with matching driver, input, and table addresses.
Every trial rotates the length and entry phase as well as variant order.
Each process checks the result against the ASCII oracle for every
prefix through 64 bytes. The main width remains automatic for all
variants, and only the diagnostic `forced_tail4` forces an epilogue
width. The defaults select lengths of 7, 8, 15, 23 and 31 bytes.

| Bytes | Entry offset | Eight vs main | Forced VF4 tail vs main |
| ---: | ---: | ---: | ---: |
| 7 | 0 | 1.019× [0.845, 1.444] | 0.981× [0.630, 1.271] |
| 7 | 32 | 0.628× [0.407, 0.834] | 1.007× [0.694, 1.266] |
| 8 | 0 | 1.461× [0.520, 2.862] | 0.921× [0.575, 1.561] |
| 8 | 32 | 1.941× [1.368, 2.590] | 1.428× [1.083, 2.099] |
| 15 | 0 | 0.845× [0.477, 1.446] | 0.724× [0.533, 0.985] |
| 15 | 32 | 0.577× [0.447, 0.998] | 0.914× [0.748, 1.352] |
| 23 | 0 | 1.310× [0.969, 2.071] | 1.251× [1.011, 1.786] |
| 23 | 32 | 1.001× [0.604, 1.526] | 1.059× [0.869, 1.751] |
| 31 | 0 | 0.817× [0.634, 1.284] | 1.199× [0.878, 1.896] |
| 31 | 32 | 1.077× [0.831, 1.979] | 1.293× [0.897, 2.093] |

The fixed-address control reproduced the losses at 7 and 15 bytes at
offset 32. The diagnostic VF4 epilogue closes the gap at that phase
but loses throughput at 15 bytes in the other placement. It shrinks
the function to 578 bytes and retains four table references in the
VF4 epilogue as well as one in the scalar tail. VF8 still uses contiguous
byte loads. This diagnostic alone leaves a small-input tradeoff.

[Count layout report](count-layout/count-layout-results.json) · [Raw timings](count-layout/count-layout-timing.tsv)

## Unforced epilogue candidates

Eight-tail preserves the eight-lane count main loop with interleave two
and selects a four-lane epilogue. Eight-small also selects the four-lane
epilogue and uses interleave one in the main loop. The former's 578-byte
count symbol matches the forced-tail diagnostic's count instructions
byte for byte before relocation. The automatic change also preserves
packing's 736-byte blame symbol. The global diagnostic flag changed blame
code generation and was used only for the standalone count comparison.

```sh
PYTHONDONTWRITEBYTECODE=1 ./run.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "packing=$PACKING_LIB" \
  --variant "eight_tail=$EIGHT_TAIL_LIB" --variant "eight_small=$EIGHT_SMALL_LIB" \
  --count-only --cpu 6 --trials 12 --period-ms 20 --short-calls 2000000 \
  --output final-paired

PYTHONDONTWRITEBYTECODE=1 ./count-layout.py \
  --tools "$LLVM_TOOLS" --inputs "$BENCH_INPUTS" \
  --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "main=$MAIN_LIB" --variant "packing=$PACKING_LIB" \
  --variant "eight_tail=$EIGHT_TAIL_LIB" --variant "eight_small=$EIGHT_SMALL_LIB" \
  --cpu 6 --trials 12 --calls 4000000 --length 4 7 8 15 16 17 23 31 \
  --entry-offset 0 32 --output final-layout
```

The four-way shared run passed 228,168 oracle calls and recorded 864
timing samples. The matched variants produced the following code and
working-set sizes.

| Variant | Count VF/UF | Count | Blame | Object `.text` | Standalone `.text` | Standalone peak RSS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Main | 4/4 | 674 B | 1,024 B | 4,608 B | 8,736 B | 1,148 KiB |
| Packing | 4/4 | 674 B | 736 B | 3,008 B | 7,136 B | 1,148 KiB |
| Eight-tail | 8/2 | 578 B | 736 B | 2,912 B | 7,040 B | 1,152 KiB |
| Eight-small | 8/1 | 482 B | 736 B | 2,816 B | 6,944 B | 1,148 KiB |

| Whole count input | Eight-tail vs main | Eight-small vs main | Eight-small vs eight-tail |
| --- | ---: | ---: | ---: |
| git-t4100-apply3.patch | 1.442× [0.926, 1.730] | 1.448× [0.788, 1.593] | 0.925× [0.631, 1.302] |
| diff.c | 2.311× [1.437, 3.940] | 1.425× [0.915, 3.661] | 0.881× [0.324, 1.191] |
| twitter.json | 1.366× [0.800, 1.882] | 1.357× [0.619, 1.523] | 0.900× [0.629, 1.265] |

Both candidates improved the shared 31-, 32-, 33- and 65-byte groups
against main, with intervals above parity. No shared case had a
median interval entirely below parity against main. The four- and
eight-byte median ratios remained below parity for both candidates,
and the direct intervals comparing the candidates on the three whole
files all included parity. Eight-tail's 15-byte ratio against packing
was 0.661× [0.612, 0.738]. Main and packing have the same count symbol
bytes before relocation and different addresses in the shared driver.
At 33 bytes eight-small measured 0.877× [0.780, 0.995] against eight-tail.

[Final paired report](final-paired/results.json) · [Raw timings](final-paired/timing.tsv)

A separate [three-variant repeat](tail-paired/results.json) compared main,
packing and eight-tail. It measured eight-tail at 1.326× on the patch,
1.542× on `diff.c` and 1.531× on Twitter against main. Use the paired
command with only those three variants to reproduce it. The raw timings
are in [tail-paired/timing.tsv](tail-paired/timing.tsv).

Peak RSS by corpus was measured in separate, untimed standalone runs.
Use the four-way paired command with `--cpu 0 --trials 0 --rss-by-corpus
--output final-rss` in place of its timing options.

| Corpus | Main | Packing | Eight-tail | Eight-small |
| --- | ---: | ---: | ---: | ---: |
| Git patch | 692 KiB | 692 KiB | 688 KiB | 688 KiB |
| `diff.c` | 768 KiB | 768 KiB | 768 KiB | 768 KiB |
| Twitter JSON | 1,152 KiB | 1,152 KiB | 1,152 KiB | 1,152 KiB |

[Per-corpus memory report](final-rss/results.json)

The final fixed-address run recorded 768 samples. Each variant completed
12 trials at each length and phase, with four million calls per sample.

| Bytes | Entry offset | Eight-tail vs main | Eight-small vs main | Eight-tail vs packing | Eight-small vs packing |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | 0 | 0.676× [0.506, 1.022] | 1.049× [0.720, 1.351] | 0.660× [0.571, 1.098] | 1.159× [0.780, 1.439] |
| 4 | 32 | 1.027× [0.630, 1.683] | 1.352× [0.633, 1.764] | 1.144× [0.649, 1.674] | 1.217× [0.879, 1.885] |
| 7 | 0 | 1.522× [0.675, 2.118] | 1.029× [0.836, 2.291] | 0.965× [0.660, 1.569] | 1.014× [0.416, 1.366] |
| 7 | 32 | 1.046× [0.567, 1.446] | 1.003× [0.660, 1.788] | 1.061× [0.962, 1.469] | 1.048× [0.710, 1.726] |
| 8 | 0 | 0.982× [0.652, 1.871] | 1.346× [0.935, 2.003] | 0.898× [0.674, 1.510] | 1.030× [0.671, 1.665] |
| 8 | 32 | 0.913× [0.606, 1.426] | 0.988× [0.818, 1.409] | 1.251× [0.865, 1.664] | 1.054× [0.828, 2.032] |
| 15 | 0 | 0.979× [0.804, 1.241] | 0.777× [0.635, 1.266] | 1.050× [0.628, 1.891] | 0.957× [0.681, 1.127] |
| 15 | 32 | 0.900× [0.791, 1.270] | 0.831× [0.643, 1.070] | 0.799× [0.742, 0.963] | 0.727× [0.337, 1.016] |
| 16 | 0 | 1.105× [0.605, 1.336] | 0.983× [0.707, 1.316] | 1.401× [1.163, 1.842] | 1.678× [0.974, 2.270] |
| 16 | 32 | 1.093× [0.904, 1.540] | 1.000× [0.823, 1.207] | 1.807× [0.955, 2.475] | 1.077× [0.857, 2.494] |
| 17 | 0 | 1.145× [0.689, 1.504] | 1.331× [0.703, 1.736] | 0.759× [0.558, 1.252] | 1.087× [0.769, 1.263] |
| 17 | 32 | 1.303× [1.084, 1.994] | 1.080× [0.827, 1.487] | 1.465× [1.124, 2.181] | 1.182× [0.958, 1.402] |
| 23 | 0 | 1.062× [0.932, 1.494] | 1.092× [0.863, 1.253] | 1.534× [1.167, 2.350] | 1.481× [0.703, 2.613] |
| 23 | 32 | 1.096× [0.666, 1.824] | 1.112× [0.835, 1.329] | 1.265× [0.818, 1.515] | 1.200× [0.951, 1.556] |
| 31 | 0 | 1.106× [0.694, 1.506] | 1.232× [1.116, 1.334] | 0.893× [0.757, 1.979] | 1.357× [0.848, 1.685] |
| 31 | 32 | 1.132× [0.863, 1.623] | 1.154× [0.923, 1.949] | 1.075× [0.903, 1.277] | 0.993× [0.780, 1.334] |

Both native candidates had seven-byte medians at or above parity against
main in both entry phases. Their intervals against main reached or
exceeded parity throughout.
Eight-tail retained a loss against packing at 15 bytes in one phase and
its four-byte median varied from 0.676× to 1.027× against main. Main and
packing, whose count symbols match before relocation, also showed two
below-parity intervals against each other in this run. Eight-small's
intervals against both baselines reached or exceeded parity across these
phases, while its 15-byte medians remained below parity against main.
The measurements establish the wider count's throughput and size gains on
the tested workloads and leave small-trip regression risk unresolved.

For counts of 4 to 15 bytes, main and eight-tail run the same four-lane
loop body and reduction instructions. The loop is at offset `0x200`
from the main entry and `0x1a0` from the eight-tail entry. Their NOPs
before the loop are one byte and nine bytes respectively, so matching
function entry addresses leaves different loop alignment and padding.

[Final fixed-address report](final-layout/count-layout-results.json) · [Raw timings](final-layout/count-layout-timing.tsv)
