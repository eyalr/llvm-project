# Count a prefix to align the byte-count loop

The compiler experiment uses one initial compare to count up to 31 bytes. It starts subsequent loads on 32-byte boundaries for inputs of at least 96 bytes. Two independent byte accumulators process 64 bytes per step. After 127 steps, even an all-match input has at most 254 per combined lane. The loop widens before continuing. A masked vector handles the last 0–63 bytes.

This branch contains a benchmark driver. The compiler change is on byte-count/aligned-lanes. It is an experimental X86 lowering after VPlan execution. It does not yet price the extra setup in the cost model.

## Reproduce

Use a Linux x86-64-v4 machine with matching clang, clang++, llc, llvm-extract, llvm-objcopy, size and taskset on PATH. Supply opt executables from the revisions below. Select CPUs that the OS allows this process to run on.

```sh
python3 bench.py /path/to/main/opt /path/to/previous/opt /path/to/aligned/opt sqlite3.c --cpus 1 3 6
```

| Driver argument | LLVM revision | Object prefix |
|---|---|---|
| main | b2fee94371700b9bb68a18a90d885711ef4f0112 | base |
| previous | 944a3fed240825bc89f9e73782acf9a803eb7eb9 | single |
| aligned | c26d4926bc3eb3a102874842fd732f68f71a0642 | small |

The recorded build relinked opt with vectorizer objects and common LLVM 24 snapshot libraries. The driver emits common Clang IR with O3 attributes for x86-64-v4 and preferred vector width 512. Each opt uses default<O3> without profile data, and the same llc emits the objects. The program tests both ends of guarded buffers and the 8,128-byte accumulation boundary. Unit sizes come from isolating stdcount with llvm-extract.

## Measurements

The machine was a shared AMD EPYC 9V74 host. Tests use thread CPU time per batch, randomized execution order, identical data, two link orders and three logical CPUs. Ratios are medians of matched pairs, with higher values indicating faster execution. The benchmark checks that all three implementations produce identical totals.

- run.c varies starting addresses between batches and tests fixed lengths and mixed lengths. Negative lengths stand for lengths drawn uniformly from 1 to the absolute value. Each length has 306 batches.
- sweep.c measures every starting offset relative to a 64-byte boundary, with 54 batches per offset per size. offset.tsv records the per-offset ratios from a separate run. These tests repeatedly reuse one buffer.
- stream.c increases the working set to 32 MiB, reusing one region with randomized starting offsets between batches. Each size has 186 batches. This is a working-set test, without forced cache eviction.
- linecount.cpp counts newlines during six buffered reads of the SQLite 3.50.4 amalgamation. The file contains 9,282,866 bytes, SHA256 e3f5d6901e7492af4a1fc8c4d745cae84c264942524c3fbfc02b82a5ca8818c8. The driver verifies the count and reports median process CPU milliseconds over 30 runs per logical CPU.

The full driver output is in trial.txt. Absolute performance varies with other work on the host. Short calls are especially sensitive to placement. The prefix adds setup and can lose to the previous byte-counter branch for small or variable sizes. Benefits narrow as data moves out of cache. File timings include I/O and do not scale with the in-cache speedup.

## Repeatability

sweeps.tsv includes three standalone sweeps in chronological order, using identical kernel object bytes. The first run preceded the final source cleanup. The second run supplies offset.tsv. The full driver in trial.txt was run between sweeps 2 and 3. All use the same three logical CPUs with reversed link orders. The standalone sweeps alternate link orders within each CPU and the driver alternates CPUs within each link order.

The first two sweeps cleared 7x for every offset at 4–32 KiB. The full driver and third standalone sweep fell below 7x at all offsets. At 16 KiB the new loop was much more sensitive to run conditions than main. The measurements do not identify the cause. Treat this as a promising hot-buffer experiment. The previous branch was faster in the full driver's file scan on all three CPUs.
