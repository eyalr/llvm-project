# Intel X86 byte-pair measurements

The experiment compares LLVM main f5865e0e95fc1a54cb1ee9e2d124c573fb934e47 (December 25 snapshot), the earlier CodeGenPrepare implementation from 0c1645315be5039d13e1cf2829b0b2cb334c99b1 applied to the same snapshot, and this X86 backend change. The two relevant upstream translation units were unchanged from the original base. All three Release llc drivers used matching LLVM 24 Debian snapshot libraries and locally rebuilt CodeGenPrepare.cpp and X86FixupSetCC.cpp with -O2 -DNDEBUG. The host was a shared Intel Xeon Platinum 8573C VM. Training, optimized bitcode and scheduling use emeraldrapids.

## What changed

Two zero-extending byte loads, a shift and a merge can become a single word load in little-endian order. Big-endian order needs a swap. On Intel the scheduling model charges four micro-ops for MOVBE16 plus zero extension, the same as the original sequence. The three-instruction alternative loads a zero-extended word, uses BSWAP32 and shifts right by 16. It costs three modeled micro-ops and allows equal modeled latency. The rule still checks profile hotness, single uses, mask availability and dead condition flags. CodeGenPrepare stays unchanged. The operand-dependent XOR class is resolved using the actual machine instruction.

The separate [strict version](https://github.com/eyalr/llvm-project/tree/byte-count/x86-pgo-pairs-strict) requires latency and micro-op savings together. Its five profiled objects matched main on this target. It was checked separately and was not timed as a fourth compiler. The previous IR branch also produced byte-identical objects and linked libraries to main, giving a useful estimate of noise in the measurements.

## Observations

| Throughput | vs main | vs previous IR |
|---|---:|---:|
| SQLite 131072 rows, primary key | +0.94% | +0.62% |
| Covering index | −0.02% | −0.34% |
| Index then table | −0.66% | −0.09% |
| SQLite 262144 rows, primary key | −0.05% | +0.55% |
| Covering index | −0.28% | +1.06% |
| Index then table | −1.28% | −2.01% |
| Index then table, follow-up | −0.21% | −1.06% |

The initial larger index-then-table regression had an approximate 95% interval of −2.16% to −0.30% versus main. The follow-up interval was −1.23% to +0.86%. The smaller primary-key result was +0.03% to +1.98% versus main and −0.48% to +1.78% versus the IR version. Neither a broad speedup nor regression freedom has been established. Keep the full-width variant experimental.

The 14-operation mixed suite measured +0.13% versus main (−0.14% to +0.38%). Its duplicate main control measured −0.31%. SQLite speedtest1 main measured +0.80% (−1.04% to +2.67%) and verification hashes agreed. These suites used main as the baseline. All three compiler variants were included directly in the targeted lookup tests.

All 16 layouts preserved both linked .text and total file size. The SQLite object stayed at 976607 text bytes by GNU size. Each layout changed 121 text bytes inside sqlite3BtreeTableMoveto alone. The other profiled objects and all five unprofiled objects matched main byte for byte. There is no general binary-size guarantee from a local scheduling rule.

## Methods and limitations

Throughput factors in results/summary.txt are baseline time divided by candidate time. Each database uses eight layouts, all six loading orders, 5000 prepared lookups per round, three warmups, randomized execution order and checksum comparisons. The smaller database used 31 measured rounds per order. The larger used 21 and different layouts. The follow-up used 25 rounds, a new key stream, two CPU assignments and three cyclic orders on the same eight large layouts. It was added after seeing the slowdown. The mixed suite uses 64 rounds across two orders, with a duplicate main. SQLite speedtest1 uses 17 randomized process CPU pairs per layout with verification. The in-process suites measure thread CPU. Bootstrap intervals resample layouts and cannot capture all VM noise or generalize to other processors. Different link orders need not move every function.

Backend process CPU includes llc code generation with pass timers. It excludes frontend and link work. Each of six rounds launched three compilers concurrently on distinct pinned CPUs, rotating all permutations. All 90 object outputs were checked against their saved variants. The median paired ratio of total CPU summed across the five modules was +0.21% against main (−4.94% to +8.22%) and +6.63% against the previous IR branch (−5.81% to +13.48%). LZ4 alone was +6.45% versus main, with an interval spanning zero. SQLite peak RSS medians were 126902 KiB main, 126874 KiB previous and 126320 KiB new. The X86 pass alone took a median of 15.70 ms for SQLite versus 14.25 ms main and 13.10 ms previous. These data do not establish compile-time neutrality. Repeat on an isolated host before drawing conclusions about small overheads.

## Checks and reproduction

All four new MIR pipelines and the verifier passed. Existing bswap-vector.ll, bswap.ll, movbe.ll, setcc-logic.ll and setcc.ll passed their 17 RUN lines. Each of the five profiled candidate objects matched its machine-verified output. The executable test checked both target schedules on the Intel host with five functions, 65536 byte pairs, eight offsets including a guard page boundary and four masks. This exercises AMD-targeted code for correctness only. The full LLVM suite was not run.

Use a fresh scratch checkout with this directory beside llvm. Supply the SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h. Use matching LLVM tools including FileCheck, Clang with compiler-rt, llvm-profdata and llvm-mca, GNU binutils, Python 3.10+, curl and taskset. Adjust CPU IDs to your host and use an Emerald Rapids compatible Linux machine. The wrapper retrieves cJSON 1.7.18, LZ4 1.10.0, xxHash 0.8.3 and speedtest1. The stages ran individually. Application and compile tests overlapped on separate pinned CPUs. The combined wrapper runs them sequentially and was syntax checked.

    bash reproduce /path/to/main/llc /path/to/backend/llc /path/to/main/ld.lld /path/to/previous/llc

Read results/size as layout, main text and file bytes, candidate text and file bytes. The lookup operation IDs 0, 1 and 2 denote primary key, covering index and index followed by table lookup. The additional new_vs_both comparison uses the geometric mean of the two byte-identical controls.
