# Profile-guided entry placement in ELF LLD

**Keep experimental.** LZ4 improved on one source corpus. Most of that improvement disappeared on other data. The trained policy did no better overall than requesting offset zero for every candidate.

The linker can move a named PGO function forward over up to eight adjacent sections to put its entry at a measured offset modulo 64. For example, pass `--hot-section-offset=.text.hot.LZ4_compress_fast_extState:32` to ld.lld. The profile also selected `.text.hot.parse_value:48`. No SQLite setting cleared the training threshold.

This opt-in X86-64 experiment needs independently reorderable function sections. It skips relocatable links, SECTIONS scripts and symbol ordering files. Each section in the rotation and the unchanged successor must be eligible and 16-byte aligned. Each rotated section therefore consumes its size rounded to 16 bytes in either order. The next section starts at the same address. The linker leaves an infeasible request alone. Neighbors inside the window can still change performance. This local argument does not guarantee identical file sizes with arbitrary link options or metadata.

## Results

One shared Xeon Platinum 8573C host. Positive speed changes mean faster. Intervals are approximate 95% bootstrap intervals over layouts, with no adjustment for multiple comparisons. Sizes matched exactly for both .text and the whole linked library across all three comparisons.

| Test | Layouts | Speed change | Interval |
|---|---:|---:|---:|
| 14-workload geometric mean | 17 | +0.22% | +0.01 to +0.43% |
| Same workloads, target all three entries at zero | 17 | +0.24% | +0.01 to +0.47% |
| Identical binary control | 17 | −0.09% | −0.31 to +0.12% |
| LZ4 compression | 17 | +1.11% | −0.16 to +2.36% |
| cJSON | 17 | +0.94% | −0.19 to +2.06% |
| SQLite LIKE | 17 | −0.41% | −0.83 to −0.02% |
| SQLite speedtest1, separate | 17 | −1.19% | −5.37 to +1.48% |
| LZ4 compression, other sizes on SQLite source | 12 | +2.54% | +1.25 to +3.89% |
| cJSON, other documents | 12 | −0.03% | −0.67 to +0.52% |
| LZ4 compression alone, four data types | 12 | +0.40% | −0.06 to +0.91% |
| LZ4 decompression, four data types | 12 | +0.03% | −0.01 to +0.07% |

The LIKE control was also down 0.30%. One large negative outlier affected speedtest1. These data do not establish regression freedom. Detailed results are in [primary](results/direct-report.txt), [speedtest1](results/speed.txt), [new inputs](results/holdout.txt) and [mixed data](results/corpus.txt). For the last two, op 0 is JSON, 1 compression, 2 decompression. The last column is the duplicate control. Ratios above one indicate faster execution.

## Method

Pinned main f5865e0e95fc1a54cb1ee9e2d124c573fb934e47. Selective matched LLD builds used the same LLVM 24 snapshot libraries and driver wrapper, rebuilding Driver, DriverUtils and LinkerScript with generated options, -O2 -DNDEBUG. Both linkers consumed the same PGO objects from main, -O3 -march=emeraldrapids, PIC and function sections. No compiler changes or separate frontend timing.

Native option link CPU was −0.02% (−1.38 to +1.17%), disabled −0.35% (−2.34 to +1.56%). Lower is better. Each of 17 layouts had 12 randomized paired rounds covering all six orders twice. Measured wait4 user plus system CPU with --threads=1, excluding offline training. We took median paired ratios per layout then the geometric mean. All 612 timed links were byte checked. The original option parser prototype added about 6% CPU. The native flag reproduced all 51 main, trained and zero-offset runtime binaries from that experiment byte for byte (results/recheck.txt). The two follow-ups used native LLD directly.

Training tried 0, 16, 32 and 48 jointly across 12 shuffle seeds and two input configurations, 29 rounds. For each target choose the best worst-case geometric speed ratio over configurations if above 1.002. This heuristic can confound neighboring changes. Freeze the choices before validation. Seed zero uses default layout, other seeds disable call graph sorting and shuffle .text.*. Primary validation rotates four loaded libraries, with 37 measured rounds per placement. LZ4 actually moved in 10 layouts and cJSON in eight. All layouts count. Follow-ups rotate three libraries and vary sizes and document shapes. The last experiment requests only LZ4 offset 32 and uses SQLite source, object bytes, generated JSON Lines and pseudorandom bytes. It includes the default layout again.

Focused MC/FileCheck test passed including invalid arguments, infeasible placement and ordering overrides. Runtime checks included LZ4 round trips, result comparisons and the SQLite verification hash. The full LLVM and LLD suites were not run.

## Repeat

In a disposable copy here supply SQLite 3.50.4 amalgamation sqlite3.c as sqlite.c and sqlite3.h. Use matching clang, llvm-profdata, compiler-rt, ld.lld, Python 3.10+, GNU binutils and Linux taskset on a compatible CPU. Adapt CPU numbers 2 through 6 to your affinity mask. Run

    bash reproduce /path/to/main/llc /path/to/main/ld.lld /path/to/patched/ld.lld

The script downloads pinned sources and overwrites measurements. It uses the native flag throughout. Training is noisy. To replay the recorded choices skip the choose.py line and retain results/profile.json. To regenerate summaries alone run python3 report.py, python3 hold_report.py and python3 corpus_report.py.
