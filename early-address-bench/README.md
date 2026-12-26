# Early address computation on X86

Keep all four experiments disabled. The indexed hint improved lookups but crossed a padding boundary. Holding linked size fixed removed the consistent gain. The prior 3.87% was a hint versus NOP comparison on four layouts. It was never an end-to-end gain over main.

## Runtime change vs main

Positive is faster. The byte delta applies to both .text and file length on each of 16 linked layouts.

| Test | Cluster | Indexed | Compact | Balanced |
|---|---:|---:|---:|---:|
| 131072 rows, primary key | -0.69% | +1.30% | -0.78% | +0.09% |
| Covering index | +0.34% | +1.31% | -0.16% | -0.30% |
| Index then table | -0.68% | +1.47% | -0.04% | +0.22% |
| 262144 rows, primary key | +0.12% | +1.40% | -0.92% | +0.28% |
| Covering index | +0.49% | +1.24% | -0.42% | +0.28% |
| Index then table | -0.01% | +1.45% | -0.26% | -0.05% |
| SQLite speedtest1 | +0.95% | +1.53% | +0.75% | -0.01% |
| Mixed applications | -0.08% | -0.07% | -0.26% | +0.26% |
| Linked size | 0 B | +16 B | 0 B | 0 B |

Balanced primary-key 95% layout intervals were [-0.97%, +1.18%] and [-0.38%, +0.95%]. In that same comparison the previous early IR hint was +1.31% and +1.26%. Indexed primary intervals were [+0.55%, +1.96%] and [+0.80%, +2.04%]. Cluster regressed the smaller primary case and Compact showed a small negative mixed result. Exploratory intervals exclude some sources of uncertainty and have no adjustment for multiple comparisons.

On six fresh layouts with new query seeds, Balanced primary keys were +1.75% at 65536 rows and -1.09% at 524288 rows. Versus an equal-length NOP in the same binary the hint contributed +0.34% and +0.43%, both intervals spanning zero. See stable/results/extra.txt. The variation with workload argues against inferring prefetch profitability solely from block frequency.

## Code revisions on eyalr/llvm-project

* LLVM main f5865e0e95fc1a54cb1ee9e2d124c573fb934e47 and previous IR hint 8d1c6237ea0e98fb99e8d4be925711f0a7fe85bf with -x86-prefetch-indirect-loop.
* cluster/ uses byte-count/x86-early-address at bcaa86d1bd080c4c7079637e59ae2358a7e500c3. Move the second byte load before an independent shift after RA. No new operations, memory reordering or register changes.
* indexed/ uses byte-count/x86-indexed-prefetch at e1204d08a9b0830ec87c3f05ba077e046df76b39. Issue PREFETCHT0 with base plus index before the integer ADD when both successors access the byte.
* compact/ uses byte-count/x86-compact-address at 79081e8962cfe195bdd9d975726deba53e270f2c. Before RA, fold adjacent ordinary bytes using a word load, full-width swap and shift. In this binary that saves six bytes and the indexed hint costs five. The subsequent branches move by one byte.
* stable/ uses byte-count/x86-balanced-address at 1693af4c4b048addea4a2c5fabcc16e4e1afb34b. One diagnostic NOP restores the original branch positions for this encoding. There is no general size guarantee. This tests sensitivity to the instruction stream and layout together.

## Methods and limitations

Intel Xeon Platinum 8573C on a shared host. Selective LLVM 24 llc builds with rebuilt relevant source files, -O2 -DNDEBUG and matched snapshot libraries. Same training profile and input bitcode as the previous study. Clang -O3 -march=emeraldrapids, llc -O3 PIC with function sections, LLD. Each experiment reruns main and the prior hint. The earlier variants informed later experiments, including a small exploratory instruction encoding screen. The table reports compiler-generated binaries only.

Each results/final.txt includes runtime ratios main/candidate, main/previous and previous/candidate with 5000-draw layout bootstrap intervals. Operations 0, 1 and 2 follow the table order. Eight layouts per primary dataset, six library permutations, three warmups, then 31 or 21 randomized thread CPU rounds of 5000 prepared queries. Median by permutation then geometric means. Follow-up uses three cyclic orders and 17 rounds. Mixed results cover 14 operations across SQLite, cJSON, LZ4 and xxHash with two orders and a duplicate control. speedtest1 uses 17 randomized in-memory verified pairs per layout at size 3. See mixed.txt, speed.txt and audit.txt for details. Size columns are seed, main text/file and candidate text/file.

Backend CPU change vs main, positive means more CPU. Cluster +3.87% [-9.74%, +16.41%], Indexed +2.09% [-25.39%, +25.14%], Compact -2.66% [-16.56%, +44.45%], Balanced -11.94% [-17.50%, +29.08%]. These intervals are too wide to conclude compile neutrality or improvement. Six matched rounds rotate three processes across CPUs, with concurrent jobs. Median paired ratio of total llc process CPU over five modules. Frontend excluded. Peak RSS and selected pass times in compilation.csv. The fixup_s field measures LEA Fixup in the post-RA studies and Fixup SetCC in the other two.

All 360 timed outputs matched reference objects. All variants passed focused MIR FileCheck pipelines, machine verification across five PGO objects, disabled-option and unprofiled comparisons. Only SQLite changed. Lookup checksums and speedtest1 verification hashes matched. No full LLVM suite, no other host or independent training profile. These are feasibility experiments, not upstream-ready optimizations.

## Rerun

Use a scratch copy on x86-64 Linux with SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h, matching Clang, profiling runtime, llvm-profdata, FileCheck, LLD, GNU binutils, taskset, curl and Python 3. Build Release X86 llc for each revision. Adjust CPU IDs 0 through 8 to the host. Supply absolute executable paths in this order.

    bash reproduce MAIN_LLC PREVIOUS_LLC LD_LLD CLUSTER_LLC INDEXED_LLC COMPACT_LLC BALANCED_LLC

The wrapper fetches versioned workload sources, retrains and overwrites results. Stages were executed individually and the assembled wrapper syntax checked. The follow-up checks the measured instruction encodings before substituting a NOP. If toolchains produce different bytes, inspect disassembly before adapting the check.
