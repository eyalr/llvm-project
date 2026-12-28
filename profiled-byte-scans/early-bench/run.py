#!/usr/bin/env python3
"""Compare three LLVM variants on the same early-exit scanner workloads."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import statistics
import subprocess
import sys


PROFILES = tuple(f"{length}-{hit}" for length in ("short", "long") for hit in ("first", "last", "none"))
LONG = tuple(p for p in PROFILES if p.startswith("long"))
VARIANTS = ("upstream", "existing", "early")


def scanner_cases():
    cases = [
        (f"git-{scope}", corpus)
        for corpus in ("git-apply-lines", "git-patches")
        for scope in ("bounded", "generic", "local")
    ]
    cases.extend((f"json-{scope}", "json-citm") for scope in ("bounded", "generic", "local"))
    for scanner in ("git", "json"):
        for scope, profiles in (
            ("bounded", PROFILES), ("local", PROFILES), ("fixed", LONG), ("generic", LONG),
        ):
            cases.extend((f"{scanner}-{scope}", f"{scanner}-{profile}") for profile in profiles)
    cases.extend((f"tar-{scope}", "tar-blocks") for scope in ("bounded", "generic"))
    return cases


def capture(*command):
    return subprocess.check_output(command, text=True).strip()


def measure(binary, operation, records, iterations):
    cpu, rss, digest, timed = capture(binary, operation, records, str(iterations)).split("\t")
    return {
        "process_cpu_ns": int(cpu), "peak_rss_kib": int(rss),
        "digest": digest, "timed_digest": timed,
    }


def calibrate(binary, operation, records, target_ns):
    iterations = 64
    while True:
        elapsed = measure(binary, operation, records, iterations)["process_cpu_ns"]
        if elapsed > target_ns / 4 or iterations >= 1 << 25:
            return min(max(round(iterations * target_ns / elapsed), 1), 1 << 26)
        iterations *= 4


def paired_stats(pairs, before, after):
    ratios = [p[before]["process_cpu_ns"] / p[after]["process_cpu_ns"] for p in pairs]
    rng = random.Random(127)
    replicates = sorted(
        statistics.median(rng.choices(ratios, k=len(ratios))) for _ in range(10000)
    )
    return {
        "cpu_speedup": statistics.median(ratios),
        "bootstrap_95pct": [replicates[250], replicates[9749]],
    }


def sections(path):
    result = {}
    for line in capture("size", "-A", path).splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[0].startswith("."):
            result[fields[0]] = int(fields[1])
    return result


def sizes(binary):
    obj = Path(str(binary) + ".o")
    elf = sections(binary)
    object_sections = sections(obj)
    symbols = {}
    for line in capture("nm", "-S", "--radix=d", obj).splitlines():
        columns = line.split()
        if len(columns) == 4 and columns[3].startswith(
            ("git_blank_", "jsonb_text_", "tar_null_", "ws_blank_line")
        ):
            symbols[columns[3]] = int(columns[1])
    return {
        "elf_file": binary.stat().st_size, "elf_text": elf[".text"],
        "elf_rodata": elf.get(".rodata", 0),
        "object_text": sum(v for k, v in object_sections.items() if k.startswith(".text")),
        "object_rodata": sum(v for k, v in object_sections.items() if k.startswith(".rodata")),
        "function_sizes": symbols,
        "object_sha256": hashlib.sha256(obj.read_bytes()).hexdigest(),
        "executable_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
    }


def cpu_model():
    for line in Path("/proc/cpuinfo").read_text().splitlines():
        key, _, value = line.partition(":")
        if key.strip() == "model name":
            return value.strip()
    return platform.machine()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--suite", choices=("scan", "sqlite"), default="scan")
    parser.add_argument("--cpu", required=True, type=int)
    parser.add_argument("--pairs", default=9, type=int)
    parser.add_argument("--target-ms", default=90, type=int)
    parser.add_argument("--only", action="append", help="include one operation:corpus")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--candidate", default="early", help="filename prefix for the third variant")
    profiles = ("first", "late", "real", "real-all", "real-distinct32", "real-twitter", "mixed")
    parser.add_argument("--profile", choices=(*profiles, *(f"{p}-ir" for p in profiles)))
    args = parser.parse_args()
    if args.pairs <= 0 or args.target_ms <= 0:
        parser.error("--pairs and --target-ms must be positive")
    os.sched_setaffinity(0, {args.cpu})

    build = args.build.resolve()
    filenames = {"upstream": "upstream", "existing": "existing", "early": args.candidate}
    if args.profile:
        if args.suite == "sqlite" and args.profile != "mixed-ir":
            parser.error("the complete SQLite suite supports only the mixed-ir profile")
        filenames = {name: f"{prefix}-{args.profile}" for name, prefix in filenames.items()}
    binaries = {name: build / args.march / f"{filenames[name]}.{args.suite}" for name in VARIANTS}
    cases = scanner_cases() if args.suite == "scan" else [
        ("sqlite", "sql-fixtures"), ("sqlite", "sql-citm"),
        *(("sqlite", f"sql-{p}") for p in PROFILES),
    ]
    if args.profile and args.suite == "scan":
        cases += [
            ("git-bounded", "git-apply-test"), ("git-local", "git-apply-test"),
            ("json-bounded", "json-citm-test"), ("json-local", "json-citm-test"),
        ]
        if args.profile == "mixed-ir":
            cases += [("git-bounded", "git-mixed-test"), ("json-bounded", "json-mixed-test")]
        if args.profile in ("real-all", "real-all-ir"):
            cases += [
                (f"json-{scope}", f"json-citm-all-test{bucket}")
                for scope in ("bounded", "local")
                for bucket in ("", "-below32", "-atleast32")
            ]
        if args.profile in ("real-distinct32", "real-distinct32-ir"):
            cases += [("json-bounded", "json-citm-all-test-atleast32"), ("json-local", "json-citm-all-test-atleast32")]
        if args.profile in ("real-twitter", "real-twitter-ir"):
            cases += [("json-bounded", "json-twitter-test"), ("json-local", "json-twitter-test")]
    if args.profile and args.suite == "sqlite":
        cases = [(op, "sql-citm-test" if corpus == "sql-citm" else corpus)
                 for op, corpus in cases]
    if args.only:
        chosen = set(args.only)
        cases = [case for case in cases if ":".join(case) in chosen]
        if len(cases) != len(chosen):
            parser.error("unknown operation:corpus in --only")

    manifest = json.loads((build / "corpora.json").read_text())
    report = {
        "suite": args.suite, "host": platform.platform(), "cpu_model": cpu_model(),
        "affinity": sorted(os.sched_getaffinity(0)), "target_ms": args.target_ms,
        "target": args.march, "pair_count": args.pairs, "case_count": len(cases),
        "sizes_bytes": {name: sizes(binary) for name, binary in binaries.items()},
        "corpora": {corpus: manifest[corpus] for _, corpus in cases},
        "cases": [],
    }
    if args.profile:
        directory = f"sqlite-{args.profile}" if args.suite == "sqlite" else args.profile
        profile = build / args.march / "profiles" / directory / "merged.profdata"
        report["profile"] = {
            "training_set": args.profile,
            "sha256": hashlib.sha256(profile.read_bytes()).hexdigest(),
        }

    def save():
        temporary = args.output.with_suffix(".tmp")
        temporary.write_text(json.dumps(report, indent=2) + "\n")
        temporary.replace(args.output)

    save()
    for case_index, (operation, corpus) in enumerate(cases):
        records = build / f"{corpus}.records"
        iterations = calibrate(binaries["upstream"], operation, records, args.target_ms * 1_000_000)
        pairs = []
        for pair_index in range(args.pairs):
            shift = (case_index + pair_index) % len(VARIANTS)
            order = VARIANTS[shift:] + VARIANTS[:shift]
            if (case_index + pair_index) % 2:
                order = order[::-1]
            row = {"order": order}
            for name in order:
                row[name] = measure(binaries[name], operation, records, iterations)
            for key in ("digest", "timed_digest"):
                if len({row[name][key] for name in VARIANTS}) != 1:
                    raise RuntimeError(f"output mismatch for {operation} {corpus}: {row}")
            pairs.append(row)

        summary = {
            "process_cpu_ns": {
                name: statistics.median(pair[name]["process_cpu_ns"] for pair in pairs)
                for name in VARIANTS
            },
            "peak_rss_kib": {
                name: statistics.median(pair[name]["peak_rss_kib"] for pair in pairs)
                for name in VARIANTS
            },
            "early_vs_upstream": paired_stats(pairs, "upstream", "early"),
            "early_vs_existing": paired_stats(pairs, "existing", "early"),
            "existing_vs_upstream": paired_stats(pairs, "upstream", "existing"),
        }
        report["cases"].append({
            "operation": operation, "corpus": corpus, "iterations": iterations,
            "summary": summary, "pairs": pairs,
        })
        save()
        speed = summary["early_vs_existing"]
        lo, hi = speed["bootstrap_95pct"]
        print(f"{operation} {corpus}: {speed['cpu_speedup']:.3f}x [{lo:.3f}, {hi:.3f}]",
              file=sys.stderr, flush=True)


if __name__ == "__main__":
    main()
