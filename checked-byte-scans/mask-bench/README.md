# Byte-scan mask reuse benchmark

This comparison rebuilds the upstream LLVM control, the current tuned compiler, and a compiler with the proposed mask reuse. It uses the existing [rounded-bound scanner suite](../rounded-bench/README.md), including all 58 late-trained boundary cases and ten mixed-profile mismatched holdouts. The prepared record bytes, merged profiles, original source, and driver objects are shared. Both full SQLite API modes are rebuilt for object and executable comparison.

## Build and code generation

| Compiler variant | Late-IR bounded Git | Late-IR bounded JSONB | Late-IR executable `.text` |
| --- | ---: | ---: | ---: |
| Upstream | 219 B | 199 B | 3,045 B |
| Current tuned | 218 B | 262 B | 3,445 B |
| Rounded only | 277 B | 252 B | 3,541 B |
| Rounded with mask reuse | 229 B | 201 B | 3,301 B |
| Mask reuse only | 218 B | 214 B | 3,301 B |

Both mask builds preserve all 16 prior upstream and tuned scanner artifacts. They also preserve the candidate no-profile, first-IR, and all-length CITM binaries. The two mask candidates have identical objects and executables in the three changed real profiles. The mask-only build uses the combined run's timing evidence in those modes, and only late and mixed needed fresh scanner measurements. The code-size and hash records report every module.

The combined LLVM library SHA-256 is `2cd01ba3171727b358d4a9cf039ef97d50a1bceeb6b214b6ae2bdac078666486`. The standalone mask-only library SHA-256 is `7934ffe441d667c9807b21130b41382a32c473b170cd08a4ba7fab66c16c996b`.

The late combined bounded scanners reuse a `vpmovmskb` result and compute the matching lane with `tzcnt`, replacing the horizontal vector minimum. The mask-only compiler does the same for bounded JSONB and keeps the 32-byte vector entry threshold in both scanners. The unprofiled complete SQLite application also shrinks by 64 B of executable `.text` and 32 B of `.rodata`, with the same ELF file size. The only function that changed size is `wherePathSatisfiesOrderBy` (4,068 to 4,014 B) in `src/where.c` at line 5334 of the pinned revision. Disassembly shows its vector exit using `vpmovmskb` and `tzcnt` in place of the earlier horizontal vector minimum. The mixed-profile SQLite application is byte-identical to the previous compiler.

## Rounded with mask reuse

| Late-trained input | Combined / tuned CPU speedup (95% interval) | Combined / upstream CPU speedup (95% interval) |
| --- | ---: | ---: |
| Git, 2-byte late hit | 0.814× (0.789–0.824) | 0.711× (0.710–0.924) |
| Git, 31-byte late hit | 4.438× (4.112–4.947) | 3.053× (3.009–3.352) |
| JSONB, 31-byte late hit | 6.495× (6.404–6.843) | 4.333× (4.044–6.090) |
| Git, 32-byte late hit | 0.915× (0.871–1.036) | 2.966× (2.855–5.145) |
| JSONB, 32-byte no hit | 0.907× (0.905–0.928) | 4.008× (3.979–4.036) |
| Git, 33-byte no hit | 0.924× (0.895–0.930) | 2.580× (2.544–2.622) |
| JSONB, 33-byte no hit | 0.930× (0.727–1.016) | 3.562× (3.234–3.700) |

The large 31-byte gains persist and several original short and cutoff cases still favor the tuned compiler. With the mixed profile, bounded all-length CITM improved 3.421× (2.584–4.100) and bounded Twitter improved 2.187× (1.449–3.170) over tuned on mismatched holdouts. Local Git measured 0.879× (0.818–0.981) on that mismatch. The maximum change in median peak RSS from tuned was 4 KiB across the combined scanner and application suite. The report compares each candidate to contemporaneous controls, and comparisons to the earlier rounded build are exact artifact and code-size comparisons.

## Mask reuse only

| Timing case | Mask-only / tuned CPU speedup (95% interval) |
| --- | ---: |
| Late-trained Git, 2-byte late hit | 1.117× (1.012–1.199) |
| Late-trained Git, 31-byte late hit | 1.075× (0.972–1.081) |
| Late-trained JSONB, 31-byte late hit | 0.951× (0.841–1.043) |
| Late-trained JSONB, 32-byte late hit | 1.970× (1.215–2.167) |
| Late-trained JSONB, 33-byte no hit | 0.975× (0.633–1.189) |
| Mixed-profile mismatch, bounded all-length CITM | 1.271× (1.079–1.323) |
| Mixed-profile mismatch, bounded Twitter | 1.300× (1.051–1.683) |
| Mixed-profile mismatch, bounded Git | 1.004× (0.874–1.120) |
| Mixed-profile mismatch, local Git | 0.848× (0.729–0.936) |

