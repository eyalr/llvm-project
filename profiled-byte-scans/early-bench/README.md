# Profile-guided early-exit byte classification

The comparison uses LLVM upstream at `d79044f545fd3c332dcc5b283621ba84d77ced6e`, the prior byte-classification commit `b7b732e`, and the early-exit candidate `9fe45e895922ef5fabaaea11b29797e16ac1a874`. The compiler used its ordinary O3 pipeline and `x86-64-v3`. No vectorization hints or manual branch weights were added to the input source.

The final x86 build used the following LLVM shared-library SHA-256 hashes.

| Variant | LLVM shared-library SHA-256 |
| --- | --- |
| Upstream | `7763828ab2bbef21662697fbb02ac608dc11bc1619c76f3904baa48c6427b5cf` |
| Existing byte classification | `5537b53384fc7ea85a140d91541c370740ec03626b5153a643605e2474525d7e` |
| Early-exit candidate | `a4599fb945cece96092684ee19c64a9b3842ccb49122ffd99b701004d8823e92` |

## Workloads

| Workload | What runs |
| --- | --- |
| Git v2.48.0 | Exact `ws_blank_line` function body and original `sane_ctype` table and macros. The corpus includes Git's checked-in `t4100` patch hunk lines. The application-shaped subset keeps context and added lines only and removes the one-byte diff prefix. |
| SQLite JSONB | Exact `JSONB_TEXT` case body from `jsonbValidityCheck` and original `jsonIsOk` table at SQLite `8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0`. The extracted case uses a payload-relative error index. The real corpus uses original decoded strings from the CITM catalogue in simdjson-data. |
| Complete SQLite control | Unchanged SQLite amalgamation executing prepared `SELECT json_valid(?1,8)` on BLOBs. Inputs include original JSONB test literals, the real CITM strings packaged as JSONB_TEXT, and controlled JSONB_TEXT records. |
| libarchive v3.8.3 control | Exact `archive_block_is_null` function on 24 headers and both terminating zero records from the pinned SQLite tar archive. |

The bounded wrappers expose a checked range and a 4,096-byte valid input through a C static array parameter. The local wrappers instead copy the checked input into an ordinary 4,096-byte local array and include the copy in the measured operation. The generic wrappers preserve the original pointer interface's lack of a compiler-visible object bound. This measures unchanged extracted loops at driver call sites with proven bounds. It does not establish that their original Git or SQLite call sites expose those bounds under ordinary compilation.

Controlled Git and SQLite corpora place an early-hit byte first, last, or nowhere in 32- or 4,096-byte inputs. The genuine SQLite corpus has 276 decoded values of 32–55 bytes that are valid JSONB_TEXT payloads. Actual strings remain unchanged when decoded to UTF-8. The Git application-shaped corpus has 462 records of 1–76 bytes. The corpus builder records record counts, byte counts, and independent expected results. The public inputs are available from their pinned source archives or upstream files, and the scanner extracts are downloaded and regenerated at build time.

## Reproduce

Use matching Clang, LLVM opt, llc, llvm-profdata, and the Clang profile runtime. The commands below assume the same Clang and opt executables can load the three selected LLVM shared-library directories.

```bash
export EARLY_BUILD_DIR=/tmp/llvm-early-bench
export LLVM_CODEGEN_LIB=/path/to/upstream-lib
export LLVM_PROFILE_RUNTIME=/path/to/libclang_rt.profile-x86_64.a
export EARLY_PROFILE_KIND=ir

./build.sh prepare
./build.sh variant upstream /path/to/upstream-lib scan
./build.sh variant existing /path/to/existing-lib scan
./build.sh variant early /path/to/early-lib scan

for profile in first late real mixed; do
  ./profile.sh "$profile" /path/to/upstream-lib /path/to/existing-lib /path/to/early-lib
done

python3 run.py --build "$EARLY_BUILD_DIR" --cpu 8 --profile real-ir \
  --only git-bounded:git-apply-test --only json-bounded:json-citm-test \
  --pairs 9 --target-ms 95 --output pgo-example.json
```

