# Profile-guided selection of byte-swapping loads on x86-64

Experimental branch based on LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112.
Keep this as a research result. The size saving replicated. A general speedup and compile-time neutrality have yet to be demonstrated.

## Selection

In a sample of a SQLite join, 5.5% of recorded PCs landed on the second byte load in sqlite3BtreeTableMoveto (results/hot.txt). Samples identify a candidate and do not measure instruction latency. CodeGenPrepare uses the existing profile summary and block frequency to choose the form before SelectionDAG. The compiler needs no external PC trace. With a hot block, legal i16 swap and load, and a short local chain of simple one-use loads, it forms an i16 load and llvm.bswap.i16 followed by zero extension. No new flag. The experimental behavior is active for qualifying PGO code on this branch.

In the indexed lookup, main emits two movzbl instructions, shll and orl. The candidate emits movbew into a 16-bit subregister, followed by the existing mask. This choice can have different register dependencies and scheduling costs. The matcher found seven sites in SQLite. Their enclosing functions are getCellInfo, sqlite3BtreeTableMoveto, sqlite3BtreeIndexMoveto, pageFindSlot and sqlite3BtreeDelete. The final guarded build produced identical objects to the pilot used for the first runs.

## Results

Runtime factors are main CPU time divided by candidate CPU time. Above one means faster. Intervals are approximate 95% bootstrap intervals over link layouts, conditional on this machine and these inputs. Load order, heap placement, host contention and instruction addresses can still affect small differences.

| Workload | Factor | Layout interval |
|---|---:|---:|
| 14 operations, SQLite, cJSON, LZ4 and xxHash | 0.99841 | 0.99389–1.00351 |
| SQLite speedtest1 main, in memory | 1.00483 | 0.99966–1.01073 |
| 131072 rows, rowid | 1.01941 | 1.00928–1.03065 |
| Same, covering index | 1.00347 | 0.99153–1.01962 |
| Same, index then table | 0.99555 | 0.97970–1.01689 |
| 262144 rows, rowid | 0.98407 | 0.96439–1.00318 |
| Same, covering index | 0.96541 | 0.95115–0.98044 |
| Same, index then table | 0.97450 | 0.96455–0.98412 |

The first eight layouts used natural order and seven shuffles. The larger database used eight new shuffles, different keys and a different pinned CPU. Both lookup runs kept the candidate second and swapped the two identical main copies. The following repeat of the larger database rotates all six loading orders and compares against the geometric mean of the two main copies. See results/rotate.txt for both comparisons.

| All loading orders | Factor | Layout interval |
|---|---:|---:|
| Rowid | 1.01385 | 1.00417–1.02425 |
| Covering index | 0.99037 | 0.98347–0.99796 |
| Index then table | 0.99063 | 0.98230–0.99800 |


The harness does 5000 prepared lookups per round, checks results and randomizes execution order. It uses thread CPU, three warmups and 31 or 21 measured rounds per order. The mixed suite uses 64 measured rounds in two orders after four warmups, with a duplicate baseline factor of 0.99802. Six SQL queries were held out of training. speedtest1 uses 17 paired process CPU measurements per layout with identical verification hashes. CSV files give per-layout medians or individual timings.

SQLite object text (GNU size) fell from 980761 to 980719 bytes. Shared-library .text and total file length both fell by 48 bytes in each of 16 layouts. Size files list seed, main text and file size, candidate text and file size. Four other profiled modules (cJSON, xxHash, LZ4, kernels) and all five plain objects matched main byte for byte. Identical code can move within the linked image.

## Compilation and validation

On a shared AMD EPYC 9V74 VM, both llc drivers used matching LLVM 24 snapshot libraries and CodeGenPrepare.cpp rebuilt at -O2 -DNDEBUG. Measurements cover backend process CPU only, using the same optimized bitcode. In results/summary.txt compile ratios are candidate/main, so lower is better. Five SQLite pairs in parallel workers had a median ratio of 1.0683 (0.8772–1.1622). Six simultaneous pairs with CPU assignments exchanged and -time-passes measured 1.00518 (0.97206–1.06896). CodeGenPrepare averaged 244.2 vs 256.7 ms in the latter, about 2.2% of total CPU. These noisy samples cannot rule out extra cost. Every timing run checked object identity against the corresponding saved output.

The four FileCheck pipelines in llvm/test/CodeGen/X86/hot-byte-pair.ll passed. The machine verifier passed on all ten candidate objects. The exhaustive test covered 65536 byte pairs at eight offsets including a protected page boundary. The full LLVM suite was not run.

## Reproduce

Use a clean scratch copy of this directory inside the checkout. Provide SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h. Build matching main and patched llc with X86 enabled. Use matching clang, compiler-rt, llvm-profdata, LLD, GNU binutils, curl, Python 3.10+ and taskset on a znver4-compatible Linux machine with CPUs 1–7 or adjust affinity. The script downloads cJSON 1.7.18, LZ4 1.10.0, xxHash 0.8.3 and SQLite speedtest1. Pass the actual ld.lld path. The stages ran individually with reused PGO bitcode. The combined wrapper was syntax checked.

    bash reproduce /path/to/main/llc /path/to/patched/llc /path/to/ld.lld
