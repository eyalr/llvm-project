#!/usr/bin/env python3
"""Rebuild benchmark binaries at another LLVM revision and compare each hash."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
VARIANTS = {"upstream": "upstream", "current": "current", "candidate": "candidate-tuned"}
MODES = {
    "scan": ("no-profile", "first-ir", "late-ir", "real-ir", "mixed-ir",
             "real-all-ir", "real-distinct32-ir", "real-twitter-ir"),
    "sqlite": ("no-profile", "mixed-ir"),
}
TIMED_SCANNER_REPORTS = {
    "no-profile": "final-no-profile-results.json",
    "first-ir": "final-first-ir-results.json",
    "late-ir": "final-late-boundaries-results.json",
    "real-ir": "tuned-real-ir-results.json",
    "mixed-ir": "final-mixed-ir-results.json",
    "real-all-ir": "final-real-all-ir-results.json",
    "real-distinct32-ir": "tuned-real-distinct32-ir-results.json",
    "real-twitter-ir": "tuned-real-twitter-ir-results.json",
}


def sha256(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def prefix(target, label, mode, suite):
    suffix = "" if mode == "no-profile" else f"-{mode}"
    return target / f"{label}{suffix}.{suite}"


def build_record(target, label, variant, mode, suite, profile):
    artifact = prefix(target, label, mode, suite)
    metadata = json.loads(Path(str(artifact) + ".build.json").read_text())
    for key, value in (
        ("variant", variant), ("mode", mode), ("suite", suite),
        ("same_merged_profile_sha256", profile),
    ):
        if metadata[key] != value:
            raise ValueError(f"{artifact.name}: unexpected {key}")
    hashes = {"object": sha256(Path(str(artifact) + ".o")), "executable": sha256(artifact)}
    if hashes != metadata["rebuilt"]:
        raise ValueError(f"{artifact.name} differs from recorded build artifact")
    return metadata


def inputs(args, suite):
    target = args.original / args.march
    files = {
        "driver": target / f"{suite}.driver.o",
        "frontend_bitcode": target / "scan.input.bc" if suite == "scan" else args.sqlite_input,
    }
    if suite == "scan":
        files["profiled_source"] = args.original / "src" / "kernels.c"
    profiles = {"no-profile": None}
    for mode in MODES[suite][1:]:
        label = mode if suite == "scan" else f"sqlite-{mode}"
        profiles[mode] = sha256(target / "profiles" / label / "merged.profdata")
    return {key: sha256(path) for key, path in files.items()} | {"profiles": profiles}


def verify_timed_reference(reference, suite):
    reports = {}
    for mode in MODES[suite]:
        name = (TIMED_SCANNER_REPORTS[mode] if suite == "scan"
                else f"tuned-sqlite-{mode}-results.json")
        report = json.loads((ROOT / "check-bench" / name).read_text())
        for variant in VARIANTS:
            executed = report["size_bytes"][variant]
            for kind, measured in reference[variant, mode]["rebuilt"].items():
                if executed[f"{kind}_sha256"] != measured:
                    raise ValueError(f"{suite}/{mode}/{variant} {kind} differs from the timed artifact")
        reports[mode] = name
    return reports


def verify_suite(args, suite):
    before = args.reference_build / args.march
    after = args.build / args.march
    frozen = inputs(args, suite)
    profiles = frozen["profiles"]
    reference = {
        (variant, mode): build_record(before, label, variant, mode, suite, profiles[mode])
        for variant, label in VARIANTS.items()
        for mode in MODES[suite]
    }
    timed_reports = verify_timed_reference(reference, suite)
    results = []
    compilers = {}
    for variant, library in (
        ("upstream", args.upstream_dso), ("current", args.parent_dso), ("candidate", args.tip_dso),
    ):
        cmd = [
            sys.executable, str(ROOT / "check-bench" / "build.py"), "--suite", suite,
            "--original", str(args.original), "--build", str(args.build), "--march", args.march,
            "--variant", variant, "--dso", str(library), "--codegen-dso", str(args.upstream_dso),
            "--sqlite-input", str(args.sqlite_input),
        ]
        subprocess.run(cmd, check=True)
        for mode in MODES[suite]:
            old = reference[variant, mode]
            new = build_record(after, variant, variant, mode, suite, profiles[mode])
            libraries = {
                "reference": old["compiler_libraries"],
                "tip": new["compiler_libraries"],
            }
            if compilers.setdefault(variant, libraries) != libraries:
                raise ValueError(f"compiler library changed across {suite}/{variant} modes")
            comparisons = {}
            for kind, digest in old["rebuilt"].items():
                tip = new["rebuilt"][kind]
                comparisons[kind] = {"reference_sha256": digest, "tip_sha256": tip,
                                     "byte_identical": tip == digest}
            results.append({"variant": variant, "mode": mode, **comparisons})
    if frozen != inputs(args, suite):
        raise ValueError(f"inputs changed during {suite} rebuild")
    if len({libraries["tip"]["llc_sha256"] for libraries in compilers.values()}) != 1:
        raise ValueError("tip builds used different shared llc libraries")
    matched = {kind: sum(r[kind]["byte_identical"] for r in results)
               for kind in ("object", "executable")}
    report = {
        "reference_upstream": args.reference_revision,
        "tip_upstream": args.tip_revision,
        "suite": suite,
        "target": args.march,
        "cpu_affinity": sorted(os.sched_getaffinity(0)),
        "input_sha256": frozen,
        "reference_timing_reports": timed_reports,
        "compiler_libraries": compilers,
        "total_builds": len(results),
        "byte_identical_counts": matched,
        "builds": results,
    }
    output = args.output_dir / f"{suite}-hashes.json"
    output.write_text(json.dumps(report, indent=2) + "\n")
    print(f"{suite}: {matched['object']}/{len(results)} objects and "
          f"{matched['executable']}/{len(results)} executables match", flush=True)
    return all(count == len(results) for count in matched.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("original", "reference-build", "build", "sqlite-input", "upstream-dso",
                   "parent-dso", "tip-dso", "output-dir"):
        parser.add_argument(f"--{option}", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--suite", choices=("scan", "sqlite", "all"), default="all")
    parser.add_argument("--cpu", type=int, required=True)
    parser.add_argument("--reference-revision", default="c0d4a97f")
    parser.add_argument("--tip-revision", default="91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b")
    args = parser.parse_args()
    args.original, args.reference_build, args.build = (
        path.resolve() for path in (args.original, args.reference_build, args.build)
    )
    if any(args.build.is_relative_to(path) or path.is_relative_to(args.build)
           for path in (args.original, args.reference_build)):
        parser.error("new build directory must be independent of both input directories")
    os.sched_setaffinity(0, {args.cpu})
    args.output_dir.mkdir(parents=True, exist_ok=True)
    suites = tuple(MODES) if args.suite == "all" else (args.suite,)
    match = True
    for suite in suites:
        match = verify_suite(args, suite) and match
    return 0 if match else 1


if __name__ == "__main__":
    sys.exit(main())
