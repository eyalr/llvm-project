# Profile-guided interpreter dispatch in LLVM

Experimental opt plugin for Linux x86-64. Leave this off by default. CPython with a smaller alignment budget is the most promising combination. There is no clear independent benefit from specializing dispatch across these three interpreters.

## Final comparison

Throughput ratios relative to LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112 on one shared AMD EPYC 9V74. Larger is better. Changes in linked .text are in bytes.

| Interpreter and configuration | All six | Related | Held out | .text delta | File delta |
|---|---:|---:|---:|---:|---:|
| CPython 3.14.2, padding limit only | 1.0230 | 1.0061 | 1.0402 | -2256 | -2240 |
| CPython, padding limit and four guards | 1.0316 | 1.0146 | 1.0489 | -2128 | -2112 |
| Lua 5.4.8, fourth prediction only | 1.0164 | 1.0254 | 1.0076 | -1344 | -1344 |
| Lua, four guards | 1.0109 | 1.0086 | 1.0131 | +304 | +304 |
| SQLite 3.50.4, top prediction | 0.9937 | 1.0031 | 0.9844 | +1392 | +1392 |
| SQLite, four guards | 0.9778 | 0.9715 | 0.9842 | +3776 | +3776 |

CPython's combined result was also 1.0296 in a 31-round screen. In the final 41 rounds its bootstrap 95% range was 1.003–1.080 against main and 0.982–1.044 against the padding-only control. The paired ratio against that control was 1.0126. The padding limit changes the entire interpreter translation unit. CPython tables ran at 0.9870 and Lua strings at 0.9691 in the smaller specialized builds. Lua's four-guard result fell from 1.0824 in the first screen to 0.9962 on another logical CPU. SQLite's top guard increased static stack references from 2459 to 2642. Even with limited padding it exceeded the size budget by 672 bytes.

The size filter in budget.py requires no growth in linked .text, interpreter symbol or executable length. It is a post-link check, not a guarantee in the IR pass. Reject both larger configurations and any unproven speedup for deployment. Measurements are exploratory, with multiple candidates screened. Intervals describe within-run noise only. They do not account for selection, different layouts or other machines. No full application or LLVM regression suites were run.

## Implementation

The pass matches one large switch or a constant blockaddress dispatch table in the named function. A profiling build records the incoming edge to a shared latch and the next opcode. Site identities depend on identical optimized IR. Use single-threaded training only. The flat counters cover opcodes 0–511. Training includes program setup. The optimized binary contains no counter runtime.

Select transitions with at least 1000 hits and at least 90% confidence, sorted by predicted hits. Clone the state needed to check the opcode on that path. Branch directly on a match. Return misses to the existing dispatch join and repair live values with SSAUpdaterBulk. Keeping the existing indirect branch in its header lets machine tail duplication continue. An earlier split left only one indirect jump in CPython. The top guard now keeps all 198, while four keep 191. The pass explicitly saves loop-carried inputs such as SQLite's VM step count to avoid incrementing them twice on misses. Unsupported latch computations are skipped. This is research code for the tested IR shapes, outside the default pipeline.

## Measurement

The baseline and plugin consumed identical optimized bitcode for ceval.c, lvm.c and the SQLite amalgamation using the same LLVM 24 snapshot tools. Both used llc -O3 -relocation-model=pic and LLD. Only SQLite also used conventional IR PGO in both builds. The plugin was built against main, without rebuilding the entire compiler. The cap prefix adds -max-bytes-for-alignment=7 to llc. f0 to f3 select one prediction by zero-based rank. k2 and k4 request the top two or four. copy is a symlink to the main binary.

Python and Lua trained on 65000 iterations of arithmetic, tables and calls. Evaluation used 400000 and 1500000 respectively, plus branches, arrays and strings. SQLite trained on 5297 rows with scans, grouping and key lookups. Evaluation used 12000 rows and added join, distinct and recursive queries. These are focused in-process CPU microbenchmarks. Each round randomizes process order on a pinned CPU, checks result signatures and excludes startup. One warmup round is discarded. Take the median paired main/candidate CPU time ratio per task, then the geometric mean across tasks. Physical CPU isolation was unavailable.

The results directory contains the raw seconds by round and task, column order from screen, repeat and confirm with main first. The .tr, .end, .summary and .report tables correspond to .train, .final, .repeat and .confirm. Only the final corrected run is included for SQLite. The two other interpreters reproduced byte-identical transformed bitcode after the recurrence fix. SQLite checks also matched all six VM step totals. The bootstrap resamples whole rounds 4000 times. sizes.txt has linked text bytes, file bytes and hex function length. jumps.txt gives static indirect jumps and stack references from objdump.

## Reproduce

Use the matching LLVM tools and development headers on Linux, GNU binutils, make, Python 3, taskset, and a directory without spaces. Adjust CPU IDs for the host. Run scripts with bash. To test only the plugin, run the following in this directory.

    bash build2
    python3 test.py

For the benchmarks place the official Python-3.14.2.tar.xz and lua-5.4.8.tar.gz archives here. Generate sqlite.bc from the SQLite 3.50.4 amalgamation with the [earlier PGO harness](https://github.com/eyalr/llvm-project/tree/eec6e4b9f8b36fc92b6b0c8e022f24a96edb252/pgo-dispatch-bench). In that directory place sqlite.c, set PROFILE_RT to the absolute compiler-rt profile archive if needed and run the setup through bash prepare, stopping before bash code main.

    sed '/^bash code main/,$d' reproduce | bash -s -- "$(command -v llc)" "$(command -v llc)"

Copy sqlite.bc here. Run in a clean working directory.

    bash prepare
    python3 test.py
    bash checksteps
    bash screen
    bash repeat
    bash confirm
    bash jumps main f0 k4 capk4

To bootstrap fresh output, run intervals.py in a scratch directory containing a results subdirectory with your three .confirm files. The default reads the archived final measurements. For new inputs always regenerate the profiles. Do not reuse a profile from a different build.
