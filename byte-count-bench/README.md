# Unprofiled byte counting on x86-64-v4

Use a Linux machine with AVX-512BW, BMI2, POPCNT and matching LLVM tools on PATH. Build opt at each of the three revisions below, or build the two compiler branches against the matching main snapshot. Choose CPUs allowed by taskset on your host.

```sh
python3 bench.py /path/to/main/opt /path/to/interleaved/opt /path/to/lanes/opt sqlite3.c --cpus 3 6 1
```

The driver uses Clang to emit common unoptimized bitcode with O3 attributes. Each opt runs the default O3 pipeline. The same llc emits all objects. No PGO or forced vectorization factors are used. This explicitly targets x86-64-v4 with preferred vector width 512. Results do not establish performance at other widths or targets.

The first benchmark calls std::count on hot data with randomized starting offsets, varying execution order and two link orders. It measures thread CPU time per batch, compares totals and reports the median of paired main/candidate ratios. Negative lengths mean uniformly varying calls from one through the absolute value. It also checks both ends of guarded buffers and lengths around the byte counter flush boundaries. The scan benchmark includes fread and six passes over a warm file with 32 KiB buffers, checks the newline count and reports process CPU time. Use an input large enough to measure reliably.

## Recorded run

AMD EPYC 9V74, shared host, 51 measured batches per order per logical CPU, three logical CPUs. The compiler experiment relinked opt with modified vectorizer objects and the same LLVM 24 snapshot libraries. Revisions in driver argument order are listed below.

- LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112
- VPlan and selective interleaving 56c9df4597d342cbd45f94e57dd4e2fed162b40a
- Experimental byte-lane lowering 944a3fed240825bc89f9e73782acf9a803eb7eb9

The recorded harness ran the guard checks separately. The packaged driver combines the checks and timing runs. See results.tsv for all paired speedups. Isolating stdcount with llvm-extract gave 375, 248 and 359 bytes of machine code respectively. The interleaved version also uses 64 bytes of read-only data. Unwind sections measured 48, 48 and 56 bytes respectively.

The file was the SQLite 3.50.4 amalgamation, 9,282,866 bytes, SHA256 e3f5d6901e7492af4a1fc8c4d745cae84c264942524c3fbfc02b82a5ca8818c8. Each run counted 1,577,394 newlines across the six scans. Median milliseconds over 30 runs per core follow.

| CPU | Main | Interleaved | Byte lanes |
|---|---:|---:|---:|
| 1 | 12.725 | 9.9285 | 10.106 |
| 3 | 9.265 | 6.836 | 5.928 |
| 6 | 13.2815 | 10.6915 | 10.677 |

Treat the very short measurements cautiously. Empty and one-byte calls can regress. The byte-lane branch is a post-VPlan IR experiment and needs target costing and broader validation before upstream use.
