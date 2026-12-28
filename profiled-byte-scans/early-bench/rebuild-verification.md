# Verify the measured binaries after an LLVM rebuild

Run the verifier from the original compilation working directory. It uses the prepared benchmark inputs, driver objects, and merged profiles already present in the scratch build. It checks the pinned binaries and merged profiles against the recorded measurements before rebuilding. It writes fresh objects and executables to temporary scratch paths and compares both SHA-256 hashes for each mode. Training is outside this procedure.

```bash
python3 early-bench/verify-rebuild.py \
  --build "$EARLY_BUILD_DIR" --dso "$LATEST_LLVM_DSO_DIR" \
  --sqlite-input "$SQLITE_FRONTEND_BITCODE" \
  --suite all --reference upstream \
  --output-prefix early-bench/rebuild-latest-upstream
```

Select `--reference early` and a separate output prefix after installing the patched version of the updated LLVM shared library. The script verifies which LLVM shared libraries opt, llc, and Clang resolve. By default all three use the selected directory. Use `--codegen-dso` to hold the standalone llc library fixed. Leave the selected libraries in place until the comparison finishes.

The `scan` suite checks the unprofiled build and all seven measured scanner IR-PGO profiles. The `sqlite` suite checks the unchanged SQLite application without a profile and with the measured mixed IR profile. Each mode has its own JSON evidence file with the pinned and rebuilt object and executable hashes. The command exits with status 1 if any comparison differs.
