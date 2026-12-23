# Compact x86-64 loop placement hints for ELF

Experimental fork of LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112. Four production files plus two focused tests. Compiler emission is off by default. Patched LLD honors the hints automatically. The experiment needs no previous binary or profile.

    clang -O3 -march=znver4 -ffunction-sections -mllvm -x86-emit-loop-hints -c input.c
    clang -fuse-ld=lld input.o -o app
    # Explicitly ignore hints for comparison
    clang -fuse-ld=lld -Wl,-mllvm,-x86-use-loop-hints=false input.o -o control

Use a patched Clang with the integrated assembler, or pass -x86-emit-loop-hints directly to patched llc with -filetype=obj -function-sections. The study used llc.

## What changed

AsmPrinter labels a single-block conditional backedge and its target. A measured zero count suppresses initiating a move. Such a loop still vetoes a bad destination. Unknown counts are active. The ELF writer waits until after relaxation, then filters to 16-byte aligned headers with spans of 17–32 bytes in 16-aligned sections no larger than 256 bytes. These loops cross a 64-byte line only when the header starts at offset 48.

At most one excluded .llvm.loop.hints.v1 section is written per object. Each eight-byte record holds a little-endian 32-bit section ordinal, section size minus one, loop offset, loop length and activity byte. No relocations are needed. The writer places this immediately before the symbol table. LLD probes the last three headers to accommodate the optional extended index table. This experimental format assumes a direct link. Rewriting section indices or partially linking objects can invalidate hints. Bounds and size checks cannot detect all stale records.

LLD looks up only active split candidates by address after normal placement. It searches at most 256 neighbors on either side within 128 KiB. Both destinations must be free of predicted splits. Equal 16-byte rounded widths and successors aligned to at least 16 preserve intervening and subsequent offsets. No code is rewritten. Relocatable output, explicit SECTIONS, symbol ordering and nondefault section sort policies bypass this optimization. Untagged sections may still serve as exchange partners.

## Results

Speed factors are main CPU time divided by candidate CPU time. Tests ran on one shared Linux AMD EPYC 9V74 host. A baseline copy provides a noise control.

| Workload | Profiled | Unprofiled |
|---|---:|---:|
| 20 kernels, 8128 bytes | 1.05701 | 1.05195 |
| Same kernels, 64 bytes | 1.03114 | 1.03127 |
| 14 SQLite, LZ4, cJSON and xxHash operations | 0.99962 | 0.99982 |
| Six Lua interpreter tasks | — | 0.99883 |

Across 40 links, .text and total file size were unchanged relative to main. Turning placement off reproduced main byte for byte. The profiled objects grew by 312 bytes in total, unprofiled objects by 544, and the Lua objects by 720. An independent byte check verified all 68 records. Across the initial 24 images, tracked split occurrences fell from 130 to 16 with zero new tracked splits. All five SQLite hints under PGO had zero counts. LZ4 and xxHash had no eligible loops.

### Targeted Lua follow-up

After inspecting coverage, I exercised Lua string and table routines explicitly. The exploratory eight-layout results (strings.txt) include 17.2% faster lowercasing and a 2.6% apparent gain on its duplicate control. A separate 16-layout run used 4096-byte input from SQLite source and timed lowercasing the full source followed by two case-insensitive literal searches. It excludes reading the file.

| Task | Speed | Duplicate | Layouts with split repaired | Speed on those layouts |
|---|---:|---:|---:|---:|
| Source search | 1.0184 | 1.0067 | 2/16 | 1.1248 |
| Lowercase | 1.0426 | 1.0154 | 2/16 | 1.3594 |
| Uppercase | 1.0333 | 1.0032 | 1/16 | 1.4577 |
| Reverse | 1.0120 | 1.0033 | 1/16 | 1.5776 |

The source search was 1.004× on the other 14 layouts. The gain is concentrated in unlucky placements. These targeted tasks are exploratory. A single layout can dominate an average. See breakdown.txt for bootstrap intervals over layouts. Section shuffling is a sensitivity test and does not estimate the frequency of these placements in production.

## Link cost

Link timings use the opposite convention, candidate divided by main. Lower is better. Times include linker startup. The driver generates the exact link command via clang -###, then the harness invokes LLD directly, randomizing order after warmups. Intervals are percentile bootstraps of paired medians over rounds. They describe within-run uncertainty on a shared machine.

The first table design created a section per function. Moving filtering into MC removed hundreds of sections. Explicitly passing -mllvm to LLD also had a measurable cost, so the final design opts in at compile time. With automatic recognition but a linear section walk, a pinned unprofiled link slowed 1.25% (151 rounds) and 1.09% (301 rounds). The sparse lookup measured +0.52% in 301 rounds, interval −1.01% to +1.75%. Untagged control +0.73%, duplicate main −0.05%. These are separate runs. A small regression remains possible.

In the final default-thread run (151 pairs per input), CPU ratios were 1.0192 for Lua, 1.0214 for the profiled suite, and 1.0016 for the unprofiled suite. Wall ratios were 1.0099, 1.0293 and 0.9809. All six intervals spanned parity. The two final harnesses ran concurrently on disjoint CPU sets (sparse.py on CPU 7, final.py on the other eight). See results/final-pinned.txt for a separate single-thread run.

## Reproduction and checks

Build main and patched LLD and llc against the same LLVM revision. I relinked matching LLVM 24 snapshot libraries with the changed translation units and rebuilt MCAsmBackend to match the ELF writer layout. Matched linkers used -O2 for LinkerScript.cpp. All 43 untagged objects matched the separate main llc byte for byte. The initial runtime images were reused after byte comparisons against links from the compact and sparse implementations. The focused LLVM and LLD test RUN lines passed. A 32-layout stress test with 2,000 mixed-alignment sections preserved the address multiset and removed 691 synthetic splits. All 16 shared libraries passed additional cJSON round-trip and LZ4 checks. The full LLVM and LLD suites were not run.

Use a clean copy of this directory. Supply SQLite 3.50.4 amalgamation as sqlite.c and unpack Lua 5.4.8 separately. Use matching clang, compiler-rt, llvm-profdata, LLVM utilities, GNU binutils, Python 3.9+, curl, taskset and a znver4-compatible processor. Adjust CPU IDs together with harness affinity settings if necessary. The stages ran individually, using pre-existing profiled bitcode for the PGO arm. The combined script was syntax checked. It downloads cJSON 1.7.18, LZ4 1.10.0 and xxHash 0.8.3. Run in a scratch copy to preserve the recorded results.

    bash reproduce /path/to/main/ld.lld /path/to/patched/ld.lld /path/to/patched/llc /path/to/lua-5.4.8

The two shared-library suites use 64 randomized rounds after four warmups in each of two load orders per layout. Each round checks results and measures thread CPU against a duplicate main. Training uses a separate buffer and smaller tables. Six SQL queries are held out. Lua uses process CPU and randomized executable order, with 25, 15 and 13 measured rounds for task.lua, strings.lua and corpus.lua respectively. The first eight layouts include natural order and seven shuffled orders. The corpus study uses 16 other shuffles.

Results files named main refer to the profiled suite, plain to unprofiled. Historical cost compares explicit activation against main and the byte-count/lld-clean-loops scanner. mode, confirm, pinned and repeat cover the automatic linear version. Rerunning these scripts against this checkout measures the final algorithm instead. sparse, final and final-pinned are the final link results. The general application suite remains flat and the benefit on a different CPU is unknown. Keep emission experimental.
