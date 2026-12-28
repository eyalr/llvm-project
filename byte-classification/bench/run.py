#!/usr/bin/env python3
"""Run paired library benchmarks and record every observation."""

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


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def measure(binary, operation, corpus, iterations):
    ns, rss, digest, timed_digest = output(
        binary, operation, corpus, str(iterations)
    ).split("\t")
    return {
        "process_cpu_ns": int(ns),
        "peak_rss_kib": int(rss),
        "digest": digest,
        "timed_digest": timed_digest,
    }


def check_pair(baseline, patched):
    for key in ("digest", "timed_digest"):
        if baseline[key] != patched[key]:
            raise RuntimeError(f"mismatched {key}: {baseline[key]} vs {patched[key]}")


def calibrate(binary, operation, corpus, target_ns, block_size=64):
    iterations = 2 * block_size
    while True:
        observation = measure(binary, operation, corpus, iterations)
        observed_ns = observation["process_cpu_ns"]
        if observed_ns >= target_ns / 4 or iterations >= 1 << 24:
            wanted = round(iterations * target_ns / observed_ns / block_size) * block_size
            return min(max(wanted, block_size), 1 << 25)
        iterations *= 4


def measure_sizes(binary):
    obj = Path(str(binary) + ".o")
    bitcode = Path(str(binary) + ".bc")

    def sections(path):
        entries = {}
        for line in output("size", "-A", path).splitlines():
            fields = line.split()
            if len(fields) == 3 and fields[0].startswith("."):
                entries[fields[0]] = int(fields[1])
        return entries

    functions = {}
    for line in output("nm", "-S", "--radix=d", obj).splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[3] in {
            "lowerFunc", "upperFunc", "jsonAppendString", "jsonParseFuncArg",
            "zend_str_tolower_copy", "zend_str_tolower",
        }:
            functions[fields[3]] = int(fields[1])

    elf = sections(binary)
    library_obj = sections(obj)
    return {
        "elf_file": binary.stat().st_size,
        "elf_text": elf[".text"],
        "elf_rodata": elf.get(".rodata", 0),
        "library_object_text": sum(
            value for name, value in library_obj.items() if name.startswith(".text")
        ),
        "library_object_rodata": sum(
            value for name, value in library_obj.items() if name.startswith(".rodata")
        ),
        "library_functions": functions,
        "optimized_bitcode_sha256": (
            hashlib.sha256(bitcode.read_bytes()).hexdigest() if bitcode.exists() else None
        ),
        "object_sha256": hashlib.sha256(obj.read_bytes()).hexdigest(),
    }


def compile_usage(binary):
    measurements = {}
    for tool in ("clang", "opt", "llc"):
        path = Path(str(binary) + f".{tool}-usage.json")
        if path.exists():
            measurements[tool] = json.loads(path.read_text())
    return measurements


def paired_summary(pairs, seed=3717):
    speedups = [
        row["baseline"]["process_cpu_ns"] / row["patched"]["process_cpu_ns"]
        for row in pairs
    ]
    rng = random.Random(seed)
    bootstrap = sorted(
        statistics.median(rng.choices(speedups, k=len(speedups))) for _ in range(10000)
    )
    return {
        "baseline_cpu_ns": statistics.median(
            row["baseline"]["process_cpu_ns"] for row in pairs
        ),
        "patched_cpu_ns": statistics.median(
            row["patched"]["process_cpu_ns"] for row in pairs
        ),
        "cpu_speedup_median": statistics.median(speedups),
        "cpu_speedup_bootstrap_95pct": [bootstrap[250], bootstrap[9749]],
        "baseline_peak_rss_kib": statistics.median(
            row["baseline"]["peak_rss_kib"] for row in pairs
        ),
        "patched_peak_rss_kib": statistics.median(
            row["patched"]["peak_rss_kib"] for row in pairs
        ),
    }


def cpu_model():
    for line in Path("/proc/cpuinfo").read_text().splitlines():
        key, _, value = line.partition(":")
        if key.strip() == "model name":
            return value.strip()
    return platform.machine()


def source_corpus(directory):
    files = sorted(p for p in directory.iterdir() if p.suffix in {".c", ".h"} and p.is_file())
    if not files:
        raise ValueError("the SQLite source directory has no C sources")
    info = {
        "bytes": 0, "files": len(files), "lines": 0,
        "matched_files": 0, "matched_lines": 0, "search_term": "sqlite3_malloc",
    }
    search = b"sqlite3_malloc"
    for path in files:
        data = path.read_bytes()
        lines = data.split(b"\n")
        if not lines[-1]:
            lines.pop()
        info["bytes"] += len(data)
        info["lines"] += len(lines)
        info["matched_files"] += search in data.lower()
        info["matched_lines"] += sum(search in line.lower() for line in lines)
    return info


