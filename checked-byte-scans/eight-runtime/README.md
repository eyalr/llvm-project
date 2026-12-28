# Guarded verification of automatic eight-lane counts

This tool checks the LLVM build with the automatic VF8 count and VF4 epilogue.
It generates the LLVM IR fixture, verifies and vectorizes it, compiles the
result using `llc`, and compares the native code with a scalar C oracle.
It needs Linux on an x86-64 host that supports Haswell instructions, Python
3.11 or later, and matching LLVM tools with X86 and AArch64 targets enabled.

Run from the repository root. Set `LLVM_TOOLS` to the directory containing
`opt`, `llc`, and `clang`, and `LLVM_CANDIDATE_LIB` to the directory containing
the tested `libLLVM.so`. Preserve any existing library search path required by
those tools.

```sh
python3 eight-runtime/run.py \
  --tools "$LLVM_TOOLS" \
  --lib "$LLVM_CANDIDATE_LIB" \
  --cpu 7 \
  --output eight-runtime/results.json
```

The driver and LLVM tools inherit the selected CPU affinity. Build
intermediates and the executable live in a temporary directory. The report
records the candidate DSO and generated fixture hashes.

## Coverage

Six eligible functions cover a zero accumulator, a caller-supplied seed,
commuted mask, comparison and addition operands, both predicate polarities,
and two independent sets of ranges with multibit table values. The irregular
table control retains its lookup and uses the narrower plan. The C oracle
uses direct range comparisons and unsigned 64-bit addition. The driver is
compiled with loop and SLP vectorization disabled.

The native run checks every length from 0 through 192 at all 32 start
alignments and at both boundaries of a readable page surrounded by guard
pages. It also checks near-full pages and runs each of the 256 possible
bytes through a 65-byte page-end input. Four input patterns exercise mixed,
all-matching and all-missing cases. Seed values bracket the 32-bit boundary
and force unsigned 64-bit wrap. The report counts those events separately
for eligible inputs large enough to enter the VF8 main loop.

## Recorded results

| Target | Eligible main VF | Eligible epilogue VF | Irregular main VF |
| --- | ---: | ---: | ---: |
| x86-64 Haswell | 8 | 4 | 4 |
| Baseline x86-64 | scalar | scalar | scalar |
| Baseline AArch64 | 16 | 8 | scalar |

The six eligible Haswell main loops each contain two eight-byte vector
loads and no table lookup. All three targets passed LLVM IR and VPlan
verification and produced an ELF object for the requested architecture.
Only the Haswell object was executed.

All 2,050,664 oracle calls passed across 26,632 inputs. Inputs large enough
for the wider loop accounted for 182,605 crossings of the 32-bit boundary
and 387,491 unsigned 64-bit wraps. The detailed report is in `results.json`.
