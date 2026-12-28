# First-byte and merged-bounds correctness

Run on x86-64 Linux with AVX2 and LLVM 24 tools. Pass the tools directory or
omit it to use `PATH`.

```sh
./check-verify/run.sh /path/to/llvm/bin
CHECK_VECTORIZATION=1 ./check-verify/run.sh /path/to/candidate/bin
```

The optional structural checks require the two bounded scans to emit both the
scalar first-byte check and a vector early-exit block. They also check that
the scan with an unknown readable extent stays scalar. Each runtime result is
checked against the same IR compiled without loop vectorization and against
an independent expected result.

- The stack-copy case uses the two incoming control-flow paths produced by
  profile-guided memcpy specialization. It checks every length from 1 to 4096
  with a first hit, last hit, or no hit. It also checks zero and oversized
  lengths with an inaccessible source pointer.
- The bounded scan covers every logical length and hit position in a 256-byte
  region adjoining an inaccessible page. It also uses lengths of `UINT64_MAX`
  to exercise the clamp.
- The scan with an unknown readable extent uses logical bounds beyond an
  inaccessible page. The hit is reached while memory is still readable.
- The poison fixture initializes a byte after the first hit to LLVM poison
  and verifies that the first hit is preserved. Empty inputs also exercise
  the path before the first-byte check.

The matched parent and the candidate each passed 79,620 comparisons. The
candidate also passed all 805,571 comparisons in the earlier byte-class
harness.

The merged-bounds LLVM regression produced a 16-byte NEON scan and a
scalable SVE scan. Both passed machine-instruction verification.

[LLVM unit test comparison](UNIT-RESULTS.md)