def aggregate_digest(rows, matches):
    digest = 14695981039346656037
    for byte in f"{rows}:{matches}".encode("ascii"):
        digest = ((digest ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return f"{digest:016x}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--baseline", default="main")
    parser.add_argument("--patched", default="patch")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cpu", type=int, default=max(os.sched_getaffinity(0)))
    parser.add_argument("--pairs", type=int, default=9)
    parser.add_argument("--target-ms", type=int, default=120)
    parser.add_argument("--only", action="append", help="library:operation:corpus")
    query = parser.add_mutually_exclusive_group()
    query.add_argument("--mixed-query", action="store_true", help="run only the mixed SQL query")
    query.add_argument("--source-dir", type=Path, help="run SQL queries over the SQLite src directory")
    args = parser.parse_args()
    if args.pairs < 1 or args.target_ms < 1:
        parser.error("--pairs and --target-ms must be positive")
    os.sched_setaffinity(0, {args.cpu})

    corpora = ("short", "plain", "mixed", "dense", "large")
    cases = [
        (library, operation, corpus)
        for library, operations in (
            ("sqlite", ("lower", "upper", "quote", "extract", "quote-blob")),
            ("cjson", ("parse", "print")),
            ("php", ("lower-copy", "lower-in-place")),
        )
        for operation in operations
        for corpus in corpora
    ]
    source = None
    if args.mixed_query:
        cases = [("sqlite-query", "query", "mixed")]
    if args.source_dir:
        directory = args.source_dir.resolve()
        source = source_corpus(directory)
        os.environ["BENCH_SQLITE_SOURCE"] = str(directory)
        cases = [
            ("sqlite-source", "files", "sqlite-source"),
            ("sqlite-source", "lines", "sqlite-source"),
        ]
    if args.only:
        matched = [case for case in cases if ":".join(case) in args.only]
        if len(matched) != len(set(args.only)):
            parser.error(f"choose from {', '.join(':'.join(case) for case in cases)}")
        cases = matched

    libraries = sorted({case[0] for case in cases})
    binaries = {
        library: {
            "baseline": (args.build / f"{args.baseline}.{library}").resolve(),
            "patched": (args.build / f"{args.patched}.{library}").resolve(),
        }
        for library in libraries
    }
    report = {
        "baseline": args.baseline,
        "patched": args.patched,
        "host": platform.platform(),
        "cpu_model": cpu_model(),
        "affinity": sorted(os.sched_getaffinity(0)),
        "target_ms": args.target_ms,
        "pairs_requested": args.pairs,
        "cases_requested": len(cases),
        "sizes_bytes": {
            library: {name: measure_sizes(binary) for name, binary in variants.items()}
            for library, variants in binaries.items()
        },
        "compilation": {
            library: {name: compile_usage(binary) for name, binary in variants.items()}
            for library, variants in binaries.items()
        },
        "all_byte_validation": {},
        "cases": [],
    }
    if source:
        report["source_corpus"] = source

    def save():
        temporary_output = args.output.with_name(args.output.name + ".tmp")
        temporary_output.write_text(json.dumps(report, indent=2) + "\n")
        temporary_output.replace(args.output)

    for library, operations in (
        ("sqlite", ("lower", "upper")),
        ("php", ("lower-copy", "lower-in-place")),
    ):
        if library not in binaries:
            continue
        for operation in operations:
            results = {
                variant: measure(binary, operation, "all-bytes", 0)
                for variant, binary in binaries[library].items()
            }
            check_pair(results["baseline"], results["patched"])
            report["all_byte_validation"][f"{library}:{operation}"] = results["baseline"]["digest"]
    save()

    for case_index, (library, operation, corpus) in enumerate(cases):
        variants = binaries[library]
        block_size = 1 if source else 64
        iterations = calibrate(
            variants["baseline"], operation, corpus, args.target_ms * 1_000_000, block_size
        )
        pairs = []
        for pair_index in range(args.pairs):
            order = ["baseline", "patched"]
            if (case_index + pair_index) % 2:
                order.reverse()
            result = {"order": order}
            for variant in order:
                result[variant] = measure(variants[variant], operation, corpus, iterations)
            check_pair(result["baseline"], result["patched"])
            if source:
                expected = aggregate_digest(source[operation], source[f"matched_{operation}"])
                if result["baseline"]["digest"] != expected:
                    raise RuntimeError(f"SQL aggregate does not match source {operation} counts")
            pairs.append(result)
        summary = paired_summary(pairs)
        report["cases"].append({
            "library": library,
            "operation": operation,
            "corpus": corpus,
            "iterations": iterations,
            "summary": summary,
            "pairs": pairs,
        })
        save()
        speedup = summary["cpu_speedup_median"]
        low, high = summary["cpu_speedup_bootstrap_95pct"]
        print(f"{library:6} {operation:7} {corpus:5} {speedup:.3f}x "
              f"[{low:.3f}, {high:.3f}]", file=sys.stderr, flush=True)


if __name__ == "__main__":
    main()
