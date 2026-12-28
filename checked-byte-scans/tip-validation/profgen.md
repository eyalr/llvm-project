# Standalone llvm-profgen at LLVM tip

Rebuilt all six llvm-profgen translation units from the staged upstream
`91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b` overlay and the unchanged sources
from the pinned LLVM tree. The executable linked against the previous
validated shared LLVM library. Its updated
`MissingFrameInferrer::initialize` takes a const reference, as expected
from the revised source.

Ran every command from `llvm/test/tools/llvm-profgen/X86/cs-tailcall-indirect.test`
with the rebuilt executable on CPU 5. The FileCheck test passed with both
the link-time library and the latest shared library. Loader inspection
verified the selected library on both runs. The profile outputs were
byte-identical.

| Artifact | SHA-256 |
|---|---|
| Rebuilt llvm-profgen | `2aebaa6475d634d6c45c3a8870c96ba28f5a4f5a77098e4516b8f6cf77a22f4a` |
| Latest libLLVM | `3b884ccca59137aa0eef918c75c65a6df02062a1a2d7b0301409f07c47ac0c1d` |
| Upstream test fixture | `8f5a204987df88ecf6976409c6a83bcd734304f423eef0198bb190223e8be102` |
| Generated profile | `9f5729c225e4c01c2221f0098ff608b2583edce90e8cdac9998b4d54989a386f` |

FileCheck verified both indirect tail-call targets from the dispatch site
and the direct tail call sampled under both caller contexts.
