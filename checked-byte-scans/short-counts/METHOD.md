# Reproducing the short count comparison

The workload uses Git v2.48.0's classification table and a 64-bit alphanumeric count. The count benchmark isolates the loop. The application control times queries in live SQLite processes.

## Builds

The code is on [simd/eight-lane-byte-counts](https://github.com/eyalr/llvm-project/tree/simd/eight-lane-byte-counts). Start each build from a clean revision of upstream LLVM. Fetch the corresponding fork branches. Apply the [five original picks](../README.md#reproduce-from-a-clean-checkout) for checked and the following additions in order. Adaptive branches independently from checked.

| Label | Source | Count bytes | Standalone executable .text bytes | Peak RSS in KiB |
| --- | --- | ---: | ---: | ---: |
| main | Upstream | 674 | 8,736 | 1,148 |
| checked | Five picks through 106ef78ff48e | 674 | 8,736 | 1,152 |
| packing | Checked plus 5abe9df9217b | 674 | 7,136 | 1,152 |
| adaptive | Checked plus 0123ec831ed1 | 674 | 8,736 | 1,152 |
| tail | Packing plus 3d2c0a795c40, previous fork tip | 578 | 7,040 | 1,152 |
| final | Tail plus e2002d656bd6, vector changes | 335 | 6,784 | 1,152 |
| tiny | Final plus dedf4e7221fc, guarded short path | 418 | 6,880 | 1,152 |
| unroll | Tiny plus 199dd2432f08, bounded remainder | 453 | 6,912 | 1,148 |

The [size and RSS run](verified/rss/results.json) used individual executables. The largest peak across the three separately started corpus runs was 1,152 KiB for every compiler. Differences of a page in these small processes should be treated as measurement noise. Executables with the same count function can contain different code elsewhere.

The timed Clang 24 builds used Linux x86-64, target `-march=x86-64-v3`, [LLVM 6f8de4a6](https://github.com/llvm/llvm-project/commit/6f8de4a69dbc75c76f69384da0681fe3c5728f63) and the corresponding shared libraries. Modified compiler objects were compiled with `-O1 -DNDEBUG` and linked with unchanged packaged archives. The benchmark compiles kernels at `-O3`. The host was a shared AMD EPYC 9V74 with concurrent LLVM builds and tests.

The [kernel replay](../live-replay/README.md) uses a common Clang frontend with fresh x86 builds of opt and llc. The first comparison uses [dcc257d2](https://github.com/llvm/llvm-project/commit/dcc257d2157cb25a250fac8d09c92edec23b7e9a) under `fresh`. The subsequent one uses [9484ed35](https://github.com/llvm/llvm-project/commit/9484ed35458713a7e4a6b5ac9fe22df08ecaa764) under `latest`. Hashes cover function bytes before relocation. Replay checks code generation. These timings do not cover fully rebuilt Clang or SQLite at every revision.

The 32-round timings used a development build with the bound and an unroll hint. Review removed the forced hint to respect disabled unrolling and added checks for distinct branch successors. Compare the kernel digests of the [committed compiler](verified/replay/results.json), [suite build](verified/suite-replay/results.json) and [timed build](bounded/replay/results.json). The timed and committed builds emit the same 453 bytes for the count. The separate confirmation under `verified/check` uses the committed version directly.

## Measurements

Use the inputs and tools from [eight-bench](../eight-bench/README.md) and [eight-lines](../eight-lines/README.md). Keep the variant order below and reverse only the link order for the repeat. Each series records its workloads, oracle checks and function hashes.

```bash
common=(--tools "$LLVM_BIN" --inputs "$BENCH_INPUTS"
        --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE")
variants=(--variant "main=$MAIN_LIB" --variant "checked=$CHECKED_LIB"
          --variant "packing=$PACKING_LIB" --variant "adaptive=$ADAPTIVE_LIB"
          --variant "tail=$TAIL_LIB" --variant "final=$VECTOR_LIB"
          --variant "tiny=$TINY_LIB" --variant "unroll=$UNROLL_LIB")
for order in forward reverse; do
  link=()
  if [ "$order" = reverse ]; then link=(--reverse-link); fi
  python3 eight-bench/run.py "${common[@]}" "${variants[@]}" \
    --cpu 8 --count-only --trials 32 --period-ms 34 --short-calls 2000000 \
    "${link[@]}" --output "repeat/$order"
  python3 eight-lines/run.py "${common[@]}" "${variants[@]}" \
    --cpu 8 --trials 32 --period-ms 35 "${link[@]}" \
    --output "repeat/lines-$order"
done
python3 eight-bench/run.py "${common[@]}" "${variants[@]}" \
  --cpu 4 --count-only --trials 0 --rss-by-corpus --output repeat/rss
```

Short repeated calls use the Git patch prefix at each length. Natural lines retain their original bytes, order and offsets, including the line ending. There are 23,440 lines across three files, of which 4,533 are 1–15 bytes long. Timing uses process CPU, excluding file reads and setup. Speedup divides reference time by candidate time. Intervals describe individual medians without multiple-comparison correction. A/A controls, repeated trials and alternate link orders help interpret small differences.

The [fixed-address runner](../short-layout/README.md) uses matching driver addresses, the same input and four entry addresses spaced 16 bytes apart.

```bash
grid=(--variant "main=$MAIN_LIB" --variant "packing=$PACKING_LIB"
      --variant "tail=$TAIL_LIB" --variant "tiny=$TINY_LIB"
      --variant "unroll=$UNROLL_LIB" --cpu 6 --match entry)
pairs=(--compare main:unroll --compare tail:unroll --compare tiny:unroll)
python3 short-layout/run.py "${common[@]}" "${grid[@]}" \
  --trials 48 --calls 210000 --length {1..17} 23 31 32 \
  --compare main:main "${pairs[@]}" --output repeat/layout
python3 short-layout/run.py "${common[@]}" "${grid[@]}" \
  --trials 96 --calls 310000 --length 4 7 8 9 11 15 \
  --compare tail:tail "${pairs[@]}" --output repeat/hot
python3 short-layout/run.py "${common[@]}" "${grid[@]}" \
  --trials 128 --calls 350000 --length 5 6 7 11 \
  --compare main:main "${pairs[@]}" --output repeat/check
```

## Application controls

Build SQLite 3.50.4 and cJSON 1.7.19 from the [pinned inputs](application-inputs.sha256). With each variant library first on the search path, compile sqlite3.c, shell.c and cJSON.c separately with `clang -std=gnu11 -O3 -march=x86-64-v3 -ffile-prefix-map="$PWD"=. -c`. Link the shell and SQLite objects with `clang -O3 shell.o sqlite3.o -ldl -lpthread -lm`. The [application control](../sqlite-control/README.md) uses the main, tail and vector-only executables. The subsequent tiny and bounded builds have the same SQLite executable digest as tail and the same cJSON object digest as main. See the [build hashes](application-builds.sha256). The inherited 656-byte difference in SQLite text involves upperFunc and lowerFunc. The new count commits introduced no additional changes to that executable.
