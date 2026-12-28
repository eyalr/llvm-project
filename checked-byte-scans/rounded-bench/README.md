# Rounded-bound scanner benchmark

The experiment compares upstream LLVM, the current tuned compiler at the same upstream revision, and a rounded-bound candidate. The compiler builds the complete Git and JSONB scanner module from the existing [benchmark source and IR profiles](../check-bench/README.md). The earlier proof of [tip control identities](../tip-validation/README.md) provides the reference objects and executables.

The late-trained benchmark exercises the bounded Git whitespace and SQLite JSONB text extracts at lengths 1, 2, 3, 4, 7, 15, 31, 32, 33, and 4,096. It covers first-byte hits, last-byte hits, and full traversal. At length 1 the first and last hit coincide and are measured once. The 2-, 3-, and 4-byte records extend the original byte patterns with their independent expected results and match the prototype records byte for byte. All 58 input groups are checked and hashed.

The mixed-profile mismatch run uses the unchanged mixed training profile and tests held-out Git patch lines and the original CITM occurrence split, all-length CITM split, distinct longer CITM split, and Twitter JSON text, with bounded and local-buffer calls for each corpus. The full SQLite API build check separately compares unprofiled and mixed IR-profiled artifacts from the unchanged amalgamation and frozen driver.

## Results

The rounded DSO SHA-256 was `c5c17900a448582cb155caf16a1ad255d6305b5d55df72aa6406d644c6b09f76`. All 16 control objects and executables match the prior tip builds. Rounding changed the candidate late-IR and mixed-IR modules. The other six candidate scanner modes and both unchanged SQLite API programs matched their previous objects and executables byte for byte.

| Late-IR code size | Upstream | Current tuned | Rounded |
| --- | ---: | ---: | ---: |
| Entire ELF `.text` | 3,045 B | 3,445 B | 3,541 B |
| ELF file | 22,728 B | 22,632 B | 22,592 B |
| Bounded Git function | 219 B | 218 B | 277 B |
| Bounded JSONB function | 199 B | 262 B | 252 B |

| Late-trained input | Rounded / current tuned CPU speedup (95% interval) | Rounded / upstream CPU speedup (95% interval) |
| --- | ---: | ---: |
| Git, 2-byte late hit | 0.734× (0.567–0.786) | 0.596× (0.518–0.701) |
| Git, 31-byte late hit | 4.822× (4.357–5.295) | 2.919× (2.765–3.231) |
| JSONB, 31-byte late hit | 6.942× (6.876–7.081) | 4.403× (4.309–4.544) |
| Git, 32-byte late hit | 0.751× (0.714–0.777) | 3.049× (2.791–3.341) |
| JSONB, 32-byte no hit | 0.859× (0.817–0.879) | 4.317× (4.211–4.370) |
| Git, 33-byte late hit | 0.675× (0.620–0.816) | 2.573× (2.477–2.723) |
| JSONB, 33-byte no hit | 0.806× (0.796–0.827) | 3.009× (2.975–3.411) |
| Git, 4,096-byte no hit | 0.964× (0.919–1.181) | 11.166× (10.224–12.623) |
| JSONB, 4,096-byte no hit | 1.267× (0.567–1.361) | 19.160× (13.006–19.988) |

Both 4,096-byte first-hit intervals against the tuned build include parity. Git's rounded path uses a vector for inputs as short as two bytes. The disassembly shows an extra vector on a 33-byte full traversal, and a horizontal reduction on the vector hit path to find the matching lane before checking the logical length. The resulting gains below the original vector width coexist with losses on some very short inputs and 32- or 33-byte late/no-hit inputs.

| Real holdout under mixed training | Rounded / current tuned CPU speedup (95% interval) |
| --- | ---: |
| Git patch lines, bounded | 0.970× (0.924–0.988) |
| Git patch lines, local array | 0.718× (0.694–1.112) |
| CITM occurrence split, bounded | 1.322× (1.257–1.382) |
| CITM all-length split, bounded | 2.388× (2.053–2.810) |
| CITM distinct ≥32-byte split, bounded | 1.470× (0.972–1.670) |
| Twitter, bounded | 2.562× (2.430–3.019) |
| Twitter, local array | 1.253× (1.131–1.528) |

The mixed-profile Git local case was 0.777× (0.709–0.809) versus upstream. Across all 68 timing cases the candidate's median peak RSS differs from tuned by at most 4 KiB. Every full and timed digest matched. See [late-results.json](late-results.json) and [mixed-mismatch-results.json](mixed-mismatch-results.json) for exact inputs, iteration counts and CPU per call. The [scanner](rebuild-hashes.json) and [SQLite API](sqlite-hashes.json) rebuild records contain hashes and section sizes.

## Reproduce

Use the frozen prepared source, driver objects and profiles from the earlier benchmark, the staged boundary records, and the [prior tip build](../tip-validation/README.md). Use compatible Clang, opt, and llc tools. Choose an available benchmark CPU and an independent scratch directory.

```bash
ORIGINAL=/path/to/early-bench-build
CHECK=/path/to/check-bench-build
TIP=/path/to/tip-bench-build
BUILD=/path/to/round-bench-build
OUT=rounded-bench

python3 "$OUT/rounded.py" prepare --check "$CHECK" --build "$BUILD"
python3 "$OUT/rounded.py" rebuild --original "$ORIGINAL" --tip-build "$TIP" \
  --build "$BUILD" --upstream-dso /path/to/tip-upstream-lib \
  --tip-dso /path/to/tip-lib --round-dso /path/to/round-lib \
  --output "$OUT/rebuild-hashes.json" --cpu 8
python3 "$OUT/rounded.py" run --build "$BUILD" --cpu 8 --pairs 7 --target-ms 60 \
  --output "$OUT/late-results.json"
python3 "$OUT/rounded.py" run --mode mixed-ir --build "$BUILD" --cpu 8 --pairs 7 \
  --target-ms 65 --output "$OUT/mixed-mismatch-results.json"
python3 "$OUT/rounded.py" rebuild-sqlite --original "$ORIGINAL" --tip-build "$TIP" \
  --build "$BUILD" --upstream-dso /path/to/tip-upstream-lib \
  --round-dso /path/to/round-lib --sqlite-input /path/to/sqlite.input.bc \
  --output "$OUT/sqlite-hashes.json" --cpu 7
```

The rebuild keeps all eight original scanner modes and compares both controls to their prior tip objects and executables. It records candidate artifact and profile hashes and whole-file, section and selected function code sizes. The runner calibrates each distinct executable to a comparable CPU window, rotates executable order, checks the result of each record, and also verifies the timed digests. It reports process CPU per call, peak process RSS, and median paired speedups with 95% bootstrap intervals.
