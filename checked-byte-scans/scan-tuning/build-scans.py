#!/usr/bin/env python3
"""Rebuild complete profiled scanners using their original compiler pipeline."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]
PROFILES = ("late-ir", "mixed-ir", "real-ir", "real-distinct32-ir", "real-twitter-ir")


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--early", required=True, type=Path)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--report", required=True, type=Path)
    parser.add_argument("--variant", action="append", required=True)
    parser.add_argument("--profile", action="append", choices=PROFILES)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--cpu", type=int, default=8)
    parser.add_argument("--clang", default=os.environ.get("CLANG", "clang"))
    args = parser.parse_args()
    clang = shutil.which(args.clang)
    if not clang:
        parser.error("could not find Clang")
    variants = {}
    for value in args.variant:
        label, sep, library = value.partition("=")
        if not sep or not label or not library or not label.replace("-", "").isalnum() or label in variants:
            parser.error("use unique --variant LABEL=LIBRARY_DIRECTORY arguments")
        variants[label] = Path(library).resolve()
    os.sched_setaffinity(0, {args.cpu})
    original, build = args.early.resolve(), args.build.resolve()
    if build.is_relative_to(original) or original.is_relative_to(build):
        parser.error("output directory must be independent of the frozen inputs")
    build.mkdir(parents=True, exist_ok=True)
    source = original / "src" / "kernels.c"
    driver = original / args.march / "scan.driver.o"
    verifier = runpy.run_path(str(ROOT / "early-bench" / "verify-rebuild.py"))
    runner = runpy.run_path(str(ROOT / "early-bench" / "run.py"))
    frozen = json.loads((ROOT / "tiny-bench" / "rebuild-hashes.json").read_text())
    report = {"target": args.march, "source_sha256": digest(source), "driver_sha256": digest(driver),
              "compiler_libraries": {}, "profiles": {}}
    environments = {}
    for label, library in variants.items():
        env = verifier["llvm_env"](library)
        environments[label] = env
        report["compiler_libraries"][label] = digest(verifier["verify_library"](clang, library, env))
    flags = ["-O3", "-gline-tables-only", "-DNDEBUG", "-fno-pic", "-fno-pie", f"-march={args.march}"]
    for mode in args.profile or PROFILES:
        profile = original / args.march / "profiles" / mode / "merged.profdata"
        sha = digest(profile)
        if sha != frozen["modes"][mode]["variants"]["upstream"]["profile_sha256"]:
            raise ValueError(f"merged profile differs from the prior {mode} evidence")
        entries = {}
        for label, env in environments.items():
            executable = build / f"{label}-{mode}.scan"
            obj = Path(f"{executable}.o")
            with Path(f"{executable}.remarks.txt").open("w") as remarks:
                subprocess.run([clang, *flags, f"-fprofile-use={profile}",
                                "-Rpass=loop-vectorize", "-Rpass-missed=loop-vectorize",
                                "-c", source, "-o", obj], env=env, cwd=ROOT, stderr=remarks, check=True)
            subprocess.run([clang, "-no-pie", obj, driver, "-o", executable], cwd=ROOT, check=True)
            sizes = runner["sizes"](executable)
            record = {
                "same_merged_profile_sha256": sha,
                "rebuilt": {kind: sizes[f"{kind}_sha256"] for kind in ("object", "executable")},
            }
            Path(f"{executable}.build.json").write_text(json.dumps(record, indent=2) + "\n")
            entries[label] = sizes
        checks = {}
        for label, reference in (("upstream", "upstream"), ("tuned", "current"), ("tiny", "candidate")):
            if label not in entries:
                continue
            sizes = frozen["modes"][mode]["variants"][reference]["sizes"]
            checks[f"{label}_matches_historical"] = {
                field: sizes[field] == entries[label][field] for field in ("object_sha256", "executable_sha256")
            }
        for first, second in (("checked", "tuned"), ("candidate", "tiny"), ("candidate", "tuned")):
            if first in entries and second in entries:
                checks[f"{first}_matches_{second}"] = {
                    field: entries[first][field] == entries[second][field]
                    for field in ("object_sha256", "executable_sha256")
                }
        report["profiles"][mode] = {"profile_sha256": sha, "sizes_bytes": entries, "checks": checks}
        print(mode, {label: all(matches.values()) for label, matches in checks.items()}, flush=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
