# Bounded loop alignment on AMD Zen 4

The default remains off. The loop improvement reproduced across link orders, but application performance did not. One machine and four library workloads are insufficient to enable this globally.

LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112, AMD EPYC 9V74, Linux x86-64. The experiment uses stock optimized bitcode without profile feedback or byte-count vectorizer patches. I built the llc driver against the matching Debian LLVM 24 snapshot static libraries, then rebuilt and linked the modified MachineBlockAlignment object ahead of those libraries. I ran the six test commands and the machine verifier on all five modules. I did not run check-llvm.

## Results

Each number is main thread CPU time divided by candidate thread CPU time. Higher is better. The time source is CLOCK_THREAD_CPUTIME_ID on the benchmark thread.

| Layout experiment | 20 kernels, 8128 B | 8 application operations | Linked .text delta |
|---|---:|---:|---:|
| Four offsets, graduated cap | 1.0650 | 1.0039 | −336 to −320 bytes |
| Four offsets, uncapped compact loops | 1.0663 | 1.0023 | +5264 to +5280 bytes |
| Four offsets, main's 32-byte innermost loop flag | 1.0666 | 0.9962 | +23312 to +23328 bytes |
| Four cyclic object permutations, graduated cap | 1.0722 | 0.9913 | −352 to −336 bytes |

At 64 bytes the graduated cap gave 1.0329 across the 20 kernels in the offset experiment. Individual losses remain. The delimiter scan averaged 0.9310 at 8128 bytes. Its 11-instruction loop was outside the rule and moved as other functions changed. SQLite sorting averaged 0.9650 in the cyclic permutations. The hand-vectorized count64 averaged 1.1523 in the offset test, almost entirely from one placement at 1.7622. The autovectorized auto_count averaged 0.9973. Typical calls may see no benefit.

The aggregate size win depends on composition. Kernel text grew 112 bytes, cJSON grew 16, xxHash was unchanged, LZ4 shrank 176 and SQLite shrank 336. The alignment limit can skip padding altogether, so it can forfeit the baseline 16-byte boundary. The policy is empirical and gives no per-object size guarantee.

With function sections, eight shuffled links of the initial patch grew 1232–1488 bytes. That version measured 1.0966 on kernels and 1.0016 on applications. Commit bb04a134 skips function sections and explicitly sectioned functions. I compared all five resulting function-section objects byte for byte against main and all five regular objects against the timed candidate. Both sets matched. The shuffled timings in shuffled.txt and the mains rows in sizes.txt document the rejected version.

## Method

Each executable configuration uses one shared library containing the five objects, bound locally with -Bsymbolic. Each process loads all variants, warms up, then times them in randomized order. Each layout has 64 paired rounds on each of logical CPUs 1, 3 and 6. Input offsets vary over 0–63 for kernels and hashes. The driver compares return checksums and validates the LZ4 round trip. These checks are limited, particularly for JSON where the benchmark counts successful parses. The CRC and SIMD kernels require the stated target and input multiples of 64. Byte counters require fewer than 256 increments per lane.

layouts.py takes the median paired speed ratio within a workload and layout, then equal-weight geometric means across layouts and workloads. The 192 rounds measure timing variation within a layout. They are not independent samples of code placement. Pooling all placements before taking medians instead gives 1.0022 for the kernels in the offset test. Large gains are concentrated in the unlucky baseline placements.

result.txt uses link offsets 0, 16, 32, 48. The linker can round these up when input section alignment increases. small.txt uses the same offsets with 64-byte kernels. reorder.txt rotates the five input objects by 1, 2, 3 and 4 positions. The last columns are per-layout results for the first candidate. comparison.txt lists main .text in bytes followed by signed deltas. sizes.txt includes on-disk sizes.

## Reproduction

Use matching main and patched llc builds with clang, lld, GNU size, taskset, Python 3 and curl available. Place the SQLite 3.50.4 amalgamation sqlite.c in this directory. The run script checks its SHA-256 and downloads LZ4 1.10.0, cJSON 1.7.18 and xxHash 0.8.3. Adjust CPU IDs in bench, order and shuffle if needed.

    bash run /path/to/main/llc /path/to/patched/llc

The script runs the final patch, main, and main's innermost-loop flag, then verifies the function-section exclusion. To reproduce the historical shuffled run, point final/llc at a build of 216c2bfb and run bash shuffle separately. The uncapped exploratory build in result.txt used the same compact loop shape with unrestricted 32-byte alignment. It is omitted from the default reproduction script. Generated timings depend on layout, host and toolchain.
