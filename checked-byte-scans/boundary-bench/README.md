# Git scans at the vector boundary

The [remaining-count overlay](../eight-verify/boundary.patch) changes the padded path for early exits with constant live-outs. Each iteration computes the remaining logical length and uses it to decide whether to continue and whether a hit falls in range. This removes the rounded trip-count calculation from the boolean scan and the index addition from its hit path. A 33-byte miss still examines two vector blocks. The readable-padding proof, first-byte check and scalar cutoff are the same as in adaptive. Scans that return a hit index keep the existing index calculation.

Four replays change only the optimized `git_blank_bounded` IR from the late-trained adaptive compiler.

| Replay | Control-flow change | Git function size |
| --- | --- | ---: |
| Adaptive | Rounded trip count and lane-to-index calculation on a hit | 229 B |
| Remaining count | One remaining-byte recurrence shared by the latch and the hit check | 213 B |
| Hybrid | Dedicated padded path below 32 bytes, full vectors and scalar tail for longer inputs | 309 B |
| Clipped | Shift the hit mask to discard inactive lanes and use a scalar one-byte tail | 275 B |
| Hybrid without the first-byte check | Hybrid with the scalar precheck elided | 276 B |
| Checked | Original checked compiler binary | 218 B |

Each replay passed the LLVM verifier and 65,028 guarded differential checks covering every logical length up to 4,096, all byte values at selected lengths, padding-only stop markers, and random cases. The input allocation ended at a protected page. Git was the only edited function in the replay modules. Timing used nine rotating paired runs on CPU 8, with 8 million calls per short case and 400,000 per 4,096-byte case.

| Late-trained Git input | Remaining / adaptive (95% interval) | Remaining / checked (95% interval) |
| --- | ---: | ---: |
| 3-byte late hit | 1.130× (0.922–1.929) | 1.113× (0.895–1.764) |
| 31-byte late hit | 0.767× (0.566–1.449) | 4.017× (2.482–5.319) |
| 32-byte late hit | 1.122× (0.665–1.376) | 0.982× (0.783–1.097) |
| 33-byte miss | 1.208× (0.535–2.899) | 1.001× (0.852–1.876) |
| 4,096-byte late hit | 0.945× (0.650–1.097) | 0.878× (0.855–1.026) |

The [initial timings](initial-results.json) give boundary point estimates close to checked for remaining count, with wide intervals. The hybrid structure improved the 32-byte hit to 1.134× (1.036–1.326) versus adaptive and measured 0.928× (0.817–1.803) versus checked. The [follow-up timings](followup-results.json) found a cost for clipping at the 32-byte late hit, 0.883× (0.683–0.958) versus adaptive. Omitting the first-byte check lowered first-hit performance to 0.598× (0.553–0.609) at 32 bytes and 0.578× (0.552–0.610) at 4,096 bytes versus adaptive.

## Reproduce the IR probes

Use the [adaptive scanner inputs](../scan-tuning/README.md), restored late IR profile and common driver. Put the LLVM tools on `PATH`. Supply the LLVM shared library directories for adaptive and main, and the matching checked scanner executable with its adjacent object file. `CPU` defaults to 8.

```bash
bash boundary-bench/run.sh "$EARLY_BUILD" "$ADAPTIVE_LIB" "$MAIN_LIB" \
  "$CHECKED_SCANNER" "$RECORDS" "$OUTPUT"
```

## Verify the compiler overlay

