# Byte classification correctness checks

Run on x86-64 Linux with AVX2, Python 3, and an LLVM 24 build containing
`clang`, `opt`, and `llc`.

```sh
./verify/run.sh /path/to/llvm/bin
```

Omit the directory to use LLVM tools from `PATH`. The optional second argument
is `auto` (default), `avx2`, `avx512`, or `all`. AVX-512 modes require
AVX512BW and AVX512VL. The AVX-512 case uses LLVM's predicated tail folding.
Each run uses a temporary build directory.

The classification cases exercise all 256 byte values at 64 offsets, lengths from
0 to 1,024, protected pages at input and output boundaries, overlapping buffers,
and bounded early exits. The optimized implementations are compared against the
same source compiled at `-O0` and, where applicable, against the expected table
values directly. The call-buffer case checks forward and backward overlap,
in-place operation, and disjoint ranges through a destination returned by
an unannotated call.

| Run on the patched LLVM tools | Passing cases |
| --- | ---: |
| AVX2, automatic vector width | 86,368 |
| AVX-512, 32 lanes with masked tail folding | 86,368 |
| Call-returned destination and runtime alias fallback | 65,600 |

The differential checks also run on unmodified LLVM. The LLVM lit regression
`llvm/test/Transforms/LoopVectorize/X86/byte-classification.ll` checks the SIMD
code and the scalar fallback in the emitted IR.

The [LLVM unit test comparison](UNIT-RESULTS.md) records the upstream and
patched suite results, including test-environment limitations.
