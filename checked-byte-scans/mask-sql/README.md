# Whole-query check of the mask change

We linked the [original query drivers](../bench/README.md) to the three unprofiled
SQLite objects built from common frontend bitcode for the [scanner experiment](../mask-bench/README.md).
The 149 files had 227,045 lines and 7,732,847 bytes. Both builds and the
independent oracle found 59 files and 193 lines matching the search term.

The builds use LLVM main at `91ad302a`, checked scans at `106ef78` and the
combined experiment at `8bbbb4e`, all with the same upstream changes.
The [standalone mask build](../mask-bench/mask-only/sqlite-hashes.json)
produced the same SQLite object as the combined experiment.

| Query | Combined vs main | Combined vs checked scans | Median peak RSS in KiB, main → combined |
| --- | ---: | ---: | ---: |
| One row per file | 1.27× (1.14–1.34) | 1.00× (0.85–1.11) | 11,952 → 11,952 |
| One row per line | 1.00× (0.87–1.16) | 0.96× (0.70–1.06) | 12,392 → 12,396 |
| Mixed SQL | 1.13× (0.78–1.50) | 0.95× (0.76–1.01) | 2,596 → 2,596 |

The speedups are paired medians with 95% bootstrap intervals, measured
over 15 alternating pairs on CPU 6. Other compiler work ran concurrently.
The file search retained its gain. No query showed a clear additional
benefit over checked scans. The source-query executable grew by 576 bytes
of code and 256 bytes of read-only data vs main. It saved 64 bytes of code
and 32 bytes of read-only data vs checked scans.

For reproduction, link each of the three SQLite objects to `real_sql.driver.o`
and `mixed_sql.driver.o` separately using Clang with `-no-pie -pthread -ldl -lm`.
Use the [full traversal commands](../tip-validation/full/README.md) with
`--pairs 15 --target-ms 175 --cpu 6`. Use the combined executable as
`--patched` and each of the two reference executables as `--baseline`.
