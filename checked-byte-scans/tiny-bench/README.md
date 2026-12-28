# Two-byte scalar cutoff experiment

This comparison tests the combined rounded and mask-reuse compiler with an added scalar cutoff for trip counts of two or less. It uses the same upstream and tuned controls, original scanner source and driver, eight frozen profiles, and record bytes as the [mask benchmark](../mask-bench/README.md). The 58 late-trained boundary cases and ten mixed-profile mismatch cases follow the same execution and measurement protocol. Build hashes establish which other profiles match the combined compiler.

## Build and code generation

The cutoff LLVM library SHA-256 is `43ee47d96be84ed923c9637ddf99a691f3da4e938a4f68b7617da6c558102ed0`. The upstream and tuned controls all match their earlier tip binaries. The cutoff changes only the late and mixed profile scanner builds compared with the prior combined compiler. The other six scanner objects and ELF files are identical, including all three real-profile modules that the mask optimization changes.

| Late-IR code size | Upstream | Current tuned | Rounded with mask reuse | Two-byte cutoff |
| --- | ---: | ---: | ---: | ---: |
| Whole ELF `.text` | 3,045 B | 3,445 B | 3,301 B | 3,413 B |
| Bounded Git | 219 B | 218 B | 229 B | 229 B |
| Bounded JSONB | 199 B | 262 B | 201 B | 242 B |

The late-trained bounded Git function branches to the scalar path when the trip count is two or less. In the mixed build both bounded function sizes match the previous combined compiler, and total `.text` grows by 32 B.

Both full SQLite API objects and executables match the prior combined build. The mixed-IR SQLite application also matches the tuned compiler. There is no new application timing run for the cutoff because the binaries match exactly.

## Scanner results

| Late-trained input | Cutoff / tuned CPU speedup (95% interval) | Cutoff / upstream CPU speedup (95% interval) |
| --- | ---: | ---: |
| Git, 2-byte late hit | 1.259× (1.116–1.684) | 1.099× (0.773–1.519) |
| Git, 2-byte no hit | 1.213× (1.070–1.807) | 1.164× (0.760–2.390) |
| Git, 3-byte late hit | 0.966× (0.796–1.102) | 0.829× (0.751–0.891) |
| Git, 31-byte late hit | 4.619× (4.563–5.090) | 4.499× (3.059–5.308) |
| JSONB, 31-byte late hit | 6.004× (5.453–9.006) | 4.667× (3.933–7.220) |
| Git, 32-byte late hit | 0.541× (0.512–0.724) | 2.159× (1.937–3.909) |
| JSONB, 33-byte no hit | 0.677× (0.625–0.787) | 3.608× (2.999–4.089) |

The table reports the initial seven-pair pass. The bounded Git function's optimized disassembly at the same addresses shows only the cutoff comparison and branch condition changing from the prior combined build. The above-threshold vector path remains the same. The rounded 32- and 33-byte controls can still lose to tuned, and the 31-byte late-hit improvements remain.

| Git confirmation, 25 paired rounds | Cutoff / tuned CPU speedup (95% interval) | Cutoff / upstream CPU speedup (95% interval) |
| --- | ---: | ---: |
| 2-byte late hit | 1.167× (1.024–1.298) | 0.932× (0.759–1.062) |
| 2-byte no hit | 1.007× (0.937–1.239) | 1.040× (0.944–1.120) |
| 3-byte late hit | 1.015× (0.944–1.086) | 0.880× (0.838–0.926) |

The longer confirmation intervals include parity against upstream for both two-byte cases. The three-byte late-hit slowdown against upstream persists. Against tuned, the three-byte interval includes parity. The follow-ups are recorded separately in `threshold-repeat-results.json` and `three-byte-repeat-results.json`.

In the mixed-profile mismatch test, bounded all-length CITM measured 2.690× (1.882–5.293), bounded Twitter 2.379× (1.943–2.918), and bounded Git 0.992× (0.904–1.327) versus tuned. Raw reports include CPU per call, peak RSS, and every checked result digest.

## Reproduce

```bash
EARLY=/path/to/early-bench-build
CHECK=/path/to/check-bench-build
TIP=/path/to/tip-bench-build
ROUND=/path/to/round-bench-build
BUILD=/path/to/tiny-bench-build
UPSTREAM_LIB=/path/to/tip-upstream-lib
TUNED_LIB=/path/to/tip-lib
CANDIDATE_LIB=/path/to/tiny-lib
OUT=tiny-bench

python3 mask-bench/stage.py --build "$BUILD" --rounded "$ROUND" --check "$CHECK"
python3 rounded-bench/rounded.py rebuild --original "$EARLY" --tip-build "$TIP" \
    --build "$BUILD" --upstream-dso "$UPSTREAM_LIB" --tip-dso "$TUNED_LIB" \
    --round-dso "$CANDIDATE_LIB" --output "$OUT/rebuild-hashes.json" --cpu 7
python3 mask-bench/compare.py "$OUT/rebuild-hashes.json" \
    --against combined=mask-bench/rebuild-hashes.json --output "$OUT/artifact-comparisons.json"
python3 rounded-bench/rounded.py run --build "$BUILD" --cpu 8 --pairs 7 --target-ms 60 \
    --output "$OUT/late-results.json"
python3 rounded-bench/rounded.py run --mode mixed-ir --build "$BUILD" --cpu 8 --pairs 7 \
    --target-ms 60 --output "$OUT/mixed-mismatch-results.json"
python3 rounded-bench/rounded.py rebuild-sqlite --original "$EARLY" --tip-build "$TIP" \
    --build "$BUILD" --upstream-dso "$UPSTREAM_LIB" --round-dso "$CANDIDATE_LIB" \
    --sqlite-input /path/to/sqlite.input.bc --output "$OUT/sqlite-hashes.json" --cpu 7
python3 rounded-bench/rounded.py run --build "$BUILD" --cpu 8 --pairs 25 --target-ms 175 \
    --only git-bounded:git-n2-last --only git-bounded:git-n2-none \
    --output "$OUT/threshold-repeat-results.json"
python3 rounded-bench/rounded.py run --build "$BUILD" --cpu 8 --pairs 25 --target-ms 175 \
    --only git-bounded:git-n3-last --output "$OUT/three-byte-repeat-results.json"
```
