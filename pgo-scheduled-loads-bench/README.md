# Scheduling-aware selection for hot big-endian byte pairs

This experimental branch is based on LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112. The comparison includes the earlier byte-pair experiment at 7d5bc2569f8a2f378552ea8ab055d9d2aebd091f. The new rule preserves the main binary layout and retains a small primary-key lookup gain. The evidence for a general speedup is weak.

## How the compiler chooses

CodeGenPrepare matches a pair of adjacent simple byte loads in a PGO-hot x86-64 block. It requires one masked consumer feeding an address and a zero-extended 16-bit mask defined outside the block. A local mask load can overlap the original byte decoding and hide its cost. The single-use restrictions bound live ranges but do not measure register pressure after allocation. These gates came from inspecting SQLite, so the workloads are development evidence.

The implementation queries the function subtarget's MCSchedModel. It models the two independent byte loads in parallel and charges both for micro-ops. The swapped load pays for a conservative zero extension, even if the mask makes it redundant. Both latency and micro-ops must improve and all five scheduling classes must have usable fixed costs. On znver4 LLVM estimates 7 to 5 cycles and 4 to 2 micro-ops. See results/model.txt. These estimates omit resource contention and partial-register dependencies. A Skylake test rejects the combination despite MOVBE availability.

This is an IR preparation rule ahead of SelectionDAG. The prototype resolves five opcode names once per process when a qualifying pattern reaches the cost check. A production implementation should move the query behind an X86 target hook with generated opcode constants. The change is active for qualifying profiled code in this branch.

## Paired CPU results

Throughput change from main. Positive is faster. Intervals in results/summary.txt use 5000 layout bootstrap samples. Each cell uses the median paired ratio per order, followed by geometric means over six permutations of the three libraries and eight layouts.

| SQLite workload | Earlier patch | New rule | New 95% interval |
|---|---:|---:|---:|
| 131072 rows, primary key | +2.27% | +1.22% | +0.08 to +2.04% |
| Covering index | +0.26% | +0.06% | −0.85 to +1.03% |
| Index then table | +0.07% | +0.40% | −0.27 to +1.06% |
| 262144 rows, primary key | +0.63% | +0.67% | −0.18 to +1.57% |
| Covering index | −1.46% | −0.47% | −1.17 to +0.33% |
| Index then table | −0.29% | +0.37% | −0.41 to +1.29% |

The smaller case used natural order plus seven section shuffles, 31 measured rounds per order. The larger used eight other shuffles, different keys and 21 rounds. Each round checks results and randomizes execution of 5000 prepared lookups per library. Three warmups. Thread CPU on a shared AMD EPYC 9V74 VM. The layout intervals do not capture all noise. Most shuffles placed the changed function at the same address.

SQLite speedtest1 main with verification was +0.16% (−0.49 to +0.90%), 17 randomized process CPU pairs per layout. The mixed suite was +0.24% (−0.27 to +0.72%). Its duplicate main control was +0.25%. This suite covers SQLite, LZ4, cJSON and xxHash with 64 measured thread CPU rounds in two library orders across the first eight layouts. See results/mixed.txt for individual operations.

## What actually changed

All 16 links have the same .text and file size as main. In each, exactly 126 text bytes differ, all inside the 5268-byte sqlite3BtreeTableMoveto. The entire remaining text, including sqlite3BtreeIndexMoveto, is byte-identical. See verify.py and results/verify.txt. GNU size reports 980761 text bytes for both SQLite objects. All four other profiled objects and all five unprofiled objects matched main byte for byte.

A separate source-instrumented SQLite build (-O0) counted calls during 5000 lookups at each size after initialization. The covering query made 5000 calls to sqlite3BtreeIndexMoveto and zero calls to the changed table function. The two other queries each made 5000 table calls. See results/calls.txt. This supports treating the residual covering-index difference cautiously. It cannot establish zero regression on other databases.

## Compile measurements and tests

Both llc builds linked matching LLVM 24 snapshot libraries with CodeGenPrepare.cpp compiled at -O2 -DNDEBUG. Timings measure backend process CPU for identical optimized bitcode, excluding the frontend and linker. Each pair ran concurrently on pinned CPUs with assignments rotated. Every timed object was checked against its saved output. The first series used -time-passes and overlapped other work. The SQLite repeat omitted pass timers and ran after application benchmarks and verification. The host was shared in both series. Zero prepare_s in the repeat means unavailable.

The median SQLite paired CPU change was +0.91% (bootstrap interval −1.98% to +1.68%). The repeat without timers was +2.10% (−12.71% to +13.24%). Six pairs each. CodeGenPrepare itself measured +3.39% (−4.06% to +10.93%) with timers. The compile-time goal remains open. The benchmark does not establish neutrality and is too noisy to assign the increase to one cause.

Five focused FileCheck pipelines passed. The SQLite machine verifier passed. The exhaustive test checked 2097152 combinations of byte values, offsets and masks including the end of a readable page. The nontemporal negative case was tested through CodeGenPrepare. Both matched main and candidate trap during subsequent DAG selection for this synthetic nontemporal case, so the assembly and executable checks strip that annotation. The full LLVM suite was not run.

## Reproduction

In a scratch copy of this directory, provide SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h. Build three X86-enabled llc binaries and main ld.lld. Use matching clang, compiler-rt, llvm-profdata, llvm-mca, GNU binutils, Python 3.10+, curl and taskset on znver4-compatible Linux. Adjust CPU IDs if necessary. The wrapper downloads cJSON 1.7.18, LZ4 1.10.0, xxHash 0.8.3 and speedtest1. Training uses a smaller dataset and different inputs. The stages ran separately, reusing profiled bitcode and previous linked libraries. The combined script was syntax checked.

    bash reproduce /path/to/main/llc /path/to/new/llc /path/to/ld.lld /path/to/previous/llc
