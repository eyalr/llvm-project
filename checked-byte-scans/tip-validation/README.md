# Benchmark rebuild at LLVM tip

This check rebuilds the timed artifacts from LLVM base `c0d4a97f` at LLVM upstream `91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b`. It compares stock LLVM, the previous optimization, and the tuned first-byte precheck and bounds-proof implementation. Each is rebuilt for eight scanner modes and two full SQLite modes, giving 30 objects and 30 executables.

The rebuild uses the existing source and frontend bitcode, driver objects, merged IR profiles, and target flags from the [timed benchmark](../check-bench/README.md). Unprofiled modes use opt with the corresponding shared LLVM library and llc with the common upstream library at the revision being tested. Profiled modes use the same single-stage Clang build as the original measurements. The check verifies the recorded hash of each timed reference, hashes the input files and compiler libraries, and compares the actual object and executable files. It does not retrain profiles.

## Results

| Suite | Identical objects | Identical executables | Hash report |
| --- | ---: | ---: | --- |
| Scanner | 24/24 | 24/24 | [scan-hashes.json](scan-hashes.json) |
| Unmodified SQLite API | 6/6 | 6/6 | [sqlite-hashes.json](sqlite-hashes.json) |

Every rebuilt executable matches its timed counterpart byte for byte. The original CPU, RSS, and code-size measurements therefore describe the same binaries at this LLVM revision. This check did not measure compiler runtime at the newer revision.

## Reproduce

Use the original `early-bench` prepared workspace and the `check-bench` reference build whose executable and object names begin with `upstream`, `current`, and `candidate-tuned`. The final tuned references use the `--candidate-label tuned` build option. Keep the original inputs at their existing paths because the compiler flags include line-table debug information. Use binary-compatible Clang, opt, and llc tools and three LLVM library directories built at the new revision.

```bash
python3 tip-validation/verify.py \
    --original /path/to/llvm-early-bench \
    --reference-build /path/to/llvm-check-bench \
    --build /path/to/llvm-tip-bench \
    --sqlite-input /path/to/sqlite.input.bc \
    --upstream-dso /path/to/tip-upstream-lib \
    --parent-dso /path/to/tip-parent-lib \
    --tip-dso /path/to/tip-lib \
    --output-dir tip-validation \
    --cpu 7
```

The script builds scanners first and SQLite second, with one compiler process at a time. Choose an available CPU. Use `--suite scan` or `--suite sqlite` to run only one part. The script writes a separate SHA-256 comparison report for each completed suite and returns a nonzero status if any byte comparison fails.