Apply [boundary.patch](../eight-verify/boundary.patch) to the [adaptive source](https://github.com/eyalr/llvm-project/commit/0123ec831ed1b31b59229b15219623a64d07fc40) and rebuild LLVM. Set `OVERLAY_SRC` to the root of that checkout. Pass the resulting shared library directory to the verifier. The first check inspects the pre-optimization vectorization of the boolean and index paths. The second uses the PGO scanner with dominator tree, loop info, LCSSA, Scalar Evolution and VPlan verification enabled and runs the guarded oracle.

```bash
bash boundary-bench/verify-compiler.sh "$EARLY_BUILD" "$REMAINING_LIB" "$OUTPUT" \
  "$OVERLAY_SRC/llvm/test/Transforms/LoopVectorize/X86/early-exit-padded-byte-scan.ll"
```

The direct vectorizer test and all 65,028 guarded runtime checks passed with the rebuilt compiler. In the [profile build report](compiler-build.json), the late and mixed executables each shed 32 B of `.text`. Bounded Git shrank from 229 to 213 B and the local Git scanner from 335 to 320 B. All three real-profile executables matched adaptive byte for byte.

The [compiler repeat](compiler-results.json) used 17 rotating paired runs on CPU 8, 16 million calls per short case and 1.2 million per long case. The 31-byte late hit improved versus adaptive to 1.240× (1.048–1.432). At 32 bytes the late hit measured 1.199× (0.995–1.588) versus adaptive and 1.050× (0.857–1.598) versus checked. At 33 bytes the miss measured 1.120× (0.776–1.323) versus adaptive and 0.832× (0.812–1.261) versus checked. Both 4,096-byte cases had intervals below parity against adaptive, at 0.826× (0.606–0.966) for a late hit and 0.776× (0.555–0.971) for a miss.

To reproduce the compiler repeat, build the late-profile scanner with the overlay and the common driver using [build-scans.py](../scan-tuning/build-scans.py), then pass the three executable paths and profile to the fixed-work runner.

```bash
python3 scan-tuning/shared-iterations.py --records "$RECORDS" --merged-profile "$PROFILE" \
  --baseline adaptive --control checked --cpu 8 --pairs 17 \
  --variant "adaptive=$ADAPTIVE_SCANNER" --variant "checked=$CHECKED_SCANNER" \
  --variant "remaining=$REMAINING_SCANNER" \
  --case git-bounded:git-n3-last:16000000 --case git-bounded:git-n31-last:16000000 \
  --case git-bounded:git-n32-last:16000000 --case git-bounded:git-n33-none:16000000 \
  --case git-bounded:git-long-last:1200000 --case git-bounded:git-n32-first:16000000 \
  --case git-bounded:git-long-none:1200000 --output "$OUTPUT/compiler-results.json"
```

The LoopVectorize and LoopAccessAnalysis lit run found 1,347 passes and 396 unsupported cases in the applicable tests. Two additional tests in the shared test tree, `count-byte-classification.ll` and `multi-flag-byte-classification.ll`, exercise changes from the packing and eight-lane branch. Both reported the same failures on adaptive and on the overlay. The loader resolved `opt` to the overlay library using the environment from lit test discovery.

## End-relative replay

The end-relative loop uses a signed offset measured from the logical end. x86 selects an increment and sign branch at the latch. This replay also passed the LLVM verifier and all guarded runtime checks. The [fixed-work repeat](end-relative-results.json) measured 0.752× adaptive for the 4,096-byte miss and 0.867× for the 4,096-byte late hit.

After running the replay build, repeat the end-relative timing with the direct adaptive and checked executables.

```bash
python3 scan-tuning/shared-iterations.py --records "$RECORDS" --merged-profile "$PROFILE" \
  --baseline adaptive --control checked --cpu 8 --pairs 13 \
  --variant "adaptive=$ADAPTIVE_SCANNER" --variant "checked=$CHECKED_SCANNER" \
  --variant "end-relative=$OUTPUT/end-relative.scan" \
  --case git-bounded:git-long-none:1000000 --case git-bounded:git-long-last:1000000 \
  --case git-bounded:git-n32-last:10000000 --case git-bounded:git-n33-none:10000000 \
  --case git-bounded:git-n31-last:10000000 --output "$OUTPUT/end-relative-results.json"
```

## One shared loop with a scalar remainder

The floor replay uses one padded vector for 5–31 bytes. For longer inputs it scans complete vectors and leaves a remainder to the scalar loop. The hit path validates the lane only for 5–31 bytes. At 32 bytes the first vector hit returns without finding its lane, and a 33-byte miss executes one vector and a scalar byte check. The bounded Git function grew by 11 B and linked `.text` stayed at 3,461 B. The verifier and all 65,028 guarded cases passed.

| Git input | Floor / adaptive (95% interval) | Floor / checked (95% interval) |
| --- | ---: | ---: |
| 3-byte late hit | 0.949× (0.864–1.121) | 1.088× (0.978–1.150) |
| 31-byte late hit | 0.993× (0.667–1.310) | 4.717× (3.481–6.459) |
| 32-byte late hit | 0.887× (0.720–1.305) | 1.163× (0.960–1.456) |
| 33-byte miss | 1.204× (0.952–1.346) | 0.863× (0.776–1.061) |
| 4,096-byte late hit | 0.917× (0.829–1.105) | 1.061× (0.712–1.287) |
| 4,096-byte miss | 1.141× (1.007–1.655) | 1.122× (0.859–1.560) |

The [floor replay repeat](floor-results.json) did not establish a speedup for the two boundary cases against checked. The [compiler overlay in floor.patch](../eight-verify/floor.patch) implements the tested loop structure for fixed vector widths of at least 32 when the early exit returns constants. The existing readable-padding proof also applies to this path.

```bash
python3 scan-tuning/shared-iterations.py --records "$RECORDS" --merged-profile "$PROFILE" \
  --baseline adaptive --control checked --cpu 8 --pairs 13 \
  --variant "adaptive=$ADAPTIVE_SCANNER" --variant "checked=$CHECKED_SCANNER" \
  --variant "floor=$OUTPUT/floor.scan" \
  --case git-bounded:git-n32-last:10000000 --case git-bounded:git-n33-none:10000000 \
  --case git-bounded:git-long-none:1000000 --case git-bounded:git-long-last:1000000 \
  --case git-bounded:git-n31-last:10000000 --case git-bounded:git-n3-last:10000000 \
  --output "$OUTPUT/floor-results.json"
```

### Built floor compiler

The direct FileCheck test and all 65,028 guarded differential checks passed with the rebuilt compiler. In the [five-profile build](floor-compiler-build.json), the late and mixed executables grew by 16 B of `.text` and bounded Git grew from 229 to 263 B. All three real-profile scanner executables matched adaptive byte for byte.

The O3 pipeline combined the full-vector and short-vector hit checks into an unconditional `tzcnt` and two scalar comparisons, whereas the IR replay sent full-vector hits directly to the exit. The actual compiler still emitted a single vector followed by the scalar remainder for a 33-byte miss. The full [compiler timing](floor-compiler-results.json) used 17 pairs on CPU 8, with 16 million calls per short case and 1.2 million per long case.

| Git input | Floor compiler / adaptive (95% interval) | Floor compiler / checked (95% interval) |
| --- | ---: | ---: |
| 32-byte late hit | 0.881× (0.577–0.920) | 0.815× (0.610–1.069) |
| 33-byte miss | 1.118× (0.791–1.283) | 0.816× (0.651–0.985) |
| 31-byte late hit | 0.718× (0.583–0.954) | 3.514× (2.765–4.844) |
| 3-byte late hit | 0.945× (0.662–1.250) | 1.159× (0.961–1.853) |
| 32-byte first hit | 0.854× (0.684–1.326) | 0.816× (0.720–1.410) |
| 4,096-byte miss | 0.706× (0.612–0.891) | 0.583× (0.515–0.815) |
| 4,096-byte late hit | 0.771× (0.671–0.812) | 0.779× (0.703–0.819) |

The floor overlay regressed the 31-byte and 32-byte late hits against adaptive. The 33-byte miss remained below checked. The guarded correctness checks passed for both overlays. The performance results favor retaining adaptive.

Apply `floor.patch` to a fresh adaptive checkout. Use `verify-compiler.sh` with the test in the floor overlay to reproduce the direct checks. Build the floor scanner with `build-scans.py` and use the command for the 17-pair remaining-count run above with the floor binary as the candidate. Measure the same seven cases with the same call counts.
