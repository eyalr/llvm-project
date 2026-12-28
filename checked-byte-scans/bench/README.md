# Byte classification benchmark

The benchmark exercises the unmodified SQLite amalgamation and cJSON library through their normal APIs. It also calls two unmodified ASCII case-conversion routines extracted from PHP 7.4.33. The PHP measurements cover those routines in isolation.

| Source | Operations |
| --- | --- |
| SQLite, `8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0` | Prepared statements for `lower(?1)`, `upper(?1)`, `json_quote(?1)`, `json_extract(?1, '$')`, and `quote(?1)` on a BLOB |
| cJSON, `v1.7.19` | `cJSON_ParseWithLength` and `cJSON_PrintUnformatted` |
| PHP, `php-7.4.33` | `zend_str_tolower_copy` and `zend_str_tolower` from `Zend/zend_operators.c` |

The SQLite upper and lower routines apply byte tables over complete strings. SQLite JSON and cJSON exercise parsing and escaping routines that can exit their classification loops early. SQL BLOB quoting exercises a 16-entry conversion table. The build generates SQLite's normal amalgamation and compiles upstream library source separately from the driver. The PHP extraction copies the original table, macro, and two functions verbatim, adds the standard `size_t` header, and supplies the empty ABI macros appropriate to the x86-64 executable. PHP 8 uses hand-written SIMD for its bulk conversion.

## Reproduce

Run from the directory containing this README. The build requires Clang, LLVM opt and llc, Python 3, Bash, curl, GNU make, Tcl, and GNU binutils. It verifies downloaded source hashes before compiling. Supply a matched pair of baseline and patched LLVM builds using the same target and release/assertions configuration.

The measured toolchains used the LLVM 24 package snapshot `204332915b12` with the changed compiler translation units rebuilt at upstream LLVM `b838383f94970b6e23928a48ead0a7a0f68a9de5` in both variants. A rebuild at upstream `d79044f545fd3c332dcc5b283621ba84d77ced6e` with the final patch reproduced all measured objects and executables byte-for-byte. The benchmark links each measured library into a non-PIE executable and uses `-O3 -DNDEBUG -gline-tables-only`. The target is `x86-64-v3`.

```bash
export BENCH_BUILD_DIR=/tmp/llvm-byteclass-bench
export BENCH_MARCH=x86-64-v3
export CLANG=/path/to/clang
export LLC=/path/to/baseline/llc
./build.sh prepare
./build.sh variant main /path/to/baseline/opt
./build.sh variant patch /path/to/patched/opt
./run.py --build "$BENCH_BUILD_DIR/$BENCH_MARCH" --output opt-results.json
```

The opt comparison starts both versions from identical frontend bitcode, runs the default O3 pipeline, and uses the same baseline llc and driver objects for both variants. For an end-to-end Clang comparison when both LLVM versions are available as drop-in shared libraries for the same Clang binary, use the direct build mode.

```bash
./build.sh direct clang-main /path/to/baseline/lib
./build.sh direct clang-patch /path/to/patched/lib
./run.py --build "$BENCH_BUILD_DIR/$BENCH_MARCH" \
  --baseline clang-main --patched clang-patch --pairs 9 --target-ms 110 \
  --output clang-results.json
```

```bash
./run.py --build "$BENCH_BUILD_DIR/$BENCH_MARCH" \
  --baseline clang-main --patched clang-patch --pairs 15 --target-ms 180 \
  --only sqlite:lower:short --only sqlite:upper:short \
  --only sqlite:quote-blob:short --only cjson:parse:short --output short-repeat.json
```

The mixed SQL integration test reuses the same SQLite objects. It populates 768 log rows with mixed casing, several regions, and JSON payloads. The timed query filters out debug entries and computes one result from case conversion, JSON extraction, and JSON quoting.

```bash
./build.sh integration clang-main
./build.sh integration clang-patch
./run.py --build "$BENCH_BUILD_DIR/$BENCH_MARCH" \
  --baseline clang-main --patched clang-patch --mixed-query \
  --pairs 15 --target-ms 180 --output mixed-query-results.json
```

The real-data integration test uses the SQLite checkout's original `src/*.c` and `src/*.h` bytes. One table stores files and the other stores lines, including their original newline bytes. Both scan all rows with `instr(lower(body), 'sqlite3_malloc')` and report the total and matching row counts. Source loading is outside the CPU interval and is included in peak RSS.

```bash
./build.sh real-data clang-main
./build.sh real-data clang-patch
./run.py --build "$BENCH_BUILD_DIR/$BENCH_MARCH" \
  --baseline clang-main --patched clang-patch --pairs 15 --target-ms 180 \
  --source-dir "$BENCH_BUILD_DIR/src/sqlite-8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0/src" \
  --output source-query-results.json
```

Set `--cpu` to an available CPU on a relatively idle host. Pass `--only sqlite:lower:plain` to isolate a case. Each build captures loop-vectorizer remarks. Use `llvm-objdump -d --disassemble-symbols=lowerFunc,upperFunc` on the SQLite object and `llvm-objdump -d --disassemble-symbols=zend_str_tolower,zend_str_tolower_copy` on the PHP object to verify workload coverage.

## Inputs and measurement

Each case cycles over 64 generated inputs. The short corpus includes empty strings and lengths around common vector widths. Plain and large strings resemble log messages. Mixed strings contain quotes, backslashes, newlines, and UTF-8. Dense strings contain frequent JSON escapes. The PHP in-place case copies each input into reusable scratch space before calling Zend. cJSON parsing times its normal allocation and decoding plus one checked copy of the result so the driver can release the parsed object. Inputs are generated locally and the intervals report measurements from a single machine.

