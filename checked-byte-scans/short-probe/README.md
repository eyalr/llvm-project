# 128-bit SIMD width probe

The late-trained bounded Git whitespace and SQLite JSONB scans were rebuilt
with LLVM main and the tuned first-byte precheck at
`91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b`. The 128-bit build uses the same
tuned compiler and adds `-mprefer-vector-width=128`. All use the same
x86-64-v3 target, merged profile, source, and driver. The main and default
tuned objects and executables match the existing benchmark artifacts
byte-for-byte.

LLVM's remarks and disassembly confirm VF16 and XMM loads in the 128-bit
build, compared with VF32 and YMM loads in the default tuned build.
The dispatch threshold drops from 32 to 16. Inputs under 16 still take
the scalar path. The narrower build also omits `vzeroupper` in these functions.

| Symbol text size | Main | Tuned 256-bit | Tuned 128-bit |
|---|---:|---:|---:|
| Git bounded | 219 B | 218 B | 218 B |
| JSONB bounded | 199 B | 262 B | 246 B |

## Timing

Each cell gives paired median CPU speedup for **late hit / no hit**. Values
above 1 favor the named variant. The [raw results](results.json) include every
round, checksums, and 95% bootstrap intervals.

| Scan | Bytes | 256-bit vs main | 128-bit vs main | 128-bit vs 256-bit |
|---|---:|---:|---:|---:|
| Git | 15 | 0.73× / 0.80× | 0.62× / 0.59× | 0.84× / 0.74× |
| Git | 16 | 0.56× / 0.58× | 2.08× / 1.94× | 3.72× / 3.06× |
| Git | 31 | 0.68× / 0.71× | 0.77× / 0.78× | 1.14× / 1.10× |
| Git | 32 | 3.47× / 3.43× | 2.73× / 2.90× | 0.79× / 0.86× |
| Git | 33 | 2.99× / 3.11× | 2.67× / 2.66× | 0.91× / 0.85× |
| Git | 4096 | 11.74× / 12.59× | 4.43× / 6.01× | 0.37× / 0.48× |
| JSONB | 15 | 0.73× / 0.72× | 0.77× / 0.77× | 1.04× / 1.05× |
| JSONB | 16 | 0.55× / 0.59× | 2.57× / 2.91× | 3.86× / 4.90× |
| JSONB | 31 | 0.65× / 0.61× | 1.18× / 1.12× | 1.83× / 1.84× |
| JSONB | 32 | 3.77× / 4.72× | 3.52× / 4.08× | 0.93× / 0.86× |
| JSONB | 33 | 4.21× / 4.06× | 3.65× / 3.27× | 0.87× / 0.81× |
| JSONB | 4096 | 15.33× / 17.76× | 8.62× / 8.96× | 0.50× / 0.52× |

The 16-byte path benefits both scans. At 31 bytes, VF16 brings JSONB ahead
of main and leaves Git about 22% behind. At 32 and 33 bytes, VF16 loses
throughput against VF32 across both scans. On 4096-byte inputs, VF16 runs
at 37–52% of the throughput of VF32, although both beat main.

These results do not support replacing VF32 with VF16 for the whole function.
The 16-byte win is evidence for testing a separate short-vector path, whose
dispatch, read bounds, and text-size costs would need separate validation.
This probe changes the Clang width preference for the whole translation unit,
so the timing includes code layout and lowering changes as well as lane count.

## Reproduce

Use the prepared early and check benchmark directories and the refreshed LLVM
main and tuned shared libraries with the LLVM 24 tools on the path.

```sh
taskset -c 5 bash short-probe/build.sh \
  "$EARLY_BENCH_BUILD" "$MAIN_LLVM_LIB" "$TUNED_LLVM_LIB" "$SHORT_PROBE_BUILD"
taskset -c 5 python3 short-probe/run.py \
  "$CHECK_BENCH_BUILD" "$SHORT_PROBE_BUILD" short-probe/results.json
```

The build leaves both bounded functions' disassembly and the loop vectorizer
remarks in the scratch directory. Timing uses CPU 5 with nine rotated rounds
per case, separately calibrated to about 80 ms of process CPU time for each
executable. Using the original driver, every round checks both the full result
digest and the timed digest. The 16-byte records use the same generator and
result oracles as the prepared 15, 31, 32 and 33-byte records. The 4096-byte
inputs come from the existing prepared long records.
