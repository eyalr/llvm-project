# Targeted tests for the two-byte cutoff

The compiler included the three experimental changes through [0b5ecaa3](https://github.com/eyalr/llvm-project/commit/0b5ecaa325bcab688fedfbbe7a098859f44234d6) on the same upstream changes through [91ad302a](https://github.com/llvm/llvm-project/commit/91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b). The tested LLVM shared library's SHA-256 was `43ee47d96be84ed923c9637ddf99a691f3da4e938a4f68b7617da6c558102ed0`.

| Test group | Passed | XFAIL | Unsupported | Unexpected | Wall time |
| --- | ---: | ---: | ---: | ---: | ---: |
| Five directories, excluding trunc-extractelement.ll | 3,885 | 1 | 404 | 0 | 118.98 s |
| InstCombine/trunc-extractelement.ll alone | 1 | 0 | 0 | 0 | 2.35 s |
| **Combined** | **3,886** | **1** | **404** | **0** | |

The two runs covered 4,291 unique results. We ran the large InstCombine test separately to limit peak memory. All test names and final statuses matched the preceding combined build after its own serial retry. This is a summary of the local runs. The full LLVM regression results on the primary branch are [separate](../check-verify/llvm-lit.json).

## Reproduction

From a checkout built with the experimental changes, run the same directories in a release build with the supported targets enabled. Use the paths for that checkout and build. Hardware, assertion settings and optional tools affect test availability.

```bash
build/bin/llvm-lit -j4 -s -o selected.json --filter-out='InstCombine/trunc-extractelement\.ll$' \
  llvm/test/Transforms/InstCombine llvm/test/Transforms/LoopVectorize \
  llvm/test/Transforms/SandboxVectorizer llvm/test/CodeGen/RISCV/GlobalISel \
  llvm/test/tools/llvm-profgen
build/bin/llvm-lit -j1 -v -o single.json llvm/test/Transforms/InstCombine/trunc-extractelement.ll
```

## Executed comparisons

| Harness | Checks |
| --- | ---: |
| [Full traversal and buffer overlap](../verify/run.sh) | 238,336 |
| [Early exits](../early-verify/run.sh) | 805,571 |
| [First byte and merged bounds](../check-verify/README.md) | 79,620 |
| [Guarded rounded scans](../rounded-verify/README.md) | 65,028 |
| [Scalar mask reference](../mask-verify/README.md) | 1,329,440 |
| **Total** | **2,517,995** |

These counts refer to comparisons against reference outputs. They are separate from the LLVM regression test count.
