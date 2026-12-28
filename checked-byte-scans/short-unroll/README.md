# Scalar fallback unroll probe

Forced two- and four-iteration runtime unrolling on the scalar fallback of
the late-profile Git and JSONB bounded scans. The probe changed only the
scalar latch metadata in post-vectorization IR. The compiler source was
untouched.

Factor two improved 31-byte inputs over the extracted default by 16–22% in
the main run, while reaching 75–84% of upstream throughput. Factor four recovered
more at 31 bytes and added roughly 65% to each symbol. Neither factor provides
a practical fix. The fallback change scarcely helps at or above the
32-byte vector threshold.

| Symbol text | Upstream | Default | Factor 2 | Factor 4 |
| --- | ---: | ---: | ---: | ---: |
| Git bounded | 219 B | 218 B | 289 B | 359 B |
| JSONB bounded | 199 B | 262 B | 348 B | 432 B |

The extracted default and upstream symbols match the sizes of their complete
builds. Disassembly of the exported symbols shows the same 32-byte dispatch
threshold, scalar first-byte check, and AVX2 vector scan in all three candidate
variants. The modified fallback checks consecutive bytes individually in
groups of two or four and retains a scalar remainder. Upstream already uses
factor-eight unrolling for Git and factor-four for JSONB.

## Paired timings

Each cell lists last hit / no hit. A ratio above 1 favors the named variant.
Each case uses seven order-rotated pairs pinned to CPU 3, calibrated to 45 ms of
process CPU time for the extracted default. Every paired result passed both
complete and timed digest checks.

| Kernel | Bytes | Default / upstream | Factor 2 / default | Factor 4 / default | Factor 2 / upstream | Factor 4 / upstream |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Git | 31 | 0.70× / 0.72× | 1.22× / 1.16× | 1.33× / 1.28× | 0.84× / 0.82× | 0.93× / 0.92× |
| Git | 32 | 3.55× / 3.24× | 1.00× / 0.99× | 0.93× / 0.99× | 3.55× / 3.21× | 3.29× / 3.22× |
| Git | 33 | 2.94× / 3.06× | 0.95× / 0.92× | 0.91× / 0.80× | 2.75× / 2.81× | 2.65× / 2.43× |
| Git | 4096 | 11.66× / 11.98× | 1.01× / 1.00× | 1.01× / 1.03× | 12.08× / 11.94× | 11.85× / 12.35× |
| JSONB | 31 | 0.64× / 0.64× | 1.17× / 1.21× | 1.42× / 1.45× | 0.75× / 0.76× | 0.95× / 0.96× |
| JSONB | 32 | 3.88× / 4.91× | 1.00× / 0.98× | 1.00× / 0.95× | 4.04× / 4.73× | 3.98× / 4.58× |
| JSONB | 33 | 4.15× / 4.54× | 1.00× / 1.00× | 1.03× / 1.31× | 4.18× / 4.12× | 4.33× / 5.29× |
| JSONB | 4096 | 18.19× / 19.71× | 0.78× / 0.88× | 0.79× / 0.86× | 14.28× / 18.90× | 15.27× / 18.10× |

The primary run showed a 4096-byte JSONB slowdown against the extracted
default. The cross-check reproduced it against the same extracted binary,
but that binary also ran about 35–36% faster than the complete default.
Relative to the complete default, the variants were around parity on long
JSONB inputs. This makes the long-input result sensitive to extraction or
code layout. The size increase and incomplete 31-byte recovery are enough to
reject blanket fallback unrolling.

## Reproduce

Use the LLVM 24 tools in `PATH` and the prepared late-profile benchmark
inputs. The first invocation builds four isolated variants. The second
reuses those binaries and also times the complete default and upstream
binaries at 31 and 4096 bytes.

```sh
python3 short-unroll/probe.py "$EARLY_BENCH_BUILD" "$CHECK_BENCH_BUILD" \
  "$TIP_BENCH_BUILD" "$TIP_LLVM_LIB" "$TIP_UPSTREAM_LIB" \
  "$PROBE_OUTPUT" short-unroll/results.json
python3 short-unroll/probe.py "$EARLY_BENCH_BUILD" "$CHECK_BENCH_BUILD" \
  "$TIP_BENCH_BUILD" "$TIP_LLVM_LIB" "$TIP_UPSTREAM_LIB" \
  "$PROBE_OUTPUT" short-unroll/cross-check.json --cross-check
```

The JSON files contain the executable and input hashes, checked digests,
symbol sizes, raw CPU timings, and paired bootstrap intervals. The output
directory also contains the disassembly and unroll remarks.
