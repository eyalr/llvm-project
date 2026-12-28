# Targeted LLVM unit validation at 91ad302a31fe

The tip candidate was built with assertions disabled. Its shared library
SHA-256 was
`3b884ccca59137aa0eef918c75c65a6df02062a1a2d7b0301409f07c47ac0c1d`.

| Unit suite | Passed | Skipped | Failed |
| --- | ---: | ---: | ---: |
| SandboxVectorizerTests | 121 | 0 | 0 |
| RISCVTests | 34 | 0 | 0 |
| LLVMExegesisTests | 140 | 0 | 0 |
| **Total** | **295** | **0** | **0** |

Dependency scans of all 11 SandboxVectorizer test translation units found
that only `LegalityTest.cpp` used the updated legality header. Five tests
from the rebuilt source passed, including the new atomic and volatile
legality case. The existing executable supplied the other 116 cases with
the old legality cases filtered out. Both executables loaded the refreshed
tip library. The new `LegalityResultDump` case is compiled only when
assertions are enabled and was absent from this build.

RISCVTests used four freshly compiled test objects. LLVMExegesisTests
reused its 24 compatible test objects. Both static links included the new
`LegalizerHelper.o`, `RISCVLegalizerInfo.o`, and updated SandboxVectorizer
objects. Linker traces confirmed the definitions of
`llvm::LegalizerHelper::lower`, the `llvm::RISCVLegalizerInfo` constructor,
and `llvm::createRISCVInstructionSelector` came from the replacement
objects in both executables.
