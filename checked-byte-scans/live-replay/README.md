# Replaying the Git classifier through opt and llc

Clang 24 first emits frontend IR with `-O3 -Xclang -disable-llvm-passes -S -emit-llvm`. Each build of opt runs `default<O3>`. Its matching llc emits a relocatable object with `-O3 -relocation-model=pic`, as in the timed Clang builds. The script checks which libLLVM both tools loaded. It records the sizes and SHA-256 digests of the symbol bytes before relocation. The comparison covers these kernel bodies. Addresses, relocations and unrelated application code may differ.

Use the inputs from [eight-bench](../eight-bench/README.md). For a compiler with the two new commits, run the following command from the directory containing this folder.

```sh
python3 live-replay/run.py \
  --tools "$LLVM_BIN" --bin "$BUILD/bin" \
  --inputs "$BENCH_INPUTS" --git-src "$GIT_SOURCE" --git-archive "$GIT_ARCHIVE" \
  --variant "tiny=$BUILD/lib" --require-match \
  --reference short-counts/tiny/forward/results.json \
  --replay-reference short-counts/tiny/replay/results.json \
  --output replay-tiny
```

For the six earlier builds use their respective variant names and the two paths without `tiny/`. The benchmark reference covers count and blame. The replay reference compares all six functions. Use `--clang-control` with matching Clang and library builds to check direct compilation.