Use `./build.sh sqlite-input` before the equivalent three `variant NAME LIB sqlite` commands to generate the SQLite amalgamation frontend bitcode from the same archive. The SQLite build requires make, a C toolchain and Tcl. Alternatively, set `EARLY_SQLITE_INPUT` to the already-prepared frontend bitcode from that pinned amalgamation. Pass `--suite sqlite` to the runner for the SQL control.

To train and test the complete SQLite API, reuse that same frontend bitcode.

```bash
./profile-sqlite.sh /path/to/upstream-lib /path/to/existing-lib /path/to/early-lib
python3 run.py --build "$EARLY_BUILD_DIR" --cpu 8 --suite sqlite --profile mixed-ir \
  --pairs 7 --target-ms 85 --output sqlite-pgo-results.json
```

The PGO script uses one instrumented upstream trainer per profile. It merges the resulting raw data once and supplies that same profile to each compiler. IR PGO uses `-fprofile-generate` and `-fprofile-use`. Set `EARLY_PROFILE_KIND=source` for Clang source PGO with `-fprofile-instr-generate` and `-fprofile-instr-use`.

The `first` and `late` trainers exercise controlled 4,096-byte inputs with the hit at one end. The `real` trainer uses the first two Git patch fixtures and four fifths of the eligible CITM records. The other Git patch and every fifth eligible CITM record are held out. The `mixed` trainer adds equal controlled first-hit and late-hit calls to the real training mix. Each bounded and local wrapper sees 12,288 real calls and 2,048 calls of each controlled kind in that profile. The fixed-length wrappers see equal first-hit and late-hit counts.

The runner rotates the three execution positions on one pinned CPU and checks both complete-corpus and timed-loop digests across builds. Controlled cases have individual result oracles. CPU time covers the hot scan loop and its caller, including the checked copy in local wrappers. Linux VmHWM covers the process, input allocation, and initialization. Object and executable sizes and selected symbol sizes are recorded in the JSON results. A reported CPU speedup divides baseline CPU time by candidate CPU time within each round.

## Early-hit risk found before profile gating

An experimental ungated implementation sped up 4,096-byte Git late and no-hit scans but slowed the first-hit case. The SQLite extract showed the same pattern. Those exploratory measurements are in `pre-mitigation-results.json` and `json-pre-mitigation-results.json`. Profiles record training behavior, and benchmarking a first-hit case with a late-hit profile deliberately tests a distribution mismatch.

## Results

No-profile and first-hit-profile scanner objects and linked executables were byte-identical across all three compiler variants. This equivalence includes the direct Git generic control and libarchive scanner control. The complete unprofiled SQLite object and ELF were also byte-identical between the prior byte classification and the final candidate. Its genuine JSON control measured 0.99× (0.84–1.26) with median peak RSS of 3,184 KiB for both.

| IR PGO training | Test case | CPU speedup vs b7 and paired 95% interval |
| --- | --- | ---: |
| First hit | Git first hit | 0.96× (0.87–1.06) |
| First hit | SQLite first hit | 0.91× (0.74–1.04) |
| Late hit | Git late hit | 10.74× (9.73–13.83) |
| Late hit | SQLite late hit | 15.72× (13.47–16.13) |
| Late hit | Git first hit, profile mismatch | 0.72× (0.60–0.93) |
| Late hit | SQLite first hit, profile mismatch | 0.71× (0.68–0.84) |
| Real records | Held-out Git patch lines | 1.02× (0.87–1.63) |
| Real records | Held-out CITM values at least 32 bytes | 4.28× (3.43–6.63) |
| Mixed | Matched Git input mixture | 7.76× (6.03–8.71) |
| Mixed | Matched SQLite input mixture | 14.32× (12.43–17.11) |

The matched mixed tests ran 12 rounds over 512 records each. They combined 384 held-out genuine records, 64 controlled first-hit records, and 64 controlled late-hit records in a reproducible order. The overall improvement is sensitive to the long late-hit scans. On the separate first-hit input the same mixed-trained binaries measured 0.66× (0.62–0.86) for Git and 0.72× (0.58–1.01) for SQLite. The initial occurrence split for CITM strings of at least 32 bytes shared 40 distinct values and 49 of its 56 test occurrences with training. The distinct-value follow-up below tests independent data.

