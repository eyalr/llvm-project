# Workload sources and trainers

These files reproduce the input extracts, benchmark drivers and profile training used by the [three-way runner](../check-bench/README.md). `prepare.py` pins each download by revision and SHA-256. Keep the resulting bitcode, profile data and drivers identical for all compilers.

* Git v2.48.0 uses the `ws_blank_line` implementation, its classification table and patch hunk records from the Git test fixtures.
* SQLite revision `8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0` supplies the JSONB_TEXT case of `jsonbValidityCheck` and its table. The extracted case reports the error index relative to the payload. The full API test uses an unchanged amalgamation and prepared calls to `json_valid(?1,8)`.
* simdjson-data supplies original decoded CITM and Twitter strings. The all-length and distinct-value splits keep a string's occurrences on a single side of the train/test boundary. The older occurrence-based CITM split has substantial overlap and is retained for comparison only.
* The libarchive control scans tar blocks from the SQLite source archive.

The bounded functions use a 4,096-byte C static array contract and check the length. The local functions copy into a 4,096-byte stack buffer. These wrappers model two kinds of call sites where LLVM can prove a bound. The generic functions retain the original interfaces.

The [prior benchmark snapshot](https://github.com/eyalr/llvm-project/tree/744a378d1da55172ea6058195e747a81e17baab7/profiled-byte-scans/early-bench) contains the inputs' original measurement records. Use `--fresh` with the new runner when generating profiles and reference binaries locally.
