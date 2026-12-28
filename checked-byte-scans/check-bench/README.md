# First-byte precheck and bounded-scan benchmark

This suite compares an LLVM upstream build, the previous profiled byte-scan implementation at `9fe45e8` rebased onto the same upstream, and the first-byte precheck and bounds-proof candidate. The established Git, SQLite JSONB, and libarchive extracts, standalone drivers, genuine corpora, and merged profiles come from the companion [early-exit suite](../early-bench/README.md). No profile weights are fabricated.

The added inputs exercise lengths 0, 1, 7, 15, 31, 32, and 33. For each nonempty length, the corpus can stop at the first byte, stop at the last byte, or traverse the entire input. Length 1 uses one hit case because its first and last positions coincide. The late-trained IR profile intentionally mismatches the first-hit cases. This exposes the cost of dispatching a whole vector when the first byte answers the query. The matched cases and independent genuine data are measured separately.

Profiled scanner calls include the bounds-bearing wrapper, the ordinary local-array wrapper with its copy, and the original generic pointer control. The complete unmodified SQLite application is measured through `json_valid(?1,8)` separately from the extracted case body. The all-length CITM split keeps every occurrence of one string on the same side of the partition. Distinct32 CITM and Twitter use independent held-out values as well.

## Reproduce on a fresh machine

Prepare the original inputs first. Use three binary-compatible LLVM shared-library directories, a common upstream LLVM code generator, and the matching Clang profile runtime archive. Keep the same working directory from input compilation through rebuilds.

```bash
export EARLY_BUILD_DIR=/tmp/llvm-early-bench
export EARLY_MARCH=x86-64-v3
export EARLY_PROFILE_KIND=ir
export LLVM_PROFILE_RUNTIME=/path/to/libclang_rt.profile-x86_64.a
export LLVM_CODEGEN_LIB=/path/to/current-upstream-lib

./early-bench/build.sh prepare
./early-bench/build.sh sqlite-input

for profile in first late real mixed real-all real-distinct32 real-twitter; do
  ./early-bench/profile.sh "$profile" \
      /path/to/current-upstream-lib /path/to/current-parent-lib /path/to/candidate-lib
done

./early-bench/profile-sqlite.sh \
    /path/to/current-upstream-lib /path/to/current-parent-lib /path/to/candidate-lib
```

The earlier preparation commands emit the reusable, single-trainer merged profiles. If those input artifacts already exist, skip the training. Generate the new boundary records and rebuild each variant from the same local inputs.

```bash
CHECK_BUILD=/tmp/llvm-check-bench
python3 check-bench/prepare.py --original "$EARLY_BUILD_DIR" --build "$CHECK_BUILD" --fresh

for variant in upstream current candidate; do
  case "$variant" in
    upstream) dso=/path/to/current-upstream-lib ;;
    current)  dso=/path/to/current-parent-lib ;;
    candidate) dso=/path/to/candidate-lib ;;
  esac
  python3 check-bench/build.py --fresh --variant "$variant" --suite all \
      --original "$EARLY_BUILD_DIR" --build "$CHECK_BUILD" \
      --dso "$dso" --codegen-dso "$LLVM_CODEGEN_LIB" \
      --sqlite-input "$EARLY_BUILD_DIR/$EARLY_MARCH/sqlite.input.bc"
done

python3 check-bench/run.py --build "$CHECK_BUILD" --mode late-ir --pilot \
    --cpu 8 --pairs 13 --target-ms 135 --calibrate-each \
    --output check-bench/precheck-local-results.json
```

The fresh path needs only local prepared corpora, bitcode, driver objects, and profiles. It does not read the published measurement JSON or require identical objects or executables to another machine. Each build records the SHA-256 of its actual merged profile and compiler libraries. The runner checks that all three consumed the same profile and that their binaries still match the build records. Omit `--fresh` when verifying against the published corpus and object hashes. Choose a CPU available on your machine in place of CPU 8.

Use `--mode real-distinct32-ir`, `real-all-ir`, `real-twitter-ir`, `real-ir`, `mixed-ir`, `first-ir`, and `no-profile` for the other scanner sets. Use `--suite sqlite --mode no-profile` or `--suite sqlite --mode mixed-ir` for the API controls. The runner calibrates process CPU windows, rotates independent executables across rounds, verifies full-corpus and timed result digests, and records ELF and function sizes plus process peak RSS. It executes identical ELF hashes once per round and assigns that observation to each identical variant. As a result, equivalence rows are not independent timing comparisons.

With `--calibrate-each`, each distinct binary gets a comparable CPU window and a whole number of passes over the corpus. The runner compares CPU time per call and verifies the timed digest against the parent implementation at each iteration count. This avoids driving a slower scalar control with the iterations chosen for a faster vector implementation.

