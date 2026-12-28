#!/usr/bin/env python3
"""Rebuild selected variants from the original benchmark inputs and profiles."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
from common import EARLY, previous


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", required=True, type=Path)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--dso", required=True, type=Path)
    parser.add_argument("--codegen-dso", type=Path)
    parser.add_argument("--sqlite-input", type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--suite", choices=("scan", "sqlite", "all"), default="scan")
    parser.add_argument("--variant", choices=("upstream", "current", "candidate"), default="candidate")
    parser.add_argument("--candidate-label", help="keep a separate candidate build for a pilot")
    parser.add_argument("--fresh", action="store_true", help="accept local inputs and profiles without published hashes")
    parser.add_argument("--mode", action="append", help="build only the named mode")
    for tool in ("clang", "opt", "llc"):
        parser.add_argument(f"--{tool}", default=os.environ.get(tool.upper(), tool))
    args = parser.parse_args()
    if args.candidate_label and (args.variant != "candidate" or
                                 not re.fullmatch(r"[A-Za-z0-9_-]+", args.candidate_label)):
        parser.error("--candidate-label requires candidate and a simple filename component")

    verifier = previous("verify-rebuild.py")
    original, build = args.original.resolve(), args.build.resolve()
    if build.is_relative_to(original):
        parser.error("candidate build must be outside the original benchmark build")
    target = original / args.march
    output = build / args.march
    output.mkdir(parents=True, exist_ok=True)

    suites = {"scan": verifier.SCANNER_RESULTS, "sqlite": verifier.SQLITE_RESULTS}
    if args.suite != "all":
        suites = {args.suite: suites[args.suite]}
    if args.mode:
        selected = set(args.mode)
        if selected - {mode for modes in suites.values() for mode in modes}:
            parser.error("unknown mode for the selected suite")
        suites = {
            suite: {mode: name for mode, name in modes.items() if mode in selected}
            for suite, modes in suites.items()
        }
    if suites.get("sqlite") and not args.sqlite_input:
        parser.error("--sqlite-input must point to the unchanged SQLite frontend bitcode")
    if args.sqlite_input:
        args.sqlite_input = args.sqlite_input.resolve()

    for command in ("clang", "opt", "llc"):
        executable = shutil.which(getattr(args, command))
        if not executable:
            parser.error(f"cannot find {command}")
        setattr(args, command, executable)
    args.dso = args.dso.resolve()
    args.codegen_dso = args.codegen_dso.resolve() if args.codegen_dso else args.dso
    opt_env = verifier.llvm_env(args.dso)
    llc_env = verifier.llvm_env(args.codegen_dso)
    optimizer = verifier.verify_library(args.opt, args.dso, opt_env)
    frontend = verifier.verify_library(args.clang, args.dso, opt_env)
    codegen = verifier.verify_library(args.llc, args.codegen_dso, llc_env)
    if optimizer.resolve() != frontend.resolve():
        raise RuntimeError("opt and Clang resolved different candidate libraries")
    libraries = {
        "opt_and_clang_sha256": verifier.sha256(optimizer),
        "llc_sha256": verifier.sha256(codegen),
    }

    # The reused rebuild helper expects the input tree as its build argument.
    args.build = original
    args.reference = "upstream" if args.variant == "upstream" and not args.fresh else "early"
    for suite, modes in suites.items():
        for mode, filename in modes.items():
            profile = None
            if mode != "no-profile":
                directory = f"sqlite-{mode}" if suite == "sqlite" else mode
                profile = verifier.sha256(target / "profiles" / directory / "merged.profdata")
            pinned = None
            if not args.fresh:
                result = json.loads((EARLY / filename).read_text())
                pinned = verifier.reference_hashes(target, args.reference, mode, suite, result, args.march)
            name = args.variant
            if args.candidate_label:
                name += f"-{args.candidate_label}"
            stem = name if mode == "no-profile" else f"{name}-{mode}"
            prefix = output / f"{stem}.{suite}"
            with tempfile.TemporaryDirectory(prefix="compile-", dir=build) as scratch:
                temporary = Path(scratch)
                hashes = verifier.rebuild(args, suite, mode, target, temporary, opt_env, llc_env)
                os.replace(temporary / f"rebuild.{suite}.o", Path(str(prefix) + ".o"))
                os.replace(temporary / f"rebuild.{suite}", prefix)
                remarks = temporary / ("opt.remarks" if mode == "no-profile" else "clang.remarks")
                shutil.copyfile(remarks, Path(str(prefix) + ".remarks.txt"))

            metadata = {
                "variant": args.variant, "rebuilt": hashes, "compiler_libraries": libraries,
                "suite": suite, "mode": mode, "same_merged_profile_sha256": profile,
                "fresh": args.fresh,
            }
            if args.variant != "candidate" and pinned is not None:
                metadata["pinned"] = pinned
                metadata["matches_pinned"] = {kind: sha == pinned[kind] for kind, sha in hashes.items()}
            Path(str(prefix) + ".build.json").write_text(json.dumps(metadata, indent=2) + "\n")
            detail = "" if "matches_pinned" not in metadata else (
                ", both pinned hashes match" if all(metadata["matches_pinned"].values())
                else ", differs from pinned"
            )
            print(f"built {args.variant}/{suite}/{mode}{detail}", flush=True)


if __name__ == "__main__":
    main()
