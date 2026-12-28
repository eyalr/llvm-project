# Randomized byte-count oracle

The generator builds 63 constant-table count loops from a fixed seed and
runs them through LLVM's default O3 pipeline with IR and VPlan verification.
The native C driver computes its reference by looking up each original table
entry and testing the requested flags. It exercises all 256 byte values in
uniform inputs and changes every lane across mixed inputs, with windows at
both ends of a readable page. Lengths include 0–5 and boundaries near 8, 16,
32 and 64 bytes. Seven seeds include additions that wrap modulo 2^64.

The tables include empty and full classes, singletons, complements, high-byte
ranges, disjoint bit-paired ranges, ranges that cross the bit being tested,
unequal widths, irregular sets, and repeated values with one- and two-bit
flag masks. The script requires signed, merged and nonmerged fast paths in
the normal build, and unsigned VF8 classification with POPCNT disabled.

```sh
# Set LLVM_BIN and TINY_LIB to the LLVM tools and candidate library directories.
python3 range-oracle/run.py --tools "$LLVM_BIN" --lib "$TINY_LIB" \
  --cpu 4 --output range-oracle/guarded.json
```

The reported run passed 7,902,720 comparisons in each configuration, including
1,467,444 unsigned wraps in each. Generated IR and executables are temporary.
