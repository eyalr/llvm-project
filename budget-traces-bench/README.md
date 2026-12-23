# Profile-guided placement with a fixed code budget

Experimental X86-64 evaluation against LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112 on a shared AMD EPYC 9V74, Linux. This branch is opt-in. The final size constraint uses the build scripts as well as the backend change.

## Final results

The layout that preserved cache-line offsets reduced linked .text by **6,013–6,016 bytes** (about 0.63%) and the library file by 5,816–5,880 bytes across 12 link orders. None needed a link fallback. All 1,752 measured function addresses matched the baseline modulo 64 in every layout. The main result is smaller code and less disturbance of unrelated loops. The speed advantage was small.

| Final two-library comparison | Speed ratio | 95% layout bootstrap | Six new layouts |
|---|---:|---:|---:|
| Eight application operations | 1.00322 | 0.99962–1.00683 | 1.00596 |
| Six held-out SQL queries | 1.00552 | 1.00070–1.01005 | 1.00752 |
| All nine SQL operations | 1.00535 | 1.00016–1.01095 | 1.00837 |
| All fourteen operations | 1.00421 | 1.00080–1.00778 | 1.00663 |

The SQLite subset overlaps the first two rows. Recursive SQL gained 2.71%, scan 2.04% and cJSON parsing 1.13%. SQL sorting lost 0.90% and LZ4 decompression lost 0.32%. Do not assume every workload improves.

In the three-library run (final.txt), the eight operations scored 1.00706 while a second main scored 1.00630. To investigate this bias I repeated the fourteen application tasks with just two libraries, reversing load order in separate processes on CPU 2, 64 randomized timing rounds per order and layout. The table uses the geometric mean of the two median ratios per task and layout. See balanced.txt for both directions and the per-layout results. Its last four rows give the aggregate, interval endpoints and new-layout result. The intervals are exploratory given the tuning and the single shared host.

The twenty loops scored 0.99979 in the three-library run, ranging from 0.99786 to 1.00184 per task. These loops were unchanged at the object level. The purpose of the offset constraint is to keep them stable when other code changes. The new seeds were 101, 203, 307, 409, 511 and 613. Sizes and address checks are in frozen-sizes.txt and frozen-addresses.txt. medians.tsv contains the three-library paired medians.

## How the experiment works

1. In MachineBlockPlacement, form maximal chains along existing fallthroughs after normal placement and tail merging. Use the highest block frequency as the chain frequency. Combine inter-chain edge weights and run ExtTSP on whole chains. Keep the entry first and require a better ExtTSP score on the original block edges. Skip unprofiled, size-optimized and unsupported functions. This policy is available through -budget-traces. It uses estimated instruction lengths.
2. Measure each assembled function with nm. fit.py recompiles with -budget-trace-function for eligible names when necessary. If any function still grows, retain the baseline object. This experiment assumes unique ELF function names and function sections. The scripts fail on unsupported symbol mappings or conservatively retain baseline objects. gate.py checks linked .text and the whole file, replacing oversize outputs with main. The compiler flag alone has no hard byte guarantee.
3. The optional final variant uses the baseline link as a layout reference. phase.py appends at most 63 bytes of x86 NOP padding per shortened function section. Each section now saves a multiple of 64 bytes. freeze records function order with nm, replays it through LLD, and compensates for the change in metadata before .text using a small read-only section. checkorder verifies function start offsets modulo 64 after linking. The 8 and 40 byte shifts are specific to these binaries. A different build may fail this check and needs recalibration. This is a prototype, with extra assembly and link work.

## Preliminary comparisons

The normal build saved 7,968 bytes of .text and 7,936 file bytes across six link orders. The backend trial shrank 99 functions and grew 16 of 1,752 measured functions. The second pass excluded all 16. SQLite's sqlite3VdbeExec shrank from 67,550 to 65,428 bytes. The unchanged loop object still saw speed swings from shifted link addresses.

| Six-layout screen | Eight application operations | Six unseen SQL queries | Twenty loops | Linked text delta |
|---|---:|---:|---:|---:|
| Profile chains, size checked | 0.9932 | 1.0025 | 1.0027 | -7968 |
| Padding cap alone | 0.9960 | 1.0025 | 0.9671 | -832 |
| Profile chains plus cap | 0.9951 | 1.0022 | 0.9568 | -8768 |

The cap is llc -max-bytes-for-alignment=7. In a separate diagnostic with LLD call-graph sorting disabled on both sides, preserving offsets brought all twenty individual loop ratios within 0.14% of main. The ordinary size-filtered layout in that same diagnostic ranged from 0.8068 to 1.2930. See controlled.txt. The final experiment uses the ordinary main link again.

## Interpreter checks

Using separately instrumented ceval.c from CPython 3.14.2 and lvm.c from Lua 5.4.8, the size-filtered layout saved 80 linked code bytes in each executable. The main dispatch functions have address-taken blocks and were intentionally skipped. Only helper functions shrank. Six-task ratios were 1.0002 and 1.0057 while duplicate-main controls scored 1.0081 and 1.0154. There is no convincing speedup here. Tasks use 65000 iterations for training and 400000 or 1500000 for evaluation. Branch, array and string tasks are held out. See py.txt, lua.txt and vms.txt.

## Measurement and reproduction

Ratios are main thread CPU time divided by candidate time, so higher is faster. For each library layout, the harness checks outputs and runs 64 randomized rounds per workload on each of two pinned logical CPUs after four warmups. It takes the median paired ratio within layout and geometric means over layouts and tasks. The copy column is a separately loaded identical main library. The layout intervals resample entire link orders and do not cover other processors, compilers or workload selection. The interpreter tests instead use process CPU time, 25 randomized rounds per CPU with one warmup. No hardware counters were used.

PGO training used a separate source buffer, 35 JSON records, and 5297 SQLite rows. Evaluation used SQLite source bytes, 80 records and 12000 rows, including six queries absent from training. LZ4 1.10.0, cJSON 1.7.18, xxHash 0.8.3 and SQLite 3.50.4 used identical profiled bitcode for all library variants. The opt-in llc was linked with matching LLVM 24 snapshot static libraries after recompiling MachineBlockPlacement.cpp. The default-off build reproduced all five main objects byte for byte. The machine verifier, four focused LLVM test commands, driver checksums, extra JSON and LZ4 round trips passed. The full LLVM and application test suites were not run.

In a clean copy of this directory use matching Clang, compiler-rt, llvm-profdata, llvm-objcopy, LLD, GNU binutils, Python 3.9+, taskset and the SQLite 3.50.4 amalgamation sqlite.c. Set PROFILE_RT to the absolute profile archive path if needed. Adjust CPU IDs as necessary. Run in order. Individual steps were exercised in the development workspace. The combined reproduction workflow was syntax checked.

    bash reproduce /path/to/main/llc /path/to/patched/llc
    bash phase-run
    python3 controlled.py
    bash validate
    bash balanced
    python3 balance.py
    python3 finalreport.py
    python3 extra.py

For the optional VMs, add Python-3.14.2.tar.xz and lua-5.4.8.tar.gz, then run the following.

    bash vmsetup
    LLC=/path/to/main/llc bash vms /path/to/patched/llc
    bash vmbench lua
    bash vmbench py

Run the LLVM regression test under llvm/test/CodeGen/X86/budget-traces.ll with llvm-lit. Results files include per-function size decisions, linked sizes, per-workload ratios and offset audits.