| Scanner build | ELF .text, b7 → candidate | ELF .rodata, b7 → candidate | ELF file, b7 → candidate |
| --- | ---: | ---: | ---: |
| No profile | 2,757 → 2,757 B | 1,103 → 1,103 B | 22,336 → 22,336 B |
| First hit | 2,613 → 2,613 B | 1,103 → 1,103 B | 22,656 → 22,656 B |
| Late hit | 3,045 → 3,349 B | 1,103 → 1,375 B | 22,728 → 22,576 B |
| Real records | 2,709 → 2,725 B | 1,103 → 1,247 B | 22,568 → 22,560 B |
| Mixed | 3,077 → 3,349 B | 1,103 → 1,375 B | 22,784 → 22,592 B |

Matched mixed Git and SQLite peak RSS medians were 2,708 → 2,706 KiB and 2,708 → 2,708 KiB respectively. The real-trained bounded and local Git symbols and local SQLite symbol each retained the same machine bytes and relative relocation records across variants. `code-evidence.json` records this comparison. The ordinary local SQLite wrapper still exercises application-like staging and is a control in the real-trained build.

Source PGO kept the SQLite table test and its apostrophe exception as separate branches in this benchmark, and the vectorizer could not calculate the loop count. The IR PGO runs above use the same original C source and instrument it after early optimization.

### All-length CITM

The all-length filter retained 734 occurrences of 256 distinct values, spanning 4–55 bytes. There were no empty values. Keeping all occurrences of every fifth ordered distinct value in the test split yielded 381 training occurrences of 204 values and 353 test occurrences of 52 values, with zero value overlap. The test has 271 occurrences shorter than 32 bytes and 82 at least 32 bytes.

All three all-length-trained scanner objects and executables were byte-identical. Mixed-length held-out measurements were 0.887× (0.742–1.023) for the bounded wrapper and 0.896× (0.778–1.131) for the local wrapper. Those point estimates are timing variation between identical binaries. The candidate did not trigger on this more representative CITM length distribution. See `pgo-citm-all-lengths-results.json` for the separate short and longer buckets.

LLVM's missed analysis remarks for the all-length run included an uncomputable loop count and memory-reordering concerns in the bounded wrapper, and potentially faulting loads in the local wrapper. The compiled objects were compared directly, so the absence of a transformation does not depend on interpreting a single diagnostic.

### Independent longer-string controls

The original CITM occurrence split shared training values with 49 of its 56 test occurrences. Reusing the distinct all-length partition and filtering each side to at least 32 bytes gives 194 training and 82 test occurrences, with no shared values and 30 distinct test strings. The bounded wrapper measured 3.96× (3.13–4.42) against b7 on those independently held-out values. The local wrapper still had identical function bytes and relative relocations. Its 1.23× point estimate is not evidence of a transformation.

A second genuine corpus used unchanged compatible `statuses[].text` values from simdjson-data's pinned Twitter benchmark file. The corpus has 80 eligible occurrences of 22 distinct values, spanning 47–417 bytes. Its value-disjoint test split contains five distinct texts of 73–337 bytes. The bounded wrapper measured 6.51× (5.12–8.22) and the ordinary local-buffer wrapper measured 4.60× (4.22–5.49) against b7. Both wrappers changed machine code. The tiny holdout limits what this comparison establishes about broader inputs.

To reproduce the three independent-profile controls, train `real-all`, `real-distinct32`, and `real-twitter` with `EARLY_PROFILE_KIND=ir` and the same `profile.sh` command described above. Select the corresponding `-ir` profile and `json-citm-all-test`, `json-citm-all-test-atleast32`, or `json-twitter-test` when running the benchmark. The raw results include the short and longer all-length buckets and per-variant CPU, RSS, and executable sizes.

### Complete SQLite with IR PGO

The complete SQLite API was independently trained from instrumented LLVM bitcode using genuine CITM training strings and controlled first- and late-hit JSONB_TEXT BLOBs. All three final library objects and linked executables were byte-identical across upstream, b7, and the candidate. The eight prepared `json_valid(?1,8)` cases all returned matching results. The held-out CITM case had identical 1,984 KiB median peak RSS and measured 0.92× (0.66–1.16) against b7. The shared executable had 820,290 B of `.text`, 73,921 B of `.rodata`, and a file size of 2,172,608 B. See `sqlite-pgo-results.json` and `sqlite-no-profile-results.json` for the complete application controls.
