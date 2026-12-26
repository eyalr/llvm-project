# One prefetch on a hot B-tree path

Keep this experimental and off by default. Only the early hint showed a repeatable primary-key improvement here. It cost 16 bytes. Neither size-neutral variant established a gain on both database sizes.

Both arms of a hot branch read from the same computed address. Start bringing the line into cache before the branch, leaving the demand loads in place. The profile tells us the block is hot, but does not measure cache misses. Each variant emitted one PREFETCHT0 in sqlite3BtreeTableMoveto.

| Speed change vs main | Early | Early + prior | Late X86 |
|---|---:|---:|---:|
| Primary key, 131072 rows | +1.28% | -0.79% | +0.66% |
| Covering index | -0.27% | +0.85% | -0.54% |
| Index then table | +0.65% | +0.63% | +0.52% |
| Primary key, 262144 rows | +1.86% | -0.21% | -0.09% |
| Covering index | +0.39% | -0.44% | +0.21% |
| Index then table | +1.24% | -0.16% | +0.03% |
| 14 mixed operations | +0.14% | +0.09% | +0.01% |
| SQLite speedtest1 main | -0.04% | -0.28% | -0.51% |
| Linked .text and file delta each, all 16 layouts | +16 B | 0 B | 0 B |
| Backend CPU change, positive costs more | +1.84% | -2.92% | -0.77% |

Early primary-key 95% layout intervals were [+0.32%, +2.28%] and [+0.31%, +3.31%]. Against the previous X86 branch the gains were 1.78% and 1.83%. Both late primary-key intervals include zero. The late speedtest1 interval spans -1.91% to +0.78%. Compile CPU intervals span [-17.5%, +16.9%], [-12.9%, +21.4%] and [-13.1%, +20.9%]. Small regressions remain possible. No fixed-size guarantee on other inputs.

## Revisions and implementation

* Main f5865e0e95fc1a54cb1ee9e2d124c573fb934e47 and previous Intel branch 2002340e5f10cdddd587aae74b368e2709fbc01f.
* Early 8d1c6237ea0e98fb99e8d4be925711f0a7fe85bf on byte-count/indirect-prefetch. CodeGenPrepare freezes the pointer for llvm.prefetch in a hot loop with a masked byte-derived index and invariant branch. Enable with -x86-prefetch-indirect-loop. See results/.
* Combined 3d9067720dc5cedd3e776d686ee1411f838e83e1 on byte-count/indirect-prefetch-combined adds the same change to the prior Intel branch. See combo/results/.
* Late 41c124091b6598b2de39b7257d5b5d62ca9fa91f on byte-count/x86-register-prefetch. Experimental hook in X86FixupSetCC reuses a ready register after ADD64rr. Enable with -x86-prefetch-indirect-address. The four bytes fit into existing padding here. See post/results/.

## Measurements

Shared Intel Xeon Platinum 8573C. Selective LLVM 24 llc builds with rebuilt relevant units and matched snapshot libraries. Used shared PGO bitcode from the previous training run. Clang -O3 -march=emeraldrapids, PIC, llc -O3 with function sections, LLD. Each experiment reruns main and previous. This is one machine and one profile.

In final.txt, runtime columns new and old divide main CPU by candidate and previous CPU respectively. new_vs_old divides previous by candidate. Each triple gives estimate and 95% bootstrap endpoints. Lookup and hold use different keys and eight layouts each. Operations 0/1/2 follow the table order. Six permutations of library placement, three warmups then 31 or 21 measured rounds of 5000 prepared queries each. Thread CPU, randomized execution order, matching result checksums. Median ratios per permutation, geometric means across orders and layouts, 5000 bootstrap draws by layout. Exploratory intervals without multiple-comparison adjustment.

mixed.txt covers SQLite, cJSON, LZ4 and xxHash with two load orders and a duplicate baseline. speed.txt covers 17 randomized verified in-memory speedtest1 pairs per layout at size 3. size columns are seed, main text, main file, candidate text, candidate file in bytes.

matched.py replaces just the hint in copies of four larger-database layouts with an equal-length NOP. Three cyclic placements, 15 rounds each. matched.txt gives operation, geometric mean speed vs two NOP copies, then their mutual ratio. Primary gains of 3.87%, 0.59% and 2.22% measure the hint within each generated layout. The duplicate controls differ by up to about 1%. This cannot predict net gains vs main because scheduling, padding and register choices can also change.

Six matched compiler rounds rotate three processes across CPUs. compilation.csv contains llc process CPU, peak RSS and selected pass timing. Compare summed CPU per round using median paired ratios. Shared machine and concurrent jobs add substantial noise. Frontend cost excluded. All 270 timed objects matched expected bytes. Machine verifier and disabled-option comparisons passed for all five profiled modules per variant. Both standalone options also matched main on five unprofiled inputs. Focused IR and MIR tests passed. No full LLVM suite.

## Rerun

Use a disposable copy of this directory on Linux x86-64. Supply SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h. The wrapper checks the C file digest and downloads pinned workload sources. Install matching Clang, profiling runtime, llvm-profdata, FileCheck, LLD, GNU binutils, taskset, curl and Python 3. Adjust CPU numbers for the host. Build an X86 Release llc for each revision above. Run from this directory with absolute executable paths in this order.

    bash reproduce MAIN_LLC EARLY_LLC PREVIOUS_LLC COMBINED_LLC LD_LLD LATE_LLC

The wrapper regenerates training data and overwrites results. The individual stages were run separately and the assembled wrapper syntax checked. Different toolchains or profiles may change instruction bytes and trigger the matched.py guard. Inspect disassembly before adjusting it. For the next experiment, constrain early address formation and test across independent profiles on an isolated host.
