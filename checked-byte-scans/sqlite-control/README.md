# SQLite CLI application control

The benchmark reads Git's `diff.c`, the Git patch fixture and Twitter JSON
with SQLite's `readfile()`. One workload stores one row per complete file.
The other splits the same bytes at LF, preserves record order and loads
23,440 rows through `json_each()`. Both use in-memory databases. The measured
query groups by corpus and aggregates byte counts and case-sensitive and
case-folded substring matches. A Python byte-based oracle checked all 504
timed query outputs.

Persistent SQLite workers load and warm their databases before timing.
The harness pins all workers to CPU 5 and uses the SQLite process CPU
clock to time queries. It reads each worker's process high-water RSS,
which includes setup and warmup. The 21 trials per workload rotate and
reverse variant order, and every variant runs the same number of queries
in each batch. The reported intervals describe the median of paired CPU
ratios.

| Workload | Queries per batch | Main CPU ms | Tail CPU ms | Final CPU ms | Final vs main | Final vs tail |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Whole files | 6 | 59.11 | 53.46 | 53.06 | 1.118× [1.067–1.147] | 1.011× [0.982–1.076] |
| LF records | 2 | 62.54 | 63.28 | 62.88 | 1.006× [0.967–1.059] | 1.008× [0.984–1.056] |

| Workload | Main peak RSS KiB | Tail peak RSS KiB | Final peak RSS KiB |
| --- | ---: | ---: | ---: |
| Whole files | 13,608 | 13,668 | 13,588 |
| LF records | 5,572 | 5,520 | 5,652 |

All three executables occupy 1,714,392 bytes on disk. Main has 1,298,782
bytes of `.text` and both tail and final have 1,299,438 bytes. The two latter
executables have identical SHA-256 hashes. The whole-file gain over main
is also present on tail, which measured 1.104× [1.066–1.128].

```sh
# Set LLVM_BIN to the LLVM tools directory. See ../short-counts for build details.
python3 sqlite-control/run.py --tools "$LLVM_BIN" --controls ws/controls \
  --git-diff ws/git-upstream/diff.c --git-patch ws/inputs/git-t4100-apply3.patch \
  --twitter ws/inputs/twitter.json --cpu 5
```

[Source and binary hashes, result rows and statistics](results.json) · [Raw timings](timings.tsv)
