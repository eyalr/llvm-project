# Early-exit byte classification correctness

Run on x86-64 Linux with AVX2 and an LLVM 24 build containing `clang`,
`opt`, and `llc`.

```sh
./early-verify/run.sh /path/to/llvm/bin
```

Omit the directory to use LLVM tools from `PATH`. The runner compares
`default<O3>` and scalar implementations with independent predicates for JSON
stop bytes, a conditional JSON stop lookup, JSON whitespace, identifier bytes,
the JSONB apostrophe exception, and a masked alphabetic class.

The checks cover all 256 input bytes at 64 alignments, first and later hits,
no hit, and every position in bounds from 0 through 256. The bounded routines
receive a readable 256-byte region and clamp their logical bound to 256.
Profile hints identify the bounded and fixed-size scans that favor continuation.
Unprofiled scans run over the same inputs. Some tests place a hit beyond the
logical bound inside the readable region to detect a false tail match.

The hinted and unhinted routines without a dereferenceability guarantee also
run on buffers that end at a guard page. Those calls can use a logical bound
beyond the readable region, including `SIZE_MAX`, provided the scalar loop
reaches a hit before that page. A zero-length call with a null pointer also
exercises the empty path.

The b7b732e baseline and the candidate each passed 805,571 runtime comparisons.
The baseline's `-O3` pipeline already vectorized an equality scan over a proven
readable region. It left the constant-table scan scalar even with a proven
region because the indexed table load was treated as potentially faulting and
nonconsecutive.

The candidate also vectorized the profiled JSONB OR predicate from
`jsonb-or.ll` in the full `-O3` pipeline. The focused IR regressions check
first-hit and mask behavior, the profile gate, and scalar fallback for
unproven or unsupported inputs on X86, NEON, and SVE.

[LLVM unit test comparison](UNIT-RESULTS.md)
