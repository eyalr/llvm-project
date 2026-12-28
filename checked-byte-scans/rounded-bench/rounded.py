#!/usr/bin/env python3
"""Stage short scanner inputs and use the existing full-module benchmark."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
CHECK = ROOT / "check-bench"
EARLY = ROOT / "early-bench"
LENGTHS = (1, 2, 3, 4, 7, 15, 31, 32, 33, 4096)
NEW_LENGTHS = {2, 3, 4}
VARIANTS = ("upstream", "current", "candidate")


def cases(mode="late-ir"):
    if mode == "mixed-ir":
        return [(f"{kernel}-{scope}", corpus)
                for kernel, corpus in (
                    ("git", "git-apply-test"), ("json", "json-citm-test"),
                    ("json", "json-citm-all-test"), ("json", "json-citm-all-test-atleast32"),
                    ("json", "json-twitter-test"),
                ) for scope in ("bounded", "local")]
    return [
        (f"{kernel}-bounded", f"{kernel}-{'long' if length == 4096 else f'n{length}'}-{hit}")
        for kernel in ("git", "json")
        for length in LENGTHS
        for hit in (("first", "none") if length == 1 else ("first", "last", "none"))
    ]


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def prepare(args):
    source = args.check.resolve()
    build = args.build.resolve()
    manifest = json.loads((source / "corpora.json").read_text())
    original = runpy.run_path(str(EARLY / "prepare.py"))
    corpora = {}
    build.mkdir(parents=True, exist_ok=True)
    for name in sorted({name for mode in ("late-ir", "mixed-ir") for _, name in cases(mode)}):
        if name in manifest:
            target = source / f"{name}.records"
            staged = build / target.name
            if not staged.is_symlink() or staged.resolve() != target.resolve():
                if not target.is_file():
                    raise ValueError(f"missing prior corpus: {name}")
                staged.symlink_to(target)
            corpora[name] = manifest[name]
            continue
        kernel, size, hit = name.split("-")
        length = int(size[1:])
        if length not in NEW_LENGTHS:
            raise ValueError(f"missing expected prior corpus: {name}")
        if kernel == "git":
            pattern, marker, oracle = b" \t\n\r", b"x", original["blank"]
        else:
            pattern, marker, oracle = b"SQLite's ordinary JSONB text. ", b'"', original["invalid_jsonb_text"]
        samples = []
        for start in range(32):
            text = (pattern * (length + 32))[start:start + length]
            if hit != "none":
                index = 0 if hit == "first" else length - 1
                text = text[:index] + marker + text[index + 1:]
            samples.append(text)
        expected = [oracle(sample) for sample in samples]
        original["records"](build, name, samples, expected,
                            f"{length}-byte boundary input with {hit} hit", corpora)
    for name, metadata in corpora.items():
        metadata["sha256"] = digest(build / f"{name}.records")
    (build / "corpora.json").write_text(json.dumps(corpora, indent=2) + "\n")
    print(f"staged {len(corpora)} input cases", flush=True)


def scanner_prefix(target, variant, mode):
    suffix = "" if mode == "no-profile" else f"-{mode}"
    return target / f"{variant}{suffix}.scan"


def binary_info(prefix, suite):
    info = suite["sizes"](prefix)
    record = json.loads(Path(f"{prefix}.build.json").read_text())
    if record["rebuilt"] != {"object": info["object_sha256"], "executable": info["executable_sha256"]}:
        raise ValueError(f"unexpected artifact hash: {prefix.name}")
    return {"sizes": info, "compiler": record["compiler_libraries"],
            "profile_sha256": record["same_merged_profile_sha256"]}


def rebuild(args):
    modes = runpy.run_path(str(EARLY / "verify-rebuild.py"))["SCANNER_RESULTS"]
    early = runpy.run_path(str(EARLY / "run.py"))
    target, reference = (directory / args.march for directory in (args.build, args.tip_build))
    for variant, dso in zip(VARIANTS, (args.upstream_dso, args.tip_dso, args.round_dso)):
        subprocess.run([
            sys.executable, CHECK / "build.py", "--suite", "scan", "--fresh",
            "--original", args.original, "--build", args.build, "--march", args.march,
            "--variant", variant, "--dso", dso, "--codegen-dso", args.upstream_dso,
        ], check=True)
    original_target = args.original / args.march
    report = {
        "target": args.march,
        "inputs": {
            "source_sha256": digest(args.original / "src" / "kernels.c"),
            "frontend_bitcode_sha256": digest(original_target / "scan.input.bc"),
            "driver_sha256": digest(original_target / "scan.driver.o"),
        },
        "modes": {},
    }
    for mode in modes:
        entries = {
            variant: binary_info(scanner_prefix(target, variant, mode), early)
            for variant in VARIANTS
        }
        for variant, old_label in (("upstream", "upstream"), ("current", "candidate")):
            old = binary_info(scanner_prefix(reference, old_label, mode), early)
            new = entries[variant]
            if new != old:
                raise ValueError(f"rebuild differs from existing tip reference: {variant}/{mode}")
        if len({entry["profile_sha256"] for entry in entries.values()}) != 1:
            raise ValueError(f"merged profile differs among {mode} builds")
        match = {
            key: entries["current"]["sizes"][key] == entries["candidate"]["sizes"][key]
            for key in ("object_sha256", "executable_sha256")
        }
        report["modes"][mode] = {"variants": entries, "candidate_matches_tip": match}
        print(f"{mode}: {'candidate byte-identical' if all(match.values()) else 'candidate changed'}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")


def rebuild_sqlite(args):
    early = runpy.run_path(str(EARLY / "run.py"))
    subprocess.run([
        sys.executable, CHECK / "build.py", "--suite", "sqlite", "--fresh",
        "--original", args.original, "--build", args.build, "--march", args.march,
        "--variant", "candidate", "--dso", args.round_dso,
        "--codegen-dso", args.upstream_dso, "--sqlite-input", args.sqlite_input,
    ], check=True)
    report = {"target": args.march, "frontend_bitcode_sha256": digest(args.sqlite_input), "modes": {}}
    for mode in ("no-profile", "mixed-ir"):
        suffix = "" if mode == "no-profile" else f"-{mode}"
        filename = f"candidate{suffix}.sqlite"
        old, new = (
            binary_info(directory / args.march / filename, early)
            for directory in (args.tip_build, args.build)
        )
        if new["profile_sha256"] != old["profile_sha256"]:
            raise ValueError(f"merged profile differs for sqlite/{mode}")
        match = {key: old["sizes"][key] == new["sizes"][key]
                 for key in ("object_sha256", "executable_sha256")}
        report["modes"][mode] = {"tip": old, "rounded": new, "candidate_matches_tip": match}
        print(f"sqlite/{mode}: {'candidate byte-identical' if all(match.values()) else 'candidate changed'}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")


def benchmark(args):
    sys.path.insert(0, str(CHECK))
    sys.dont_write_bytecode = True
    harness = runpy.run_path(str(CHECK / "run.py"))
    main = harness["main"]
    # Supply the new case list to the existing runner without duplicating timing logic.
    main.__globals__["scan_cases"] = lambda mode, pilot: cases(mode)
    sys.argv = [
        str(CHECK / "run.py"), "--build", str(args.build), "--march", args.march,
        "--mode", args.mode, "--cpu", str(args.cpu), "--pairs", str(args.pairs),
        "--target-ms", str(args.target_ms), "--calibrate-each", "--output", str(args.output),
    ]
    for case in args.only or ():
        sys.argv.extend(("--only", case))
    main()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subcommands = parser.add_subparsers(dest="phase", required=True)
    stage = subcommands.add_parser("prepare")
    stage.add_argument("--check", required=True, type=Path)
    build = subcommands.add_parser("rebuild")
    for option in ("original", "tip-build", "upstream-dso", "tip-dso", "round-dso", "output"):
        build.add_argument(f"--{option}", required=True, type=Path)
    build.add_argument("--cpu", type=int, default=8)
    sqlite = subcommands.add_parser("rebuild-sqlite")
    for option in ("original", "tip-build", "upstream-dso", "round-dso", "sqlite-input", "output"):
        sqlite.add_argument(f"--{option}", required=True, type=Path)
    sqlite.add_argument("--cpu", type=int, default=7)
    run = subcommands.add_parser("run")
    run.add_argument("--mode", choices=("late-ir", "mixed-ir"), default="late-ir")
    run.add_argument("--output", required=True, type=Path)
    run.add_argument("--cpu", type=int, default=8)
    run.add_argument("--pairs", type=int, default=7)
    run.add_argument("--target-ms", type=int, default=60)
    run.add_argument("--only", action="append")
    for command in (stage, build, sqlite, run):
        command.add_argument("--build", required=True, type=Path)
        command.add_argument("--march", default="x86-64-v3")
    args = parser.parse_args()
    if args.phase == "prepare":
        prepare(args)
    elif args.phase == "rebuild":
        os.sched_setaffinity(0, {args.cpu})
        rebuild(args)
    elif args.phase == "rebuild-sqlite":
        os.sched_setaffinity(0, {args.cpu})
        rebuild_sqlite(args)
    else:
        benchmark(args)


if __name__ == "__main__":
    main()
