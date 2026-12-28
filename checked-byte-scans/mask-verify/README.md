# Scalar mask reuse validation

Built and ran with the standalone [mask reuse change](https://github.com/eyalr/llvm-project/commit/36115581fc9c780736f1e3f41f283efb005fd0d8), LLVM library SHA-256
`7934ffe441d667c9807b21130b41382a32c473b170cd08a4ba7fab66c16c996b`.

From the benchmark root, point `rounded-src` at the LLVM source tree containing
the change and its regression test. Pass the LLVM 24 binary directory, the
directory containing the rebuilt shared library, a fresh scratch directory
and an available CPU number.

```bash
ln -s /path/to/patched-llvm-project rounded-src
mask-verify/run.sh /path/to/build/bin /path/to/build/lib /tmp/llvm-mask-verify 6
```

The runner generates 32 LLVM functions covering the four legal mask widths, all
four integer result widths, and both zero modes. It checks that InstCombine
replaces every little-endian vector intrinsic with scalar `cttz` at the mask
width. The zero-defined cases return the mask width for zero. The zero-poison
cases branch around the count and return `UINT64_MAX` for zero. Repeating the IR
check with a big-endian data layout preserves all 32 vector intrinsics.

The runner also executes the focused InstCombine regression, which checks
potentially poison input, a non-dominating bitcast, an illegal mask width, and
an eight-use mask. The runtime test passes defined data. The poison exclusion
is checked in IR.

| Mask width | Masks tested | Calls checked |
| --- | ---: | ---: |
| 8 | 256 | 2,048 |
| 16 | 65,536 | 524,288 |
| 32 | 50,130 | 401,040 |
| 64 | 50,258 | 402,064 |
| Total | 166,180 | 1,329,440 |

All checks passed. The C oracle exhausts the 8- and 16-bit masks. It tests
zeros, all ones, every single-bit set and clear, runs of ones, and 50,000
deterministic pseudorandom samples per wider mask. It computes the first set
bit by scanning one bit at a time and verifies the packed mask store in each
zero-defined case.
