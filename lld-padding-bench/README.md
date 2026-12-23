# Trading existing padding in x86-64 LLD

Main b2fee94371700b9bb68a18a90d885711ef4f0112, Debian LLVM 24 snapshot, Linux AMD EPYC 9V74. I built the ELF driver from matching static LLD libraries, compiling LinkerScript.cpp from the pinned sources for both builds. One seeded baseline matched the packaged linker byte for byte. Both linkers use the same unmodified main compiler output. No vectorizer or backend experiments were enabled.

## Results

Ratios are main time / candidate time, with equal-weight geometric means across layouts and workloads. A value above 1 is faster.

| Mode | Layouts | 20 kernels | 8 application operations | Crossing count | Change to .text and file |
|---|---:|---:|---:|---:|---:|
| Exchange enabled, ordinary alignment | 9 | 1.0742 | 0.9984 | 3240 → 2454 | 0 bytes |
| Exchange enabled, 128-byte section limit | 9 | 1.0345 | 0.9979 | 3240 → 3194 | 0 bytes |
| Move only, mixed alignment | 8 | 1.0700 | 0.9971 | 2939 → 2839 | 0 bytes |

Move-only produced identical binaries on all nine ordinary layouts. With ordinary alignment the 16-byte movement has nowhere to come from. The mixed case deliberately builds SQLite with 64-byte function alignment to supply gaps. This baseline is already about 38 KB larger than ordinary alignment. Its speedup is relative to that same mixed baseline. Do not increase alignment just to create slack.

The unshuffled ordinary build measured 0.9996 for kernels and 0.9971 for applications with exchange. The eight shuffled layouts drive the positive kernel result. The 64-byte kernel run averaged 1.0326 across all nine. The 8128-byte SIMD count averaged 1.1591, while auto_count was 1.0025. LZ4 compression and SQLite lookup measured 0.9886 and 0.9870. Neither mode is a consistent application win. The two switches remain off by default.

## Mechanism and limitations

Use -Wl,-mllvm,-x86-redistribute-padding for order-preserving moves. Add -Wl,-mllvm,-x86-exchange-neighbors to permit adjacent section exchanges. Both require separate eligible .text.* sections. At a 16-byte-aligned start, a 17–32 byte loop can span a 64-byte line only at offset 48. The linker uses a short backward conditional branch byte pattern as a placement hint. It can mistake data or instruction operands for a branch. It has no profile, and it does not decode, copy or rewrite instructions. inspectelf.py independently counts disassembled short conditional backedges of the corresponding length and alignment, including cold loops. Counts do not measure dynamic fetch misses.

Moving a section forward 16 bytes consumes at least that much existing slack immediately before its successor. Exchanging two 16-aligned sections before another 16-aligned section uses the same sum of rounded lengths. This fixes the next aligned start. The invariant concerns the local span. It cannot guarantee unchanged ancillary metadata in arbitrary ELF files. The audit requires exact file and .text size equality on every measured pair. Exchange can change locality and symbol order. Use only with functions that may safely be reordered. Explicit section scripts, symbol-ordering files, relocatable links and call graph profile ordering are excluded.

## Method and reproduction

The driver runs SQLite 3.50.4 in memory, LZ4 1.10.0, cJSON 1.7.18 and xxHash 0.8.3, plus scalar, SIMD and automatically vectorized kernels. Median paired thread CPU time ratios use 64 randomized rounds per layout on each of three pinned logical CPUs. The driver checks return checksums and compressed data, with limited validation of JSON parsing. Some runs overlapped on separate CPUs on a shared host. Small differences should be treated cautiously.

The result files list the workload, geometric mean ratio, then per-layout ratios in ascending seed order. Ordinary seeds are 0 (no shuffle), 11, 22, 33, 44, 55, 66, 77, 88. Mixed uses the eight nonzero seeds. Each audit row lists file bytes, .text bytes, unique text symbol names, names whose address changed, eligible backedges, main crossings and candidate crossings. stress.py tests size, alignment and order on 32 shuffled layouts of 2,000 synthetic sections. It passed both modes. I ran the focused assembler and linker commands, not the full LLD test suite.

Place sqlite.c from the SQLite 3.50.4 amalgamation in this directory. Use matching clang, llc, llvm-mc, GNU binutils, Python, taskset and curl. Adjust CPU numbers in the scripts if needed. Run from a clean directory.

    bash run /path/to/main/ld.lld /path/to/patched/ld.lld

An optional third binary repeats the narrower experiment. Build it by changing the 1024-byte eligibility limit to 128. The run script downloads the other inputs and checks sqlite.c by SHA-256. The linker CPU experiment times whole single-threaded link processes, including startup, in random order over 50 measured rounds after five warmups. These small-library results do not establish large-project link cost.

## Link cost and verification

cost.txt records the first implementation (ab4d802a). qcost.txt records the final short-circuit scan. compare.txt includes both in a single experiment, adding the initial exchange build in the last column. The median paired overhead of the final exchange build was 4.05% and 3.77% in the two runs, with substantial noise even in the disabled control. The original exchange build measured 6.96% and 9.47%. The old and new scans produced byte-identical binaries across all nine ordinary exchange links and all eight mixed move-only links. Runtime measurements above come from those initial binaries. The 128-byte variant is exploratory.
