# Short-scan tuning pilot

The restored inputs match the previous experiments byte for byte. The [restoration report](restore-hashes.json) checks five IR profiles, 63 previously measured corpus files, the scanner source, frontend bitcode, driver, and all ten upstream and tuned object and executable pairs. The staged inputs also include the other existing corpora. No profile weights were edited.

The pilot compares complete scanner executables. Its late-IR case list starts with late hits at 2, 3, 4, 7, 31, 32, and 33 bytes for Git and JSONB. It then measures short and vector-boundary no-hits, short first hits, and 4,096-byte controls. Mixed and real profile runs select held-out Git and JSON text records and exercise both the bounded and local-buffer calls. Use multiple `--only OPERATION:CORPUS` options for a focused regression follow-up.

Each distinct executable gets its own CPU calibration rounded to whole passes over the corpus. The pilot rotates executable positions, checks per-record results and compares full and timed output digests. An identical executable is measured once per round and reused across labels. The output includes CPU time per call, peak RSS, paired bootstrap intervals, ELF and object section sizes, selected function sizes, and artifact and profile hashes.

## Reproduce

Prepare a common driver, pinned IR profiles, and corpus files with the [early benchmark](../early-bench/README.md) and the [rounded and mask benchmarks](../mask-bench/README.md). Build each candidate from the same source and use the same merged profile. Pass the executable with its matching `.o` next to it. When the executable also has `.build.json` metadata, the pilot verifies that both artifact hashes and the merged-profile hash agree with that record.

```bash
python3 scan-tuning/pilot.py --records /path/to/staged-records \
    --profile late-ir --merged-profile /path/to/late-ir/merged.profdata \
    --variant upstream=/path/to/upstream-late-ir.scan \
    --variant tuned=/path/to/tuned-late-ir.scan \
    --variant candidate=/path/to/candidate-late-ir.scan \
    --control tuned --cpu 8 --pairs 7 --target-ms 45 \
    --output scan-tuning/late-pilot-results.json
```

Supply additional `--variant NAME=EXECUTABLE` options to pair more builds against the same controls. Choose an available CPU.

## Four-byte cutoff comparison

`build-scans.py` builds the complete O3 PGO scanner for each requested LLVM shared library and verifies its actual library resolution. Use `--variant` labels `upstream`, `tuned`, `checked`, `tiny`, and `candidate` to reproduce all recorded comparisons. The emitted executables and matching objects use names such as `candidate-late-ir.scan`. The build report compares the rebuilt controls with their historical hashes. The real IR, distinct-length CITM, and Twitter modules match the two-byte cutoff candidate exactly, so no new real-profile run is required.

Add the deterministic five-byte Git record group with `python3 scan-tuning/prepare-five.py /path/to/staged-records`, then pass `--also git-bounded:git-n5-last` to the regular late profile pilot. For the mixed-profile mismatch follow-up, select the held-out real corpora with `--also OPERATION:CORPUS`, leaving the four default mixed-workload cases enabled.

### Build verification and code size

All five merged profiles matched the prior experiment. The upstream, tuned, and two-byte-cutoff objects and executables each matched their earlier copies. The recreated tuned build also matched the cached tuned build in all five cases. The new cutoff changes only the late and mixed executables relative to the two-byte cutoff.

| Late-IR code size | Upstream | Tuned | Two-byte cutoff | Four-byte cutoff |
| --- | ---: | ---: | ---: | ---: |
| Executable `.text` | 3,045 B | 3,445 B | 3,413 B | 3,605 B |
| Executable file | 22,728 B | 22,632 B | 22,656 B | 22,808 B |
| Bounded Git | 219 B | 218 B | 229 B | 229 B |
| Bounded JSONB | 199 B | 262 B | 242 B | 318 B |

The bounded Git disassembly of the two cutoff builds differs only in the immediate value 2 versus 4 in the branch to the scalar path. Bounded JSONB also takes the scalar path through four bytes. Its larger scalar path grows the late function by 76 B. The mixed executable grows by 48 B of `.text`, with both bounded function sizes unchanged. See [build hashes and sizes](four-cut-build-hashes.json).

### Initial timing results