## Baseline verification

Both scanner controls were rebuilt at the current LLVM base, `c0d4a97f`. The upstream and 9fe control rebuilds matched the recorded object and executable SHA-256 values for all eight scanner modes. The candidate comparison uses those independently verified controls. A fresh-mode smoke run also successfully staged inputs and rebuilt the late-IR scanner in a directory with no old benchmark JSON, recording the SHA of the local merged profile.

## Initial combined precheck and bounds build

The initial comparison used candidate DSO SHA-256 `0e7f26d39b96785792d1687fd491e17a2d8c100274c1c6ba59db3d63a2eab7ca`. No-profile and first-trained scanner executables were byte-identical across the three compilers. All-length CITM training also produced byte-identical executables.

| Late-trained mismatch or boundary | Candidate / 9fe CPU speedup with paired 95% interval |
| --- | ---: |
| Git, 4,096-byte first hit | 1.544× (1.088–1.769) |
| JSONB, 4,096-byte first hit | 2.202× (1.746–2.493) |
| Git, 32-byte first hit | 1.409× (1.028–2.145) |
| Git, 32-byte late hit | 0.769× (0.695–0.946) |
| Git, 33-byte first hit | 1.641× (1.320–2.085) |
| Git, 33-byte late hit | 0.900× (0.841–0.976) |
| JSONB, 32-byte first hit | 2.098× (1.443–2.391) |
| JSONB, 32-byte no hit | 0.843× (0.680–0.983) |

The first byte is checked on the vector dispatch path after the 32-byte minimum. Disassembly showed the same scalar instructions below that threshold, with different block placement. The candidate still beat upstream at Git 32-byte late hit (3.363×) and JSONB 32-byte no hit (4.720×). The very-short controls and 31/32/33-byte results, including comparisons whose intervals cross parity, are in the raw data.

| Real, all-valid input | Candidate / 9fe CPU speedup with paired 95% interval |
| --- | ---: |
| CITM distinct ≥32-byte holdout, ordinary local buffer | 2.810× (2.644–3.170) |
| CITM occurrence holdout, bounded repeat | 0.903× (0.769–0.967) |
| CITM occurrence holdout, ordinary local-buffer repeat | 2.732× (2.224–3.335) |
| Twitter bounded, repeat | 0.692× (0.610–0.738) |
| Twitter ordinary local buffer, repeat | 0.929× (0.880–0.968) |

The added proof enabled vectorization for the ordinary local JSONB scan on genuine longer strings. The precheck also added work to bounded scans where the first byte never exits, including the five-value Twitter holdout. No hot scanner function grew by more than 44 bytes in this build. `code-size-evidence.json` records sizes and AVX2 byte-comparison counts per function. The initial pilots and the candidate repeats are kept separately.

The focused single-vector repeat used 21 paired rounds with per-executable 155-ms CPU windows. Relative to 9fe, Git 32-byte late hit was 0.962× (0.940–0.976), Git 33-byte late hit was 0.911× (0.871–0.950), and SQLite 32-byte no hit was 0.892× (0.878–0.904). These late-profile controls still incur the first-byte check when there is no immediate result. See `repeat-single-vector-results.json` for the upstream and 9fe comparisons, exact iteration counts, output verification, and RSS.

## Final tuned build

The final DSO SHA-256 is `858db6bf7d4d809cce8c9aa0258645ea588b7e35e05e7e58bb57a79a56b665dd`. The first-byte precheck now requires that profile data record at least one early exit. The new local-buffer bounds proof is also available to the all-valid profiles. `tuned-scanner-hashes.json` verifies that no-profile, first-IR, late-IR, mixed-IR, and all-length CITM produced the same objects and executables as the initial combined compiler. Their timing data still applies. The three changed profile modes were rebuilt and measured again.

| Profile and held-out operation | Tuned / 9fe CPU speedup (95% interval) | Tuned / upstream CPU speedup (95% interval) | Median peak RSS, 9fe → tuned |
| --- | ---: | ---: | ---: |
| CITM occurrence split, bounded | 0.935× (0.828–1.102) | 3.904× (3.523–4.221) | 872 → 872 KiB |
| CITM occurrence split, ordinary local array | 3.384× (3.151–3.630) | 3.465× (3.269–3.811) | 876 → 876 KiB |
| CITM distinct ≥32-byte split, bounded | 0.999× (0.963–1.038) | 3.587× (3.231–3.622) | 980 → 980 KiB |
| CITM distinct ≥32-byte split, ordinary local array | 3.032× (2.965–3.207) | 3.082× (3.043–3.122) | 980 → 980 KiB |
| Twitter holdout, bounded | Identical ELF | 6.529× (6.008–7.118) | 668 → 668 KiB |
| Twitter holdout, ordinary local array | Identical ELF | 4.380× (3.686–4.796) | 672 → 672 KiB |
| Git patch holdout, bounded (occurrence profile) | 0.991× (0.918–1.073) | 0.840× (0.771–1.140) | 1,932 → 1,932 KiB |

