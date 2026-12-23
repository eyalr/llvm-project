# X86 profile-guided byte-pair experiment

**Status** — Unbuilt prototype. The build host went offline during backend preparation. Runtime, object size, compile CPU, verifier results and lit results are pending. Numbers for the previous IR experiment do not apply to this implementation.

The base is LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112. The comparison branch is byte-count/pgo-scheduled-loads at 0c1645315be5039d13e1cf2829b0b2cb334c99b1.

## Implementation

The original SQLite machine dump just before X86FixupSetCC contained two MOVZX32rm8 loads, SHL32ri and ADD32rr_DB feeding AND32rr. The table lookup mask came from another block. The index lookup mask came from the same block.

The prototype reuses the existing MOVBE scan in X86FixupSetCC, before register allocation. It uses generated opcodes and the subtarget scheduling model. It recognizes disjoint add, add, OR and XOR with an eight-bit shift of either loaded byte. The little-endian form uses MOVZX32rm16. The big-endian form requires MOVBE and a mask defined outside the block. It emits MOVBE16rm and an explicit zero extension. The shift and combine must both have dead flags. The pattern requires four contiguous instructions with matching addresses and adjacent literal displacements. The widened load uses conservative memory metadata.

The cost model requires strict improvements in both dependent latency and micro-op count. The first two loads are modeled in parallel. It cannot predict the final physical registers, partial-register stalls, alignment padding or scheduling contention. Watch the extra per-instruction checks and the block-frequency analysis cost. Branch behavior is automatic for qualifying profiled x86-64 code.

## Checks

The standalone arithmetic enumeration in arithmetic.js passed all 393216 cases in V8. This covers 65536 pairs, two byte orders and three arithmetic operators. It establishes no compiler or memory-safety guarantees. The MIR file includes positive folds and rejection cases for profiles, target features, local mask production, nonadjacent addresses, volatile loads, extra uses and flag liveness.

## Benchmark procedure

Use a fresh scratch checkout with this directory next to llvm. Supply SQLite 3.50.4 amalgamation as sqlite.c and sqlite3.h here. Build matched Release X86 llc binaries from the three revisions, plus main ld.lld. Put matching Clang, compiler-rt, llvm-profdata, FileCheck, llvm-mca, GNU binutils, Python 3.10+, curl and taskset on PATH. Use a znver4-compatible Linux machine and adjust CPU affinities for available cores. The script downloads speedtest1, LZ4 1.10.0, cJSON 1.7.18 and xxHash 0.8.3.

    bash reproduce /path/to/main/llc /path/to/backend/llc /path/to/ld.lld /path/to/previous/llc

The wrapper checks MIR and verified code generation, measures two SQLite database sizes under all six library orders, runs a mixed suite and speedtest1, then records paired llc CPU with and without pass timers. The per-pass fixup_s field records X86 Fixup SetCC. The untimed repeat leaves this field at zero. Inspect total backend CPU and the X86 Fixup SetCC timing. The final size check fails for any increase in linked .text or file size across 16 layouts. Inspect individual object sizes separately. Runtime factors above one mean faster. Compile ratios above one mean higher CPU. Use fresh measurements before considering this change for upstream.