The full pilot covered 33 late-trained cases and 14 mixed-profile cases, with seven paired CPU windows per distinct executable. All digests matched. No initial confidence interval lay entirely below upstream. Largest median RSS change versus tuned was 4 KiB in either suite.

| Late-trained input | Four-byte cutoff / upstream (95% interval) | Four-byte cutoff / tuned (95% interval) |
| --- | ---: | ---: |
| Git, 3-byte late hit | 0.979× (0.921–1.036) | 1.095× (1.063–1.150) |
| Git, 4-byte late hit | 0.963× (0.933–1.054) | 1.086× (0.693–1.201) |
| Git, 5-byte late hit | 1.154× (0.915–1.219) | 1.241× (1.052–1.659) |
| Git, 31-byte late hit | 3.023× (2.944–3.269) | 4.326× (3.810–4.694) |
| JSONB, 31-byte late hit | 3.844× (3.761–3.875) | 5.802× (5.728–5.912) |
| Git, 32-byte late hit | 2.901× (2.136–3.348) | 0.869× (0.657–0.935) |
| JSONB, 32-byte no hit | 4.046× (3.942–4.208) | 0.905× (0.876–0.937) |
| JSONB, 33-byte no hit | 3.340× (3.264–3.368) | 0.839× (0.815–0.861) |

Under mixed training, bounded held-out Git measured 1.138× (1.097–1.175) and bounded all-length CITM measured 3.204× (2.889–4.531) versus tuned. The raw [late](four-cut-late-results.json) and [mixed](four-cut-mixed-results.json) reports separate the matched mixed workload from genuine mismatched holdouts and compare directly with both cutoff builds in the same rounds.

### Longer cutoff and boundary repeats

The [confirmation run](four-cut-repeat-results.json) used 19 paired rounds and 135-ms calibration windows.

| Late-trained input | Four-byte cutoff / upstream (95% interval) | Four-byte cutoff / tuned (95% interval) | Four-byte cutoff / two-byte cutoff (95% interval) |
| --- | ---: | ---: | ---: |
| Git, 3-byte late hit | 1.124× (0.919–1.393) | 1.219× (0.975–1.667) | 1.124× (1.031–1.648) |
| Git, 4-byte late hit | 1.138× (0.967–1.329) | 1.211× (1.132–1.460) | 1.115× (0.948–1.254) |
| Git, 5-byte late hit | 1.128× (1.089–1.340) | 1.229× (1.192–1.260) | 0.994× (0.895–1.104) |
| Git, 32-byte late hit | 2.834× (2.025–3.660) | 0.807× (0.660–1.032) | 1.028× (0.783–1.327) |
| JSONB, 33-byte no hit | 3.874× (3.065–4.443) | 0.931× (0.765–1.151) | 1.020× (0.979–1.253) |

The four-byte cutoff improves the three-byte Git late hit against the two-byte cutoff and the four-byte late hit against tuned. At five bytes it retains the vector path and the previous cutoff's performance. The longer repeats of the selected 32- and 33-byte cases do not establish a difference from tuned, and their point estimates remain below parity. The narrower initial interval for the 32-byte JSONB miss still indicates a cost in that case.

## Cutoff chosen from the scalar exit predicate

For fixed vector widths of at least 32, the adaptive candidate uses four scalar iterations for a single integer comparison and two for a compound predicate. The compound JSONB condition can lower to several scalar branches per iteration. Keeping its threshold at two avoids the unrolled four-iteration scalar path. The direct LLVM IR test for both predicates passed using the adaptive DSO with per-pass, dominator, loop-info, and VPlan verification enabled.

The late bounded Git disassembly, including addresses, matches the four-byte build. The adaptive late JSONB function is 242 B, down from 318 B in the four-byte build and equal in size to the two-byte build. Adaptive late executable `.text` is 3,461 B, compared with 3,605 B at four and 3,413 B at two. Mixed executable `.text` remains 3,381 B. The three real-profile executables match both fixed-cutoff variants byte for byte. The [adaptive build report](adaptive-build-hashes.json) records all five profiles and independently checked compiler and artifact hashes.

