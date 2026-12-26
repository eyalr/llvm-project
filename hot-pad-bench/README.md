# Profile-guided caps on hot X86 block padding

Keep disabled. The measured policy saved 32 bytes in all 16 primary links, with no reliable aggregate speedup. A large training win reversed on different inputs. The same SQLite point lookup changed sign when only the link policy changed.

## What changed

LLVM main f5865e0e95fc1a54cb1ee9e2d124c573fb934e47 versus 0c921c3ea92dbf3407febaefa95070d639bf9a35. The late X86 LEA fixup pass already walks machine blocks and has profile frequencies. For selected functions, limit the bytes the assembler may spend on 16-byte alignment of hot blocks. Skip optsize, landing pads, blocks with their address taken and blocks with existing caps. No profile or no option leaves behavior unchanged. This prototype cannot distinguish every reason for alignment and is unsuitable for mandatory alignment contracts.

Use llc @layout.rsp to replay the fixed test profile. The repeatable hidden -x86-hot-pad-cap=function:bytes accepts 1 through 14, with * for a sweep. The first valid matching entry wins. Function names are build-specific. PGO determines block eligibility. The cap choices were made offline from training timings. The assembler skips an alignment when it would require too many bytes. No new padding is requested. Branch relaxation and downstream placement mean this is not a general guarantee of final file size.

## Training

Compared limits of 1, 4, 8 and 12 on all eligible functions with main. At 4 bytes the training SQLite point lookup was 8.86% slower. Follow-up builds changed one SQLite function at a time. sqlite3VdbeExec alone looked 12.53% faster in that training workload, with positive medians across all 16 trials. These trials reused the default linker ordering and do not represent 16 independent placements of the interpreter. See results/train.csv, isolated.csv and libs.csv. Chose a four-byte cap for sqlite3VdbeExec, parse_value and LZ4_compress_fast_extState based on this exploration. The replay profile was fixed before validation.

## Results on Intel Xeon Platinum 8573C

Speed change vs main, positive faster. The first two columns use the same inputs, order schedule and linker seeds. The last changes inputs and seeds.

| Workload | Default LLD ordering, 17671 rows | Shuffled, 17671 rows | Shuffled, 12000 rows |
|---|---:|---:|---:|
| SQLite point lookup | -1.67% | +1.17% | +3.65% |
| SQLite scan | -1.85% | +0.07% | -0.85% |
| SQLite sort | +0.52% | -0.82% | -0.57% |
| LZ4 compression | +1.45% | +0.87% | -0.78% |
| LZ4 decompression | -0.04% | +0.33% | -1.04% |
| cJSON | +0.42% | -0.16% | +0.98% |
| XXH64 | +0.18% | -0.08% | +0.02% |
| XXH3 | +0.09% | -0.73% | +0.01% |

See results/confirm.txt, paired.txt and stress.txt in that order. Each triple gives geometric mean speed and 95% bootstrap bounds across eight layout seeds. The columns in each file compare main to the three-function candidate, SQLite-only change, broad four-byte cap and a baseline copy. Five cyclic library placements using five input sizes, 23 randomized measured rounds after warmup. The copy sometimes differs by over 1%, so small differences need caution. Experiments were run at different times on a shared host. There is no multiple-comparison adjustment.

Default LLD call-graph sorting partly defeats section shuffling. In the primary benchmarks 15 of 16 main binaries put sqlite3VdbeExec at the same relative address. The shuffled columns explicitly disable call-graph sorting. Measured symbol addresses are in results/audit.txt, paired-locations.txt and locations.txt. A shuffle seed alone is insufficient evidence of layout diversity.

### Other checks

* Primary mixed suite of 14 operations, geometric mean -0.06% (layout interval -0.36% to +0.19%). SQLite scan -3.56%, point lookup +1.97%. Verified in-memory speedtest1 -0.63% (-2.00% to +0.56%). See mixed.txt and speed.txt.
* Random prepared primary-key queries +0.19% at 131072 rows and -1.04% at 262144. Six permutations, 31 or 21 measured rounds of 5000 queries, thread CPU and matching checksums. In final.txt new is main/candidate, old is main/broad, new_vs_old is broad/candidate. Operations 0, 1, 2 are primary, covering index and index then table.
* Standalone libraries across 12 independently shuffled links and four inputs each showed cJSON +0.14%, LZ4 compression +0.60% and decompression -0.08%. The duplicate control measured +0.68%, +0.35% and -0.20% respectively. cJSON files shrank 16 bytes. LZ4 files shrank 16 bytes twice and stayed unchanged ten times. See single.txt, operations 0 through 2 respectively.
* Main to candidate linked .text and file sizes fell by 32 bytes each across the 16 primary links. The changed function sections shrank 16, 16 and 10 bytes respectively in profile order. The object audit compared decoded non-padding instructions and normalized local branch offsets. It does not prove relocation equivalence. No changed xxHash or kernel code.
* Five focused MIR pipelines, machine verification, profile-off and option-off object comparisons passed. All 90 timed compiler outputs matched references. No full LLVM test suite.
* Six matched rounds of backend compilation rotated CPUs. Median total llc process CPU -6.89% with paired bootstrap interval -12.05% to +10.68%. SQLite median peak RSS 126442 vs 126420 KiB. No reliable evidence of a compile speedup or neutrality. Training requires additional builds and measurements, excluded from replay cost. Frontend excluded.

## Reproduction

Used selective LLVM 24 builds with relevant sources rebuilt at -O2 -DNDEBUG and matching snapshot libraries. Shared PGO bitcode from the previous study. Clang -O3 -march=emeraldrapids and llc -O3 PIC with function sections. Use an expendable copy of this directory on x86-64 Linux with SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h, matching Clang, profiling runtime, llvm-profdata, FileCheck, LLD, GNU binutils, Python 3, taskset and curl. Adjust CPU assignments 0 through 8. Build Release X86 llc for the two revisions. Supply absolute paths.

    bash reproduce MAIN_LLC CANDIDATE_LLC LD_LLD

The driver downloads pinned sources, retrains, runs the sweeps, replays the recorded choices and overwrites results. The stages were run separately with some concurrent jobs. The assembled driver was syntax checked. Reruns may differ with host, profile or toolchain.
