# Avoid split short loops on clean x86-64 ELF links

Experimental, off by default. Based on LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112. The only production source change is in lld/ELF/LinkerScript.cpp. Try with a patched ld.lld on PATH.

    clang -O3 -ffunction-sections -fuse-ld=lld -Wl,-mllvm,-x86-avoid-split-loops example.c

No old image, map, profile or training link is required. For a 16-byte aligned loop spanning 17–32 bytes, only a start at byte 48 of a 64-byte line crosses a line boundary. The linker scans short conditional backward branch encodings to estimate which of the four possible placements would split a loop. It exchanges two input sections only if both are clear at their new locations. Search is limited to 256 eligible slots in either direction within 128 KiB, preferring the nearest match.

The sections have identical sizes after rounding up to 16, and each successor has at least 16-byte alignment. Thus each successor starts at the same address regardless of the exchange, even for larger alignments. Intervening addresses and the end of the span stay fixed. No instructions are rewritten. Candidates are small (up to 256 bytes), 16-aligned regular executable .text.* sections without dependent sections in the same input description. Relocatable links, explicit SECTIONS scripts, symbol ordering files and nondefault section sorting are excluded.

## Results on a shared AMD EPYC 9V74 host

All ratios are geometric mean speed factors (main CPU time divided by candidate CPU time). These are repeated measurements of a limited set of operations on one machine.

| Workloads | Six edits × eight orders, profiled objects | Eight unseen orders, fresh unprofiled builds |
|---|---:|---:|
| 20 scalar and SIMD kernels, 8128 bytes | 1.06741 | 1.07045 |
| Same kernels, 64 bytes | — | 1.03305 |
| 14 application operations | 1.00043 | 0.99888 |

Across 1,632 workload/edit/order cases, compare each edited image with its own pre-edit image under the same linker policy. A slowdown must exceed the threshold on both pinned CPUs. Prevention requires both candidate measurements at or below threshold. Introduction requires the reverse. Mixed outcomes remain unresolved, so counts need not balance.

| CPU time increase | Main | Enabled | Prevented | Introduced |
|---|---:|---:|---:|---:|
| >10% | 84 | 7 | 77 | 0 |
| >5% | 97 | 16 | 80 | 0 |
| >3% | 118 | 31 | 88 | 3 |

All 77 large recoveries were kernels. All also passed the threshold against the original main image and were confirmed by a duplicate main edit. The one application regression over 10% remained. All three clear new regressions at 3% were application cases. See results/results.txt and results/pairs-{a,b}.csv (per-CPU medians split by seed below/above 100).

* Across 56 profiled images, independent objdump and nm analysis found 179 → 15 split short loops in kernels and 1,219 → 1,025 elsewhere, with zero new splits of the audited type. This includes ineligible functions. Counts include repetitions across images.
* All 56 default-off links matched main byte for byte. Enabled links matched main in .text length and total file length across all 56 plus eight unprofiled builds.
* Link CPU time rose from 32.709 to 34.114 ms (+4.3%, median over 41 warm trials on the API edit, option off vs on).
* Earlier alternatives using local rotations alone or rotations plus shorter-range swaps achieved 1.04209× and 1.06253× on edited kernels. Only their exploratory summaries are archived. The simpler exchange was selected on this suite.
* On unprofiled builds every held-out order improved in aggregate for both kernel sizes. Approximate 95% bootstrap intervals over eight orders were 1.049–1.092, 1.018–1.050 and 0.9975–1.0005 for long, short and application groups. LZ4 compression went from 0.98231× to 1.02363× in a separate retest where a duplicate main measured 0.98374×. Treat the application effects as inconclusive.

## Protocol and reproduction

Linux x86-64, LLVM 24 snapshot. The experiment used matching packaged LLVM and LLD libraries with the linker script translation unit rebuilt. Build baseline and patched ld.lld from the same revision for replication. Use matching clang, compiler-rt, llvm-profdata, llc and llvm-mc, GNU binutils, Python 3.9+, curl and taskset. In a fresh copy of this directory place the SQLite 3.50.4 amalgamation as sqlite.c (checksum checked). Set PROFILE_RT if needed. Adjust CPU IDs in run and report.py together, plus validate and recheck-run, for local affinity. Use a CPU compatible with -march=znver4.

    bash reproduce /path/to/main/ld.lld /path/to/patched/ld.lld

The stages ran individually, reusing earlier trained objects for the edit study. The combined wrapper was syntax checked only. The other inputs are downloaded by the script. The application suite covers LZ4 1.10.0 compression and decompression, cJSON 1.7.18 parsing, xxHash 0.8.3 XXH64 and XXH3, and nine SQLite queries. Training uses a separate buffer, 5,297 rows and 35 JSON records vs 12,000 and 80 for measurement. Six queries are held out. Edits add an API, callback iterator or diagnostic table, bound version formatting, guard a sum against null, or optimize LZ4 for size. The changed sum can lose its stale profile count.

Each case uses four warmups then 32 randomized timing rounds on each of CPUs 2 and 5 with reversed load orders. Each round measures thread CPU time for both linkers before and after the edit plus a duplicate edited main. The independent unprofiled study recompiles all modules at -O3 with function sections and uses 64 paired rounds per load order on CPU 6, with a separate subset recheck on CPU 3. These are operation timings, not end-to-end application benchmarks.

The focused LLD test passed, as did 32 randomized 2,000-section stress links (813 synthetic crossings removed, address multisets preserved) and extra JSON round-trip and LZ4 checks on 56 images. The full LLD suite was not run. Byte matching can misread data or miss loops, and moving functions can hurt locality or affect order-sensitive assembly. More CPUs, larger applications, linker overhead work and broader correctness testing are needed before considering a default change.