The [linked disassembly hashes](adaptive-codegen-hashes.json) establish that both mixed-profile Git functions also match the four-byte build. Against tuned, the adaptive bounded and local mixed Git wrappers use the rounded path starting at five bytes, compared with 32 bytes in tuned. The held-out Git patch has 320 records. Of these, 88 are at most four bytes, 146 are 5–31 bytes, and 86 are at least 32 bytes. All 44 full traversals are at most four bytes. On the synthetic 33-byte no-hit case, adaptive executes two full vector blocks while tuned executes one block followed by its scalar tail.

The [initial late](adaptive-late-results.json) and [mixed](adaptive-mixed-results.json) pilots covered the same 33 and 14 cases, with five independent executables per round. The duplicate recreated tuned ELF shared the cached tuned sample. The initial late suite had no intervals wholly below upstream. Bounded 31-byte late-hit scans measured 3.810× (2.414–6.413) for Git and 5.180× (4.493–5.861) for JSONB against upstream. In the initial mixed-profile mismatch run, bounded all-length CITM measured 2.981× (2.783–3.007) and bounded Twitter measured 2.249× (1.619–2.567) versus tuned.

| Late-trained input, 17 × 125 ms | Adaptive / upstream (95% interval) | Adaptive / tuned (95% interval) | Adaptive / four-byte cutoff (95% interval) |
| --- | ---: | ---: | ---: |
| Git, 3-byte late hit | 1.091× (1.054–1.095) | 1.220× (1.190–1.237) | 0.998× (0.990–1.019) |
| Git, 4-byte late hit | 1.085× (1.060–1.102) | 1.173× (1.094–1.243) | 0.984× (0.958–1.008) |
| Git, 5-byte late hit | 1.202× (1.116–1.315) | 1.370× (1.286–1.418) | 0.979× (0.872–1.075) |
| Git, 32-byte late hit | 2.982× (2.777–3.192) | 0.859× (0.726–0.911) | 1.016× (0.908–1.038) |
| JSONB, 32-byte no hit | 5.472× (4.603–6.622) | 0.989× (0.800–1.304) | 1.130× (0.989–1.313) |
| JSONB, 33-byte no hit | 3.686× (3.033–4.065) | 1.060× (0.744–1.288) | 1.079× (0.856–1.504) |

The longer [width and cutoff repeats](adaptive-repeat-results.json) retain the four-byte Git behavior without the late-IR JSONB size increase. Git's 32-byte late hit still loses to tuned. The JSONB 32- and 33-byte no-hit intervals include parity versus tuned.

The late [Git 33-byte no-hit repeat](adaptive-git-33-repeat-results.json) measured 0.790× (0.659–1.033) versus tuned and 2.532× (1.862–3.335) versus upstream. The rounded path executes an extra vector load, although this interval against tuned includes parity.

### Mixed Git holdout calibration

The [per-executable-calibrated repeat](adaptive-git-mixed-repeat-results.json) had an outlier in the local-array case. The four-byte binary got 218,880 calls and a median timed window of about 2.4 ms. Adaptive got 12,817,920 calls and a median of about 262 ms. The target was 120 ms for both. Uneven windows make the per-call estimate sensitive to short-run effects and changing CPU conditions. The resulting 0.552× (0.429–0.845) comparison with the four-byte binary cannot establish a slowdown for the identical linked Git function.

The [fixed-iteration confirmation](adaptive-git-fixed-repeat-results.json) used 17 paired rounds, with 20 million calls per bounded run and 8 million calls per local run for every executable. It retained the same rotating execution and digest checks.

| Mixed-profile Git patch holdout | Adaptive / upstream (95% interval) | Adaptive / tuned (95% interval) | Adaptive / four-byte cutoff (95% interval) |
| --- | ---: | ---: | ---: |
| Bounded | 1.004× (0.812–1.187) | 1.026× (0.738–1.217) | 0.885× (0.631–1.210) |
| Local array | 1.009× (0.831–1.194) | 0.846× (0.690–1.101) | 0.963× (0.855–1.025) |

All fixed-iteration intervals include parity. CPU time still varied, so the follow-up does not establish equivalence in speed. Reproduce with `shared-iterations.py` and the usual benchmark executable and profile options, replacing calibration flags with `--case git-bounded:git-apply-test:20000000 --case git-local:git-apply-test:8000000 --pairs 17 --cpu 8`.
