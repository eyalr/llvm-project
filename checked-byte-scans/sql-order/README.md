# SQLite ORDER BY preparation

This benchmark links the existing full SQLite no-profile objects built with
LLVM main, the tuned tip, and the combined build. It times
`sqlite3_prepare_v2` and `sqlite3_finalize` for each SELECT without executing
the SELECT. An in-memory database is populated once per process. Before
timing, each process runs EXPLAIN QUERY PLAN. The runner compares every plan
row field across variants and checks the plan digest again in each round.

The single-table fixtures use SQLite's archived `orderby6.test` table
setup and test cases 1.31–1.33. The unindexed ordering uses the reference
query from that same test. The two join queries and their database come
from `orderby1.test` cases 1.0, 1.1b and 1.2b. The source archive revision is
`8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0`. The three synthetic 40-term
queries extend the block-sort pattern because the changed vector lane
calculation requires at least 33 terms. They cover a full index match,
39 matched index terms followed by one sorted term, and a full sort.

## Instruction coverage and size

Disassembly shows the same initial `vpmovmskb` conditional test in all
three variants. On the hit edge main and tuned use a horizontal minimum
sequence ending in `vphminposuw`. The combined build replaces that
sequence with a second `vpmovmskb` after lane permutation and a scalar
`tzcnt`. `wherePathSatisfiesOrderBy` is 4,068 bytes in main and tuned
and 4,014 bytes in combined, a reduction of 54 bytes. The linked
benchmark text is 64 bytes smaller in combined than in tuned.

[Instruction coverage](trace.json) was checked by inserting a software
breakpoint in a disposable copy of the untimed executable and running
ordinary SELECT preparation. The 40-term prefix query hits the changed
instruction on both builds. The archived short queries and the two other
wide queries do not hit it.

## Results

Each of the eight cases has 13 rotated CPU 5 rounds targeting about 115 ms
per executable. All EXPLAIN QUERY PLAN rows and digests matched. Each
entry in the CPU columns is the median process CPU time in microseconds
per preparation and finalization. The speedup is the median paired
comparison, with a 95% bootstrap interval.

| Case | Main µs | Tuned µs | Combined µs | Combined vs tuned |
|---|---:|---:|---:|---:|
| wide prefix | 16.86 | 17.85 | 23.33 | 0.95× [0.78, 1.01] |
| wide sort | 20.68 | 20.05 | 22.54 | 0.84× [0.73, 1.03] |
| wide index | 17.11 | 20.89 | 16.68 | 1.09× [0.91, 1.58] |
| single index | 4.67 | 5.03 | 5.19 | 1.17× [0.84, 1.48] |
| single prefix | 4.64 | 4.28 | 5.85 | 0.84× [0.66, 1.07] |
| single sort | 4.30 | 3.69 | 4.52 | 0.88× [0.71, 0.93] |
| join index | 7.48 | 7.26 | 7.38 | 0.94× [0.69, 1.46] |
| join sort | 6.22 | 6.66 | 5.74 | 1.12× [0.91, 1.48] |

Median peak RSS was 2,408 KiB throughout except for the combined
single-table full sort, at 2,404 KiB. The 40-term prefix query was
0.90× main [0.74, 1.14] and 0.95× tuned [0.78, 1.01].
The results establish the size reduction and equivalent plans. They do
not establish a CPU improvement for the exercised instruction path.
The observed timing differences on some short queries cannot be
attributed to this instruction because those cases do not reach it.
The [raw results](results.json) include per-round CPU, RSS, object
hashes, and plan evidence.

## Reproduce

Use the existing no-profile SQLite objects in the tip and combined
x86-64-v3 benchmark target directories. The public SQLite declarations
are reused from the prepared benchmark. The build, assembly, and
temporary verification executable all fit in less than 25 MiB.

```sh
taskset -c 5 bash sql-order/build.sh \
  "$TIP_BENCH_TARGET" "$COMBINED_BENCH_TARGET" "$SQL_ORDER_OUTPUT"
taskset -c 5 python3 sql-order/run.py "$SQL_ORDER_OUTPUT" sql-order/results.json
taskset -c 5 python3 sql-order/trace-path.py "$SQL_ORDER_OUTPUT" > sql-order/trace.json
```
