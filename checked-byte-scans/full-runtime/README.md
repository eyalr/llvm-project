# Guarded full-width byte-count verification

The verifier requires a VF16 main loop with one load and one scalar i64
update, plus a VF4 epilogue. The loops must start at 16 and four bytes,
respectively. Repeating the same checks with forced UF2 requires the VF8 main
loop to use two loads, two independent scalar i64 updates, and the same VF4
epilogue. The expected source GEPs and count def-use chains are checked in IR.
The optimized machine code must contain two scalar POPCNT instructions in
each eligible function by default and three with forced UF2.

Both configurations run the original guarded native oracle before and after
InstCombine. The oracle checks arbitrary starting counts and unsigned wrap,
both predicate polarities, reordered expressions, and every input byte on
the main and cleanup paths. The fixtures use array and packed table GEPs.
An irregular classifier and a table lookup with a nonzero constant offset
serve as table-retention controls. A forced interleave count of two keeps the
controls at a main-loop step of eight, below the usual threshold for a vector
epilogue.

The verifier checks object architecture on Haswell, baseline x86-64, and
baseline AArch64. Candidate and reference vectorized IR must match on both
baseline architectures. A separate Haswell check disables POPCNT and checks
the generated object for the absence of the instruction. Use
`--require-no-popcnt-baseline` to require that its IR also match the reference.

```sh
python3 full-runtime/run.py --tools "$LLVM_BIN" --lib "$FINAL_LIB" \
  --baseline-lib "$EIGHT_TAIL_LIB" --require-no-popcnt-baseline \
  --cpu 8 --output full-runtime/results.json
```