The 31-byte inputs still exercise the scalar paths. The effect at 32 bytes depends on the hit position and the candidate's reduced exit work. In the local mixed-profile Git case, the mask-only build measured 1.042× (0.743–1.374) versus upstream.

## Real-profile confirmation

The combined and mask-only builds have identical executables in these three changed profile modes. In the initial seven-pair test, the bounded CITM occurrence and Git patch holdouts appeared slower against tuned. A confirmation with 25 pairs and 175-ms calibration windows measured 0.983× (0.921–1.065) for bounded CITM and 0.927× (0.857–1.065) for bounded Git versus tuned. Both intervals include parity. Against upstream, bounded CITM measured 3.970× (3.670–4.205). The bounded Git disassembly only differs in two table addresses, which shift by 32 B. The raw confirmation and initial measurements are separately recorded in `real-repeat-results.json` and `real-ir-results.json`.

## Full SQLite API confirmation

The mask-only and combined SQLite objects and executables match both with and without IR profiling. The changed unprofiled binary passed all 14 outcome comparisons. Following the initial run, 25 pairs with 175-ms calibration windows on short inputs measured 0.958× (0.861–1.126) for a first hit and 1.035× (0.980–1.198) for a late hit versus tuned. Both intervals include parity. See `sqlite-no-profile-results.json` and `sqlite-repeat-results.json`.

## Reproduce

Run from the benchmark repository with the existing prepared inputs and compatible LLVM tools. Use a new build directory and output directory for each compiler candidate.

```bash
EARLY=/path/to/early-bench-build
CHECK=/path/to/check-bench-build
TIP=/path/to/tip-bench-build
ROUND=/path/to/round-bench-build
BUILD=/path/to/combined-bench-build
TOOLS=mask-bench
OUT=mask-bench
UPSTREAM_LIB=/path/to/tip-upstream-lib
TUNED_LIB=/path/to/tip-lib
CANDIDATE_LIB=/path/to/mask-lib

python3 "$TOOLS/stage.py" --build "$BUILD" --rounded "$ROUND" --check "$CHECK"
python3 rounded-bench/rounded.py rebuild --original "$EARLY" --tip-build "$TIP" \
  --build "$BUILD" --upstream-dso "$UPSTREAM_LIB" --tip-dso "$TUNED_LIB" \
  --round-dso "$CANDIDATE_LIB" --output "$OUT/rebuild-hashes.json" --cpu 7
python3 "$TOOLS/compare.py" "$OUT/rebuild-hashes.json" \
  --against rounded=rounded-bench/rebuild-hashes.json --output "$OUT/artifact-comparisons.json"
python3 rounded-bench/rounded.py rebuild-sqlite --original "$EARLY" --tip-build "$TIP" \
  --build "$BUILD" --upstream-dso "$UPSTREAM_LIB" --round-dso "$CANDIDATE_LIB" \
  --sqlite-input /path/to/sqlite.input.bc --output "$OUT/sqlite-hashes.json" --cpu 7

python3 rounded-bench/rounded.py run --build "$BUILD" --cpu 8 --pairs 7 --target-ms 60 \
  --output "$OUT/late-results.json"
python3 rounded-bench/rounded.py run --mode mixed-ir --build "$BUILD" --cpu 8 --pairs 7 \
  --target-ms 65 --output "$OUT/mixed-mismatch-results.json"

for mode in real-ir real-distinct32-ir real-twitter-ir; do
  python3 check-bench/run.py --build "$BUILD" --mode "$mode" --cpu 8 \
    --pairs 7 --target-ms 65 --calibrate-each --output "$OUT/$mode-results.json"
done

python3 "$TOOLS/sqlite-controls.py" --tip-build "$TIP" --build "$BUILD" --mode no-profile
python3 check-bench/run.py --suite sqlite --build "$BUILD" --mode no-profile --cpu 8 \
  --pairs 7 --target-ms 65 --calibrate-each --output "$OUT/sqlite-no-profile-results.json"
```

For a standalone mask-only candidate, select that compiler directory in the same commands and a separate build and output directory. Supply the completed combined compiler via an additional `--against combined=path/to/rebuild-hashes.json`. The comparison checks the exact digests of the merged profiles and shared control artifacts. A mode with a matching ELF can reuse the corresponding timing evidence. Run the late and mixed commands only for changed modes. For changed scanner modes outside those two, invoke `check-bench/run.py --build "$BUILD" --mode <mode> --cpu 8 --pairs 7 --target-ms 65 --calibrate-each --output <report>` with the staged inputs.

For the longer confirmations, use `--pairs 25 --target-ms 175`. Select the two real cases with `--mode real-ir --only git-bounded:git-apply-test --only json-bounded:json-citm-test` and the two full application cases with `--suite sqlite --mode no-profile --only sqlite:sql-short-first --only sqlite:sql-short-last`.