The bounded JSONB function's machine bytes, relative relocations, linked disassembly, and addresses match 9fe in all three changed profile modes. The ordinary local JSONB function now vectorizes on the two selected CITM profiles. Its size moved from 293 to 288 bytes in the occurrence profile and 312 to 321 bytes in the distinct ≥32-byte profile. Whole executable `.text` moved from 2,725 to 2,709 bytes and 2,757 to 2,773 bytes, respectively. The full all-length CITM scanner remained byte-identical across all three variants. The gains therefore apply to the separately selected longer workloads. In the mixed-profile test, with a 75% held-out share plus first-hit and late-hit records, bounded Git improved 1.582× (1.037–1.860) over 9fe and bounded JSONB measured 1.034× (0.640–1.153). The single-vector late-profile regressions above still apply. Across all tuned scanner modes the largest hot-function growth from 9fe was 44 bytes, in the mixed-profile local JSONB scan.

For a 31-byte late hit under the late-trained profile, a separate 25-pair repeat measured 0.680× (0.576–0.725) versus upstream for bounded Git and 0.705× (0.651–0.764) for bounded JSONB. Against 9fe the same observations were 1.308× (1.052–1.474) and 1.080× (0.988–1.162). At 31 bytes both patched versions use a scalar loop below the vector dispatch threshold, while upstream unrolls the scalar body eight ways for Git and four ways for JSONB. The precheck is skipped. These results confirm that the inherited short-input gap against upstream persists.

### Full SQLite API

The complete unmodified SQLite amalgamation produced identical object files and executables for the candidate and 9fe both without a profile and with a mixed IR profile. The mixed-profile objects and executables also match upstream. All 28 API cases returned the expected checksums, including fixture JSONB blobs, genuine CITM JSONB text, first- and last-hit inputs, and lengths 0, 1, 15, 31, 32, and 33.

| Full application build | Executable `.text`, 9fe and tuned | ELF file, 9fe and tuned | Median peak RSS on CITM, 9fe and tuned | Tuned / 9fe CPU |
| --- | ---: | ---: | ---: | ---: |
| No profile | 1,160,018 B | 2,904,872 B | 3,184 KiB | Identical ELF |
| Mixed IR profile | 820,290 B | 2,172,608 B | 1,988 KiB | Identical ELF |

The unprofiled upstream executable has 1,159,378 bytes of `.text` and a 2,904,728-byte ELF. An extended repeat ran 25 paired rounds using 175-ms CPU calibration windows. The tuned result against upstream was 1.049× (0.941–1.145) on the original SQLite fixture blobs, 1.019× (0.988–1.054) on CITM JSONB text, 1.008× (0.854–1.062) on short first-hit inputs, and 0.987× (0.917–1.055) on 33-byte no-hit inputs. All four intervals include parity. The tuned compiler and 9fe have the same application output and code size throughout this API suite.

The unprofiled API and tuned Twitter sessions were rerun with alternating execution order for the two unique ELFs. The old runner's reversal canceled its rotation when two unique ELFs were present. The published results use the corrected order.

## Evidence files

- `baseline-rebuild-evidence.json` records the 20 stock and 9fe baseline object and executable hashes, matching the earlier pinned binaries.
- `tuned-scanner-hashes.json` records before and after executable identities and per-function object machine byte, relocation, and linked disassembly comparisons. `code-size-evidence.json` contains the initial candidate's code-size and vector-instruction evidence.
- `tuned-real-ir-results.json`, `tuned-real-distinct32-ir-results.json`, and `tuned-real-twitter-ir-results.json` are the final measurements for modes whose candidate binaries changed. `tuned-sqlite-*-results.json` contains both final end-to-end runs.
- `tuned-sqlite-upstream-repeat-results.json` and `tuned-n31-late-upstream-repeat-results.json` record the final extended 25-pair API and scanner comparisons.
- `final-*-results.json` records the initial combined compiler runs. The tuned hash report authorizes reuse for the five unchanged modes. Late long inputs use equal iteration counts. The boundary and current tuned runs calibrate per executable and compare CPU time per call. Calculations and confidence intervals stay within each run.
- `repeat-*-results.json` records focused repeats of the initial compiler, including the still-applicable late-profile single-vector repeat. `pilot-results.json` and `bounds-pilot-*-results.json` record earlier pilot measurements.
