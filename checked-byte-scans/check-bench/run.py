#!/usr/bin/env python3
"""Measure first-byte precheck with SHA-256 grouped executable controls."""

import argparse
import json
import os
from pathlib import Path
import platform
import re
import statistics
import sys

sys.dont_write_bytecode = True
from common import boundary_cases, previous


VARIANTS = ("upstream", "current", "candidate")


def scan_cases(mode, pilot):
    boundaries = boundary_cases("git") + boundary_cases("json")
    long = [(f"{kernel}-bounded", f"{kernel}-long-{hit}")
            for kernel in ("git", "json") for hit in ("first", "last", "none")]
    if pilot:
        return long + [(op, corpus) for op, corpus in boundaries
                       if any(f"-n{size}-" in corpus for size in (0, 1, 31, 32, 33))] + [
            (f"{kernel}-local", f"{kernel}-long-{hit}")
            for kernel in ("git", "json") for hit in ("first", "last", "none")
        ]
    if mode == "late-ir":
        return long + boundaries + [
            (f"{kernel}-{scope}", f"{kernel}-long-{hit}")
            for kernel in ("git", "json") for scope in ("local", "fixed")
            for hit in ("first", "last", "none")
        ]
    if mode == "first-ir":
        return [case for case in long + boundaries
                if case[1].endswith("-first") or "-n0-" in case[1]]
    if mode == "real-ir":
        return [(f"git-{scope}", "git-apply-test") for scope in ("bounded", "generic", "local")] + [
            (f"json-{scope}", "json-citm-test") for scope in ("bounded", "local")
        ]
    if mode == "real-all-ir":
        return [(f"json-{scope}", f"json-citm-all-test{bucket}")
                for scope in ("bounded", "local") for bucket in ("", "-below32", "-atleast32")]
    if mode == "real-distinct32-ir":
        return [(f"json-{scope}", "json-citm-all-test-atleast32") for scope in ("bounded", "local")]
    if mode == "real-twitter-ir":
        return [(f"json-{scope}", "json-twitter-test") for scope in ("bounded", "local")]
    if mode == "mixed-ir":
        return long + [(f"{kernel}-bounded", f"{kernel}-mixed-test") for kernel in ("git", "json")]
    return long + boundaries + [
        ("git-bounded", "git-apply-lines"), ("git-generic", "git-apply-lines"),
        ("git-local", "git-apply-lines"), ("json-bounded", "json-citm"),
        ("json-generic", "json-citm"), ("json-local", "json-citm"),
        ("tar-bounded", "tar-blocks"), ("tar-generic", "tar-blocks"),
    ]


def sqlite_cases(mode):
    article = "sql-citm-test" if mode == "mixed-ir" else "sql-citm"
    corpora = ("sql-fixtures", article) + tuple(
        f"sql-{nth}-{hit}" for nth in ("short", "long") for hit in ("first", "last", "none")
    )
    lengths = ("sql-n0-none", "sql-n1-first", "sql-n15-none",
               "sql-n31-none", "sql-n32-none", "sql-n33-none")
    return [("sqlite", corpus) for corpus in corpora + lengths]


def compare(early, pairs, first, second, fingerprints):
    if fingerprints[first] == fingerprints[second]:
        return {"cpu_speedup": 1.0, "bootstrap_95pct": None, "byte_identical": True}
    result = early.paired_stats(pairs, first, second)
    result["byte_identical"] = False
    if len(pairs) < 2:
        result["bootstrap_95pct"] = None
    return result


