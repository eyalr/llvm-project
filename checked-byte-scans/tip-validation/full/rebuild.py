#!/usr/bin/env python3
"""Rebuild the direct Clang full-traversal benchmarks from pinned inputs."""

import argparse
import json
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[2]
BENCH = ROOT / "bench"
REVISION = "8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0"
SQLITE = f"sqlite-{REVISION}"
CJSON = "cJSON-1.7.19"
PHP = "php-7.4.33.c"
ARCHIVES = {
    "sqlite.tar.gz": "65a092606a83af0f76c44b75e84029b7fcda3812b0598066301ec70ee131eebf",
    "cJSON.tar.gz": "7fa616e3046edfa7a28a32d5f9eacfd23f92900fe1f8ccd988c1662f30454562",
}


def compare(reference, tip, sha256):
    old, new = sha256(reference), sha256(tip)
    return {"reference_sha256": old, "tip_sha256": new, "byte_identical": old == new}


def prepare_sources(original, build, sha256):
    source = build / "src"
    amalgamation = build / "sqlite-build"
    source.mkdir(parents=True, exist_ok=True)
    amalgamation.mkdir(parents=True, exist_ok=True)
    for folder, (archive, expected) in zip((SQLITE, CJSON), ARCHIVES.items()):
        tarball = original / archive
        if sha256(tarball) != expected:
            raise ValueError(f"archive hash mismatch: {archive}")
        if not (source / folder).is_dir():
            subprocess.run(["tar", "-xzf", tarball, "-C", source], check=True)
    if not all((amalgamation / name).is_file() for name in ("sqlite3.c", "sqlite3.h")):
        with (build / "configure.log").open("w") as log:
            subprocess.run([source / SQLITE / "configure", "--disable-shared", "--disable-readline"],
                           cwd=amalgamation, stdout=log, stderr=log, check=True)
        with (build / "sqlite-build.log").open("w") as log:
            subprocess.run(["make", "-j1", "sqlite3.c"], cwd=amalgamation,
                           stdout=log, stderr=log, check=True)
    overlay = build / "source-overlay.json"
    roots = [{"type": "directory-remap", "name": str(original / directory),
              "external-contents": str(build / directory)}
             for directory in ("sqlite-build", "src")]
    overlay.write_text(json.dumps({"version": 0, "use-external-names": False, "roots": roots}))
    return overlay


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("original", "build", "upstream-dso", "tip-dso", "output"):
        parser.add_argument(f"--{option}", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--clang", default=os.environ.get("CLANG", "clang"))
    parser.add_argument("--cpu", type=int, required=True)
    args = parser.parse_args()
    original, build = args.original.resolve(), args.build.resolve()
    if build.is_relative_to(original) or original.is_relative_to(build):
        parser.error("build and original artifact directories must be independent")
    clang = shutil.which(args.clang)
    if not clang:
        parser.error("cannot find Clang")
    os.sched_setaffinity(0, {args.cpu})
    verifier = runpy.run_path(str(ROOT / "early-bench" / "verify-rebuild.py"))
    sha256 = verifier["sha256"]
    overlay = prepare_sources(original, build, sha256)
    reference = original / args.march
    target = build / args.march
    target.mkdir(parents=True, exist_ok=True)
    flags = ["-O3", "-gline-tables-only", "-DNDEBUG", "-fno-pic", "-fno-pie",
             f"-march={args.march}"]
    sources = {"sqlite": "sqlite-build/sqlite3.c", "cjson": f"src/{CJSON}/cJSON.c", "php": PHP}
    variants = {
        "baseline": ("clang-main", "tip-main", args.upstream_dso),
        "patched": ("clang-patch", "tip-patched", args.tip_dso),
    }
    published = json.loads((BENCH / "latest-main-rebuild.json").read_text())
    report = {
        "reference_upstream": published["upstream_commit"],
        "tip_upstream": "91ad302a31fe7cf7f7bf65fcb9acc9fc56aaf55b",
        "target": args.march,
        "archive_sha256": ARCHIVES,
        "source_sha256": {
            key: sha256((original if key == "php" else build) / path)
            for key, path in sources.items()
        },
        "compiler_libraries": {},
        "libraries": {},
        "query_executables": {},
    }
    for side, (old, new, dso) in variants.items():
        dso = dso.resolve()
        environment = verifier["llvm_env"](dso)
        report["compiler_libraries"][side] = sha256(verifier["verify_library"](clang, dso, environment))
        libraries = {}
        for library, source in sources.items():
            prefix = target / f"{new}.{library}"
            library_object = Path(f"{prefix}.o")
            usage = Path(f"{prefix}.clang-usage.json")
            with Path(f"{prefix}.remarks.txt").open("w") as remarks:
                subprocess.run(
                    [sys.executable, BENCH / "compile_metrics.py", usage, clang, *flags,
                     "-ivfsoverlay", overlay, "-Rpass=loop-vectorize", "-c", original / source,
                     "-o", library_object],
                    env=environment, cwd=ROOT, stderr=remarks, check=True,
                )
            driver = reference / f"{library}.driver.o"
            subprocess.run([clang, "-no-pie", library_object, driver, "-pthread", "-ldl", "-lm",
                            "-o", prefix], cwd=ROOT, check=True)
            old_prefix = reference / f"{old}.{library}"
            comparisons = {
                "object": compare(Path(f"{old_prefix}.o"), library_object, sha256),
                "executable": compare(old_prefix, prefix, sha256),
            }
            for kind, comparison in comparisons.items():
                if comparison["reference_sha256"] != published["libraries"][library][side][kind]["measured_sha256"]:
                    raise ValueError(f"{library}/{side}/{kind} reference differs from published timing")
            libraries[library] = {**comparisons, "driver_sha256": sha256(driver),
                                   "compilation": json.loads(usage.read_text())}
            print(f"rebuilt {side}/{library}", flush=True)
        report["libraries"][side] = libraries
        queries = {}
        for suffix, driver_name, original_label in (
            ("sqlite-query", "mixed_sql", old),
            ("sqlite-source", "real_sql", "latest-main" if side == "baseline" else "latest-patch"),
        ):
            driver = reference / f"{driver_name}.driver.o"
            executable = target / f"{new}.{suffix}"
            sqlite_object = target / f"{new}.sqlite.o"
            Path(f"{executable}.o").hardlink_to(sqlite_object)
            subprocess.run([clang, "-no-pie", sqlite_object, driver, "-pthread", "-ldl", "-lm",
                            "-o", executable], cwd=ROOT, check=True)
            queries[suffix] = {
                **compare(reference / f"{original_label}.{suffix}", executable, sha256),
                "driver_sha256": sha256(driver),
            }
        report["query_executables"][side] = queries

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
