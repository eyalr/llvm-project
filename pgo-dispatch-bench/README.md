# Profile-guided layout inside large functions

The selective change saves space but does not establish a speedup. Keep it experimental. LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112, AMD EPYC 9V74, Linux x86-64. This branch is independent of the linker padding experiments.

## What changed

The hidden llc flag -ext-tsp-hot-dispatch selects LLVM's existing ExtTSP basic block layout for non-size-optimized profiled functions with at least 64 machine blocks, a positive entry count, and a branch with at least 16 successors executed at least as frequently as the function entry. The thresholds are experimental. This is a new selection policy for the existing placement algorithm. The comparison uses identical PGO bitcode in both builds.

SQLite's sqlite3VdbeExec fell from 67,550 to 65,861 bytes and sqlite3ExprCodeTarget from 6,995 to 6,801. The combined shared library saved 1,872 bytes of .text and 1,872 bytes on disk in all 18 reported layouts. Object code for LZ4, cJSON, xxHash and the kernels matched main byte for byte, though linked addresses can still change. With the new flag off all five objects matched main.

## Performance

Each number is the geometric mean of main time divided by candidate time. Higher is faster.

| Evaluation | Selective ExtTSP | Stock full ExtTSP |
|---|---:|---:|
| Eight application operations, eight link orders | 0.9952 | 0.9962 |
| Six new SQLite queries, six other link orders | 0.9959 | 1.0126 |
| Eight operations, four verified offsets | 1.0012 | unmeasured |
| Six new SQLite queries, four verified offsets | 0.9984 | unmeasured |

The original eight operations cover LZ4 compression and decompression, cJSON parsing, XXH64, XXH3, SQLite scan, sort and lookup. The additional queries cover a self-join, count distinct, LIKE, a recursive query, range arithmetic and ORDER BY. On the original layouts, selective placement lost 1.99% on SQLite lookup. The controlled offset sweep gave 1.0038x for that operation, with ratios spanning 0.9538–1.0504. Do not infer a stable benefit from the best layout.

LLD call-graph ordering put the interpreter at the same cache-line offset in seven of the first eight links. The attempted leading padding sweep in offsets.txt also failed to produce four distinct phases. The decisive sweep disabled call-graph ordering and inserted an aligned input before SQLite. addresses.txt gives actual addresses ending in b0, c0, d0 and e0. main64 and hot64 additionally set the interpreter section alignment to 64 via llvm-objcopy. That intervention yielded 1.0025x on the eight operations and 0.9959x on the six additional queries for hot64.

## Other experiments

- stock.txt compares ExtTSP, ExtTSP with 128-byte distances, and splitting machine functions into hot and cold sections. Splitting gave 1.0024x but increased file size by about 24 KB.
- exploratory.txt compares enabling ExtTSP only on large profiled functions and a variant removing zero-estimated-count edges from the scoring. partition.txt covers stable hot-first partitioning and combining it with ExtTSP's cold order. These four screening prototypes are documented by their results only. None produced a convincing broad speedup.
- block-counts.txt lists machine blocks and blocks estimated to have zero executions. The SQLite interpreter had 2098 of 3039, and LZ4_compress_fast_extState had 200 of 258. Estimates can round down to zero.
- footprint.txt lists variant, function, sampled PCs counted, number of 64-byte lines covering 90% of samples and number of pages covering 90% and 99%. Timer samples on the unsplit main compressor concentrated 90% of execution in five lines. These are coverage estimates, not hardware miss counters. Split variants count only the named symbol.
- sizes.txt lists variant, layout ID, baseline text, text delta, baseline file size and file delta. Timing tables list overall ratios by variant followed by the first candidate's individual layout ratios.

## Method and reproduction

I built llc against matching Debian snapshot static libraries and recompiled MachineBlockPlacement.cpp for the candidate. The test commands for the new dispatch case passed, including the block limit and missing profile controls. The machine verifier ran on all five candidate modules. I did not run the full LLVM regression suite.

The harness trains LLVM IR instrumentation on separate data, 5297 SQLite rows and different JSON, then builds all evaluation objects with the same profile. Evaluation uses 12000 SQLite rows and SQLite source bytes. Each layout uses three pinned CPUs, 64 rounds each, randomized order and thread CPU timing. Ratios are medians within layout, then geometric means across layouts and workloads. A shared host and varying code addresses limit the precision. The driver checks result checksums and LZ4 round trips. JSON validation is limited to successful parsing.

Place SQLite 3.50.4 amalgamation sqlite.c in this directory. Use matching Clang, compiler-rt, LLD, llvm-profdata, llvm-objcopy, GNU binutils, Python 3 and taskset. Adjust CPU IDs if needed. Set PROFILE_RT to the absolute path of the Clang profile runtime if needed. Run from a clean checkout.

    bash reproduce /path/to/main/llc /path/to/patched/llc

This runs the primary selective patch, stock controls, additional queries and controlled offset experiments. The script fetches the other benchmark inputs and checks the SQLite SHA-256. The optional footprint sampler uses functions.h generated by taking driver.c up to but excluding main and links with -ldl -lrt. The individual build and benchmark steps ran in the development workspace. The packaged end-to-end wrapper was syntax checked.