The runner hashes every output byte outside the timed region and compares full-output digests across builds. It validates case conversion against an independent ASCII oracle over all 256 byte values, including embedded zeros and bytes above ASCII. It checks JSON decoding against the original text. Timed iterations also accumulate a checksum. A process warms all 64 inputs before measuring the timed loop. The runner alternates baseline-first and patched-first order, calibrates iterations using the baseline, and reports median paired CPU speedup with a 95% bootstrap interval. CPU time uses `CLOCK_PROCESS_CPUTIME_ID`. Peak RSS uses Linux process `VmHWM` and includes library startup, corpus memory, and execution. ELF section sizes report code and read-only data separately. ELF file size includes line-table debug information.

The build records user CPU time, system CPU time, and peak RSS for each compiler invocation. The final direct Clang comparisons exclude source extraction, driver compilation, and linking from the compile figures. Small inputs can amplify the cost of the vector loop's runtime checks, and measurements near 1× depend on host noise.

## Results

The direct Clang run used one pinned CPU of an AMD EPYC 9V74 host. All 45 case/output checks passed. Each case used nine alternating-order pairs with roughly 110 ms of baseline CPU time per measurement. Results below give median paired speedups using baseline CPU time divided by patched CPU time.

| Workload | Short | Plain ASCII | Mixed | Dense escapes | Large ASCII |
| --- | ---: | ---: | ---: | ---: | ---: |
| SQLite `lower()` | 1.05× | 3.91× | 1.78× | 1.52× | 1.77× |
| SQLite `upper()` | 0.99× | 4.76× | 2.52× | 1.59× | 2.25× |
| PHP `zend_str_tolower_copy` | 1.58× | 11.33× | 8.04× | 5.10× | 10.76× |
| PHP `zend_str_tolower` | 1.29× | 8.12× | 5.70× | 3.71× | 8.29× |

The primary run found no 95% bootstrap interval wholly below 1.00×. Short SQLite case conversion intervals included 1.00×, and the median speedup ranged from 0.92× to 1.06× across the JSON and BLOB controls. The cJSON object was byte-identical across builds. The largest change in a case's median process peak RSS was 4 KiB. The narrowed patch leaves SQLite's 16-entry BLOB hex conversion loop unvectorized.

A longer follow-up ran 15 pairs of four short-input cases. The median speedup and 95% bootstrap interval were 1.16× (0.90–1.48) for SQLite `lower()`, 1.09× (0.90–1.19) for `upper()`, 1.03× (0.86–1.13) for BLOB quoting, and 1.00× (0.93–1.02) for cJSON parsing. The follow-up did not reproduce the 0.92× initial estimate for short BLOB quoting.

The mixed SQL query measured 1.01× (0.91–1.16) over 15 pairs. Median peak RSS was 2,596 KiB for both builds, and the aggregate results matched. The transformation's gains on the isolated long-string operations did not translate into a clear speedup for this query. See `mixed-query-results.json`.

The real source corpus contained 149 files, 227,045 lines, and 7,732,847 bytes. The independent byte-level oracle and both SQLite builds agreed on 59 matching files and 193 matching lines. Each case used 15 pairs on the final compiler's library objects.

| Real source query | Median CPU ms per query, baseline → patched | Paired speedup and 95% bootstrap interval | Peak RSS, baseline → patched |
| --- | ---: | ---: | ---: |
| One row per file | 17.623 → 13.055 | 1.40× (1.25–1.53) | 11,952 → 11,952 KiB |
| One row per line | 56.044 → 55.572 | 1.07× (0.91–1.15) | 12,396 → 12,392 KiB |

The source-query executable's `.text` grew from 1,160,033 to 1,160,673 B and `.rodata` grew from 91,985 to 92,273 B. ELF file size grew from 2,906,448 to 2,906,592 B. See `source-query-results.json` for the complete pairs, independent match counts, and size measurements.

| Executable | ELF .text, baseline → patched | ELF .rodata, baseline → patched | ELF file, baseline → patched |
| --- | ---: | ---: | ---: |
| SQLite | 1,161,838 → 1,162,478 B | 92,640 → 92,960 B | 2,906,552 → 2,910,792 B |
| cJSON | 22,251 → 22,251 B | 2,849 → 2,849 B | 75,344 → 75,344 B |
| PHP routines | 5,503 → 4,527 B | 1,537 → 1,697 B | 26,568 → 26,568 B |

| Direct Clang compilation | CPU seconds, baseline → patched | Peak RSS, baseline → patched |
| --- | ---: | ---: |
| SQLite amalgamation | 49.293 → 44.806 | 302,448 → 304,120 KiB |
| cJSON | 0.756 → 0.511 | 110,736 → 109,888 KiB |
| PHP extraction | 0.072 → 0.049 | 102,404 → 100,940 KiB |

The compilation table contains one invocation per source and toolchain. It shows observed build costs and does not establish a reproducible change in compilation time. `clang-results.json` and `short-repeat.json` contain the pairs, resource measurements, and output digests. `codegen.txt` records the corresponding vectorizer remarks and disassembly counts.

Two further rebuilds produced byte-identical x86 executables and objects for all three sources. The first included the extended classifier input freeze and took 39.953 and 39.285 SQLite compile CPU seconds, with peak RSS of 304,404 and 304,196 KiB. The second included final NEON lowering and the newer upstream DAG combiner, and took 32.747 and 39.918 CPU seconds, with peak RSS of 313,968 and 314,168 KiB. The three pairs disagree on the direction of the CPU-time change, so the compile-time effect remains inconclusive. See `freeze-guard-rebuild.json` and `latest-main-rebuild.json` for the hashes and compilation data.
