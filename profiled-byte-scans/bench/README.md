# Cost of compiling SQLite

[Upstream comparison](../early-bench/pass-cost-vs-upstream.json) · [Previous branch comparison](../early-bench/pass-cost-vs-patched.json)

The timing input is one 6,046,776-byte SQLite module from the baseline O3 pipeline, stopped immediately before loop vectorization. Its SHA-256 is `a1752d6735bf2ba871dd29f645a904456d17fd41d7fc5d09b4548153181cfd85`. Each comparison ran 17 alternating pairs of fresh processes on logical CPU 7 of the AMD EPYC host. LLVM's pass timers isolate vectorization. The process measurements include startup, loading bitcode and running the short pipeline. They exclude Clang frontend and machine code generation.

| Baseline | Baseline process CPU | Candidate process CPU | Baseline peak RSS | Candidate peak RSS | Candidate / baseline CPU ratio, paired median (95% bootstrap interval) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Upstream | 1.752 s | 1.667 s | 194,420 KiB | 194,428 KiB | 0.928 (0.919–1.074) |
| Previous branch | 1.641 s | 1.587 s | 194,252 KiB | 194,092 KiB | 0.921 (0.860–1.029) |

Each row is a separate experiment. Median ratios are computed from pairs. Other tests ran concurrently on this machine. The CPU intervals include parity, so these measurements cannot rule out small differences in either direction. Both paired peak RSS intervals were within 0.3% of parity.

## Reproduce

Use [the workloads guide](../early-bench/README.md) to prepare the SQLite amalgamation bitcode. The benchmark can take the prepared pre-vectorization bitcode via `--prevector-bitcode` or generate it from the frontend bitcode. The following runs both comparisons from the directory containing the benchmarks. Set the library paths to directories containing the respective LLVM shared libraries and adjust the CPU for the measurement host.

```bash
for variant in upstream patched; do
  baseline="$UPSTREAM_LIB"
  if [[ "$variant" == patched ]]; then baseline="$EXISTING_LIB"; fi
  python3 bench/pass_cost.py --opt "$(command -v opt)" \
    --baseline-lib "$baseline" --patched-lib "$EARLY_LIB" \
    --frontend-bitcode "$EARLY_BUILD_DIR/x86-64-v3/sqlite.input.bc" \
    --llvm-revision d79044f545fd3c332dcc5b283621ba84d77ced6e \
    --cpu 7 --pairs 17 --output "pass-cost-vs-$variant.json"
done
```
