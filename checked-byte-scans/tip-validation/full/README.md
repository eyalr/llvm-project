# Full-traversal benchmarks at LLVM tip

This refresh compares the latest upstream LLVM build and the tuned compiler on the original full-traversal benchmarks. It rebuilds the unmodified SQLite amalgamation and cJSON release and the two verbatim PHP case-conversion extracts. The library objects are independently linked to the original drivers. The earlier inputs, methodology, and performance measurements are in the [original benchmark evidence](https://github.com/eyalr/llvm-project/tree/8f6ffda5791f979434e343e728883348f61a25b0/byte-classification/bench).

The real-data query scans SQLite's original C source and header bytes for `sqlite3_malloc` with `instr(lower(body), 'sqlite3_malloc')`. One table uses one row per file and the other uses one row per line. A Python byte-level oracle checks the result counts independently. The mixed SQL workload computes one aggregate over 768 generated logs using case normalization, JSON extraction and quoting.

## Results

All six library objects and six standalone library benchmark ELFs matched their original timed counterparts. The four relinked SQL query executables also matched their timed counterparts. In addition, the cJSON library object and executable are identical between the upstream and tuned builds. The [hash report](rebuild-hashes.json) records object, executable, driver, source, archive, and LLVM library hashes plus one observed compiler CPU and RSS sample per build.

The source corpus contains 149 files, 227,045 lines, and 7,732,847 bytes. Both binaries and the oracle found 59 matching files and 193 matching lines. The three query measurements each used 15 alternating-order pairs pinned to CPU 8.

| SQL workload | Median CPU ms per query, upstream → tuned | Paired CPU speedup (95% interval) | Median peak RSS, upstream → tuned |
| --- | ---: | ---: | ---: |
| SQLite source, one row per file | 15.280 → 11.833 | 1.305× (1.248–1.409) | 11,952 → 11,952 KiB |
| SQLite source, one row per line | 44.977 → 41.990 | 1.080× (1.057–1.152) | 12,392 → 12,392 KiB |
| Mixed SQL over generated logs | 0.992 → 0.902 | 1.130× (0.998–1.159) | 2,596 → 2,600 KiB |

The file scan shows a speedup in both the original and refreshed runs. The estimate for the line scan is smaller, and the original interval included parity. The mixed query's refreshed interval also includes parity. The source-query executable adds 640 B of `.text`, 288 B of `.rodata`, and 144 B to the ELF file.

The auxiliary checks used nine pairs each. On the plain-ASCII corpus, PHP case conversion measured 13.336× (7.309–14.912) for the copied result and 10.722× (7.084–13.133) in place. These calls exercise the extracted functions. The whole PHP benchmark ELF stays at 26,568 B while its `.text` shrinks from 5,503 to 4,527 B. cJSON parse and print checks passed, with CPU intervals including parity on binaries with the same bytes.

The complete runtime measurements are in [source-query-results.json](source-query-results.json), [mixed-query-results.json](mixed-query-results.json), and [control-results.json](control-results.json).

## Reproduce

Use the original `bench` build directory containing the pinned SQLite and cJSON archives, the generated PHP extraction, and the original build and driver artifacts. The script extracts the archives and rebuilds the SQLite amalgamation separately. Its Clang virtual filesystem overlay preserves the original source paths in debug information. Run from the original workspace with the same Clang tool and link environment if you want to reproduce the published byte hashes. Use the two LLVM shared libraries built at `91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b`.

```bash
ORIGINAL=/path/to/original-bench-build
BUILD=/path/to/tip-full-bench-build
OUT=tip-validation/full
SQLITE_SOURCE="$BUILD/src/sqlite-8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0/src"

python3 "$OUT/rebuild.py" --original "$ORIGINAL" --build "$BUILD" \
    --upstream-dso /path/to/tip-upstream-lib --tip-dso /path/to/tip-lib \
    --output "$OUT/rebuild-hashes.json" --cpu 8

python3 bench/run.py --build "$BUILD/x86-64-v3" \
    --baseline tip-main --patched tip-patched --cpu 8 --pairs 15 --target-ms 180 \
    --source-dir "$SQLITE_SOURCE" --output "$OUT/source-query-results.json"
python3 bench/run.py --build "$BUILD/x86-64-v3" \
    --baseline tip-main --patched tip-patched --cpu 8 --pairs 15 --target-ms 180 \
    --mixed-query --output "$OUT/mixed-query-results.json"
python3 bench/run.py --build "$BUILD/x86-64-v3" \
    --baseline tip-main --patched tip-patched --cpu 8 --pairs 9 --target-ms 110 \
    --only cjson:parse:short --only cjson:print:plain \
    --only php:lower-copy:plain --only php:lower-in-place:plain \
    --output "$OUT/control-results.json"
```

Select an available CPU for the build and the runtime measurements. Each pair uses the same iteration count and alternates executable order. The paired interval estimates the median baseline-to-patched CPU ratio.
