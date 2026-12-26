# Does a delayed load justify an indexed prefetch?

Keep this opt-in experiment disabled. The profile identified a genuinely slower first read, but that alone did not predict a profitable transformation. The size-neutral X86 version regressed primary-key lookups at the largest tested size. Block hotness and measured delay both miss how much useful work can overlap a prefetch.

## Measurements on Intel Xeon Platinum 8573C

The runtime table shows speed change versus main, positive faster. Each line uses prepared SQLite statements and thread CPU. The middle two sizes use eight layouts each, the outer two six additional shuffled layouts each with new query seeds.

| Rows | Primary key | Covering index | Index then table |
|---:|---:|---:|---:|
| 65536 | -0.37% | +0.16% | -0.72% |
| 131072 | -0.46% | +0.09% | -0.13% |
| 262144 | -0.66% | -0.11% | -0.16% |
| 524288 | -1.60% | +0.47% | -0.60% |

The 524288-row primary-key 95% layout interval was [-2.68%, -0.32%]. The prior IR prefetch measured +1.50% and +1.47% on the middle two primary cases, costing 16 bytes. Even the covering-index control improved 0.82% and 1.07% for that earlier version, despite bypassing the sampled path. Whole-binary effects or measurement bias may account for some of that apparent gain. Mixed SQLite, LZ4, cJSON and xxHash operations measured -0.07%, verified SQLite speedtest1 +0.27%, both inconclusive. Only sqlite.o changed. Linked .text and file sizes matched main on all 16 primary layouts.

## Profile and limitations

The host allowed a software perf event but did not expose hardware cycles or raw load-latency events. These are software timing observations, not PEBS or cache-miss counts. Two separate single-threaded instrumented binaries sample the byte at the offset table and the dependent byte at the cell. The probe saves clobbered registers and reads the address twice with fenced timestamps, then executes the original code. The first read minus the immediate repeat is a proxy for excess delay in TSC ticks. Instrumentation changes scheduling, warms data and can suppress overlap. Comparisons above use uninstrumented binaries.

Training sampled every 127 visits on a 262144-row database, discarding pairs with either interval >=2048 ticks. The cell had 13228/135378 observations with >=64 ticks excess (9.77%), versus 4309/135370 at the offset table (3.18%). Separate sampling every 251 visits with different keys found 0.56% for primary-key cell reads at 4096 rows and 18.54% at 524288. There was substantial run-to-run variation even at the same size. The covering-index operation left the sampling countdown unchanged. See results/latency.csv, results/survey.csv and collect.log.

The compiler consumes a repeatable hidden -x86-load-latency=function:block:samples:slow option via latency.rsp. The site must also be PGO-hot and meet the structural checks, with >=1024 samples and >=5% slow. These are exploratory thresholds. The profile pins a pre-RA block number and the probe pins an assembly pattern to this build. Regenerate and inspect the mapping when switching compiler, source or flags. This single-site experiment does not establish a general selection policy. It combines a new instruction choice with latency gating. It does not isolate gating from that choice.

The X86 experiment replaces two adjacent byte loads and a shift/combine with MOVBE16 and zero extension. An indexed hint runs before the address add when both successor paths read the byte. The smaller decode pays for the hint on this build. Other encodings may grow. The separate 4096-row profile (88/20030) left the entire SQLite object identical to main.

## Verification and cost

All eight focused MIR pipelines passed, including low-count, low-rate, stale-block, malformed, impossible-count and unsupported-target controls. Machine verification passed for five PGO modules. Disabled and unprofiled comparisons matched main. All 90 timed outputs matched reference objects, lookup sums agreed and speedtest1 hashes matched. No full LLVM suite.

Six paired compiler rounds rotating three pinned processes gave +8.76% summed llc process CPU vs main, 95% bootstrap interval [-5.42%, +26.85%]. Frontend excluded. SQLite Fixup SetCC median time rose from 12.65 to 14.30 ms. SQLite median peak RSS was 126770 vs 126470 KiB. This shared host ran concurrent jobs. Compile neutrality is unproven.

## How to read the data

results/final.txt gives geometric mean main/candidate, main/previous and previous/candidate runtime ratios with 5000-draw bootstrap intervals by layout. Operations 0, 1 and 2 follow the table. Six library placement permutations, three warmups, 31 or 21 rounds of 5000 queries with randomized invocation order. results/extra.txt uses three cyclic placements and 17 rounds, comparing main, candidate and an equal-size NOP copy. The intervals are exploratory, unadjusted for multiple tests. Compiler ratios are candidate/comparator, higher costs more.

## In-place control

paired.py and paired.inc run one single-threaded benchmark library and database at a time. Between timings they change only the five hint bytes in the private mapping of the benchmark's own generated library. The page is writable during the change and executable during the run. A warmup precedes each timed batch. Two independent control labels execute identical NOP bytes. The initial 24-round random ordering showed control drift. balanced/ repeats with different keys, 60 rounds per operation and layout, and all six orders equally represented. The measured contrast is geometric mean NOP time divided by hint time, summarized by median within layout, then geometric mean across eight layouts.

The balanced new primary-key hint measured +1.64% and +1.87% versus NOP at 262144 and 524288 rows. The earlier IR hint measured +0.66% and +0.47%. Some controls still move, particularly the prior variant on the bypassed covering-index path. The in-place result measures the incremental effect in one instruction stream and does not translate directly to a gain over main. The NOP version still executes the changed decode and has the same branch layout. Neither the controls nor these data establish that cache misses alone explain the differences.

## Reproduction

Pinned LLVM main f5865e0e95fc1a54cb1ee9e2d124c573fb934e47, prior 8d1c6237ea0e98fb99e8d4be925711f0a7fe85bf, candidate 4b99214c7aedbfbb159eeb71ba833b8588633b1d. Selective LLVM 24 builds with changed units rebuilt at -O2 -DNDEBUG and matching snapshot libraries. Shared PGO bitcode from the prior study, Clang -O3 -march=emeraldrapids, llc -O3 PIC and function sections, LLD.

Use a disposable copy on Linux x86-64 with SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h. Supply matching clang, profiling runtime, llvm-profdata, FileCheck, LLD, GNU binutils, Python 3, curl and taskset. Adjust CPU assignments 0 through 8 for the host. Build X86 Release llc from each revision. Use absolute paths in this order.

    bash reproduce MAIN_LLC PRIOR_LLC LD_LLD CANDIDATE_LLC

The driver downloads versioned workload sources, retrains, samples and overwrites results. Stages were run individually. The assembled wrapper was syntax checked. Inspect the assembly match and the machine block number before reuse. The probe assumes the measured Linux x86-64 register and flag liveness. The in-place experiment requires permission to change protections on the test library mapping. For another build, recheck the guarded instruction signatures before running the paired controls.