def checked_builds(binaries, binary_sizes, fingerprints):
    provenance = {}
    for variant, binary in binaries.items():
        metadata = json.loads(Path(str(binary) + ".build.json").read_text())
        if metadata["variant"] != variant or metadata["rebuilt"] != {
            "executable": fingerprints[variant], "object": binary_sizes[variant]["object_sha256"],
        }:
            raise ValueError(f"staged {variant} executable or object changed since compilation")
        provenance[variant] = metadata
    profiles = {build["same_merged_profile_sha256"] for build in provenance.values()}
    if len(profiles) != 1:
        raise ValueError("variants used different profiles")
    return provenance


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--suite", choices=("scan", "sqlite"), default="scan")
    parser.add_argument("--mode", default="no-profile")
    parser.add_argument("--candidate-label", help="select a separately built pilot")
    parser.add_argument("--cpu", type=int, required=True)
    parser.add_argument("--pairs", type=int, default=9)
    parser.add_argument("--target-ms", type=int, default=95)
    parser.add_argument("--calibrate-each", action="store_true",
                        help="calibrate each independent executable to comparable CPU windows")
    parser.add_argument("--only", action="append", help="select one operation:corpus")
    parser.add_argument("--pilot", action="store_true")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    verifier, early = previous("verify-rebuild.py"), previous("run.py")
    modes = verifier.SCANNER_RESULTS if args.suite == "scan" else verifier.SQLITE_RESULTS
    if args.mode not in modes or args.pairs < 1 or args.target_ms < 1:
        parser.error("invalid mode, pair count or CPU target")
    if args.pilot and (args.suite != "scan" or args.mode != "late-ir"):
        parser.error("--pilot requires the scan suite and the late-ir profile")
    if args.candidate_label and not re.fullmatch(r"[A-Za-z0-9_-]+", args.candidate_label):
        parser.error("--candidate-label must be a simple filename component")
    os.sched_setaffinity(0, {args.cpu})

    build = args.build.resolve()
    suffix = "" if args.mode == "no-profile" else f"-{args.mode}"
    names = {v: v for v in VARIANTS}
    if args.candidate_label:
        names["candidate"] += f"-{args.candidate_label}"
    binaries = {v: build / args.march / f"{names[v]}{suffix}.{args.suite}" for v in VARIANTS}
    binary_sizes = {v: early.sizes(binary) for v, binary in binaries.items()}
    fingerprints = {v: result["executable_sha256"] for v, result in binary_sizes.items()}
    provenance = checked_builds(binaries, binary_sizes, fingerprints)
    representatives = {}
    aliases = {v: representatives.setdefault(fingerprints[v], v) for v in VARIANTS}
    runners = tuple(dict.fromkeys(aliases.values()))
    cases = scan_cases(args.mode, args.pilot) if args.suite == "scan" else sqlite_cases(args.mode)
    if args.only:
        chosen = set(args.only)
        cases = [case for case in cases if ":".join(case) in chosen]
        if len(cases) != len(chosen):
            parser.error("unknown operation:corpus in --only")

    data = json.loads((build / "corpora.json").read_text())
    report = {
        "suite": args.suite, "mode": args.mode, "pilot": args.pilot,
        "target": args.march, "host": platform.platform(), "cpu": early.cpu_model(),
        "affinity": sorted(os.sched_getaffinity(0)), "target_ms": args.target_ms,
        "per_executable_calibration": args.calibrate_each,
        "requested_pairs": args.pairs, "case_count": len(cases),
        "size_bytes": binary_sizes, "build_provenance": provenance,
        "identical_executable_representatives": aliases,
        "corpora": {corpus: data[corpus] for _, corpus in cases},
        "cases": [],
    }

    def save():
        args.output.parent.mkdir(parents=True, exist_ok=True)
        temporary = args.output.with_suffix(".tmp")
        temporary.write_text(json.dumps(report, indent=2) + "\n")
        temporary.replace(args.output)

    save()
    rounds = 1 if len(runners) == 1 else args.pairs
    duration_ms = min(args.target_ms, 20) if len(runners) == 1 else args.target_ms
    for case_index, (operation, corpus) in enumerate(cases):
        records = build / f"{corpus}.records"
        if args.calibrate_each:
            record_count = data[corpus]["records"]
            counts = {}
            for variant in runners:
                estimate = early.calibrate(binaries[variant], operation, records, duration_ms * 1_000_000)
                counts[variant] = max(record_count, estimate // record_count * record_count)
            iterations = {variant: counts[aliases[variant]] for variant in VARIANTS}
            expected = {
                count: early.measure(binaries["current"], operation, records, count)["timed_digest"]
                for count in set(counts.values())
            }
        else:
            count = early.calibrate(binaries["current"], operation, records, duration_ms * 1_000_000)
            iterations = dict.fromkeys(VARIANTS, count)
            expected = None
        pairs = []
        for round_index in range(rounds):
            shift = (case_index + round_index) % len(runners)
            order = runners[shift:] + runners[:shift]
            if len(runners) > 2 and (case_index + round_index) % 2:
                order = order[::-1]
            measured = {v: early.measure(binaries[v], operation, records, iterations[v]) for v in order}
            pair = {"order": order, **{v: measured[aliases[v]] for v in VARIANTS}}
            if len({pair[v]["digest"] for v in VARIANTS}) != 1:
                raise RuntimeError(f"variants disagree on {operation}/{corpus}: digest")
            if expected is None:
                if len({pair[v]["timed_digest"] for v in VARIANTS}) != 1:
                    raise RuntimeError(f"variants disagree on {operation}/{corpus}: timed digest")
            elif any(pair[v]["timed_digest"] != expected[iterations[v]] for v in VARIANTS):
                raise RuntimeError(f"variants disagree on the reference timed digest for {operation}/{corpus}")
            pairs.append(pair)

        summary = {
            key: {v: statistics.median(p[v][key] for p in pairs) for v in VARIANTS}
            for key in ("process_cpu_ns", "peak_rss_kib")
        }
        summary["process_cpu_ns_per_call"] = {
            v: summary["process_cpu_ns"][v] / iterations[v] for v in VARIANTS
        }
        normalized = [
            {v: {"process_cpu_ns": pair[v]["process_cpu_ns"] / iterations[v]} for v in VARIANTS}
            for pair in pairs
        ]
        summary.update({
            f"{a}_vs_{b}": compare(early, normalized, b, a, fingerprints)
            for a, b in (("candidate", "upstream"), ("candidate", "current"), ("current", "upstream"))
        })
        report["cases"].append({
            "operation": operation, "corpus": corpus, "iterations_by_variant": iterations,
            "summary": summary, "pairs": pairs, "reference_timed_digests": expected,
        })
        save()
        result = summary["candidate_vs_current"]
        interval = result["bootstrap_95pct"]
        if result["byte_identical"]:
            status = "byte-identical"
        elif interval:
            status = f"{result['cpu_speedup']:.3f}x [{interval[0]:.3f}, {interval[1]:.3f}]"
        else:
            status = f"{result['cpu_speedup']:.3f}x"
        print(f"{operation} {corpus}: {status}", file=sys.stderr, flush=True)


if __name__ == "__main__":
    main()
