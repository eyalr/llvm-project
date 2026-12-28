#!/usr/bin/env python3
"""Rebuild measured LLVM artifacts without retraining and record byte identity."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


SCANNER_RESULTS = {
    "no-profile": "no-profile-results.json",
    "first-ir": "pgo-results-first-ir.json",
    "late-ir": "pgo-results-late-ir.json",
    "real-ir": "pgo-results-real-ir.json",
    "mixed-ir": "pgo-results-mixed-ir.json",
    "real-all-ir": "pgo-citm-all-lengths-results.json",
    "real-distinct32-ir": "pgo-citm-distinct32-results.json",
    "real-twitter-ir": "pgo-twitter-results.json",
}

SQLITE_RESULTS = {
    "no-profile": "sqlite-no-profile-results.json",
    "mixed-ir": "sqlite-pgo-results.json",
}


def sha256(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def llvm_env(directory):
    current = os.environ.copy()
    paths = current.get("LD_LIBRARY_PATH")
    current["LD_LIBRARY_PATH"] = f"{directory}:{paths}" if paths else str(directory)
    return current


def verify_library(executable, directory, env):
    links = subprocess.check_output(["ldd", executable], env=env, text=True)
    for line in links.splitlines():
        match = re.search(r"\blibLLVM\.so\S*\s+=>\s+(\S+)\s+\(", line)
        if match:
            library = Path(match[1])
            if library.parent.resolve() == directory:
                return library
    raise RuntimeError(f"{Path(executable).name} did not resolve LLVM from the selected DSO directory")


def run(command, env=None, stderr=None):
    subprocess.run(command, env=env, stderr=stderr, check=True)


def reference_hashes(target, reference, mode, suite, result, march):
    if result["target"] != march or result["suite"] != suite:
        raise ValueError("the reference result does not use the requested target and suite")
    prefix = reference if mode == "no-profile" else f"{reference}-{mode}"
    executable = target / f"{prefix}.{suite}"
    object_file = executable.with_suffix(f".{suite}.o")
    pinned = {"object": sha256(object_file), "executable": sha256(executable)}
    recorded = result["sizes_bytes"][reference]
    for label, digest in pinned.items():
        if recorded[f"{label}_sha256"] != digest:
            raise ValueError(f"the pinned {suite}/{mode} {label} no longer matches the timed artifact")
    if mode != "no-profile":
        profile = result["profile"]
        if profile["training_set"] != mode:
            raise ValueError(f"unexpected training set for {suite}/{mode}")
        directory = f"sqlite-{mode}" if suite == "sqlite" else mode
        profdata = target / "profiles" / directory / "merged.profdata"
        if sha256(profdata) != profile["sha256"]:
            raise ValueError(f"the merged profile for {suite}/{mode} does not match the timed artifact")
    return pinned


def rebuild(args, suite, mode, target, temporary, opt_env, llc_env):
    obj = temporary / f"rebuild.{suite}.o"
    executable = temporary / f"rebuild.{suite}"
    driver = target / f"{suite}.driver.o"
    if mode == "no-profile":
        input_bc = args.sqlite_input if suite == "sqlite" else target / "scan.input.bc"
        optimized = temporary / f"rebuild.{suite}.bc"
        flags = []
        if suite == "sqlite" and args.reference in ("upstream", "existing"):
            flags.append("-enable-early-exit-vectorization")
        with (temporary / "opt.remarks").open("w") as remarks:
            run([args.opt, "-passes=default<O3>", "-pass-remarks=loop-vectorize",
                 *flags, input_bc, "-o", optimized], opt_env, remarks)
        run([args.llc, "-O3", "-filetype=obj", optimized, "-o", obj], llc_env)
    else:
        directory = f"sqlite-{mode}" if suite == "sqlite" else mode
        profile = target / "profiles" / directory / "merged.profdata"
        if suite == "sqlite":
            source = ["-x", "ir", args.sqlite_input]
        else:
            source = ["-Rpass-missed=loop-vectorize", args.build / "src" / "kernels.c"]
        with (temporary / "clang.remarks").open("w") as remarks:
            run([args.clang, "-O3", "-gline-tables-only", "-DNDEBUG", "-fno-pic",
                 "-fno-pie", f"-march={args.march}", f"-fprofile-use={profile}",
                 "-Rpass=loop-vectorize", "-c", *source, "-o", obj], opt_env, remarks)

    libraries = ["-pthread", "-ldl", "-lm"] if suite == "sqlite" or mode == "no-profile" else []
    run([args.clang, "-no-pie", obj, driver, *libraries, "-o", executable])
    return {"object": sha256(obj), "executable": sha256(executable)}


def write_evidence(prefix, suite, mode, evidence):
    output = prefix.with_name(f"{prefix.name}-{suite}-{mode}.json")
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_suffix(".tmp")
    temporary.write_text(json.dumps(evidence, indent=2) + "\n")
    temporary.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path, help="existing early-bench build directory")
    parser.add_argument("--dso", required=True, type=Path, help="LLVM shared-library directory to test")
    parser.add_argument("--codegen-dso", type=Path, help="separate llc library directory, if needed")
    parser.add_argument("--reference", choices=("upstream", "existing", "early"), default="upstream")
    parser.add_argument("--suite", choices=("scan", "sqlite", "all"), default="all")
    parser.add_argument("--sqlite-input", type=Path, help="existing SQLite frontend bitcode")
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--output-prefix", required=True, type=Path)
    parser.add_argument("--clang", default=os.environ.get("CLANG", "clang"))
    parser.add_argument("--opt", default=os.environ.get("OPT", "opt"))
    parser.add_argument("--llc", default=os.environ.get("LLC", "llc"))
    args = parser.parse_args()

    args.build = args.build.resolve()
    args.dso = args.dso.resolve()
    args.codegen_dso = args.codegen_dso.resolve() if args.codegen_dso else args.dso
    target = args.build / args.march
    args.sqlite_input = (args.sqlite_input or target / "sqlite.input.bc").resolve()
    benchmark = Path(__file__).resolve().parent
    suites = {"scan": SCANNER_RESULTS, "sqlite": SQLITE_RESULTS}
    if args.suite != "all":
        suites = {args.suite: suites[args.suite]}
    if not target.is_dir():
        parser.error("prepared target build directory does not exist")
    if "sqlite" in suites and not args.sqlite_input.is_file():
        parser.error("--sqlite-input must name existing SQLite frontend bitcode")

    for name in ("clang", "opt", "llc"):
        executable = shutil.which(getattr(args, name))
        if not executable:
            parser.error(f"cannot find {name}")
        setattr(args, name, executable)

    opt_env = llvm_env(args.dso)
    llc_env = llvm_env(args.codegen_dso)
    optimizer = verify_library(args.opt, args.dso, opt_env)
    clang_library = verify_library(args.clang, args.dso, opt_env)
    code_generator = verify_library(args.llc, args.codegen_dso, llc_env)
    if optimizer.resolve() != clang_library.resolve():
        raise RuntimeError("opt and Clang did not resolve the same LLVM library")
    dso_hashes = {
        "optimizer_and_clang_sha256": sha256(optimizer),
        "llc_sha256": sha256(code_generator),
    }

    all_identical = True
    for suite, modes in suites.items():
        for mode, filename in modes.items():
            result = json.loads((benchmark / filename).read_text())
            pinned = reference_hashes(target, args.reference, mode, suite, result, args.march)
            with tempfile.TemporaryDirectory(prefix="rebuild-", dir=args.build) as scratch:
                rebuilt = rebuild(args, suite, mode, target, Path(scratch), opt_env, llc_env)

            comparisons = {
                kind: {
                    "pinned_sha256": pinned[kind],
                    "rebuilt_sha256": rebuilt[kind],
                    "identical": pinned[kind] == rebuilt[kind],
                }
                for kind in pinned
            }
            identical = all(artifact["identical"] for artifact in comparisons.values())
            all_identical = all_identical and identical
            evidence = {
                "suite": suite, "mode": mode, "target": args.march,
                "reference": args.reference, "reference_measurement": filename,
                "compiler_libraries": dso_hashes,
                "same_merged_profile_sha256": result.get("profile", {}).get("sha256"),
                "comparisons": comparisons,
            }
            write_evidence(args.output_prefix, suite, mode, evidence)
            mark = "identical" if identical else "different"
            print(f"{suite}/{mode}: {mark}", flush=True)
    if sha256(optimizer) != dso_hashes["optimizer_and_clang_sha256"] or (
        sha256(code_generator) != dso_hashes["llc_sha256"]
    ):
        raise RuntimeError("a selected LLVM library changed during the rebuild")
    return 0 if all_identical else 1


if __name__ == "__main__":
    sys.exit(main())
