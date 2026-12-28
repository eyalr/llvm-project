#!/usr/bin/env python3
"""Compare several full scanner binaries in one paired measurement run."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import statistics


ROOT = Path(__file__).resolve().parents[1]
EARLY = ROOT / "early-bench"


def cases(profile):
    if profile != "late-ir":
        real = {"real-ir": "json-citm-test", "real-distinct32-ir": "json-citm-all-test-atleast32",
                "real-twitter-ir": "json-twitter-test", "mixed-ir": "json-mixed-test"}
        git = "git-mixed-test" if profile == "mixed-ir" else "git-apply-test"
        return [(f"{kernel}-{scope}", corpus)
                for kernel, corpus in (("git", git), ("json", real[profile]))
                for scope in ("bounded", "local")]
    small = [(f"n{length}", "last") for length in (2, 3, 4, 7, 31, 32, 33)]
    misses = [(f"n{length}", "none") for length in (2, 31, 32, 33)]
    long = [("long", hit) for hit in ("last", "first", "none")]
    return [(f"{kernel}-bounded", f"{kernel}-{length}-{hit}")
            for length, hit in small + misses + [("n3", "first"), ("n7", "first")] + long
            for kernel in ("git", "json")]


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def load_inputs(args, bench, parser):
    binaries = {}
    for value in args.variant:
        label, separator, path = value.partition("=")
        if not separator or not label or not path or label in binaries:
            parser.error("each --variant needs a unique LABEL=PATH")
        binaries[label] = Path(path).resolve()
    if args.baseline not in binaries or any(label not in binaries for label in args.control):
        parser.error("baseline and controls must name supplied variants")
    sizes = {label: bench["sizes"](binary) for label, binary in binaries.items()}
    profile = digest(args.merged_profile)
    for label, binary in binaries.items():
        metadata = Path(f"{binary}.build.json")
        if not metadata.is_file():
            continue
        record = json.loads(metadata.read_text())
        if record["same_merged_profile_sha256"] != profile:
            raise ValueError(f"{label} metadata records a different merged profile")
        if record["rebuilt"] != {"object": sizes[label]["object_sha256"],
                                 "executable": sizes[label]["executable_sha256"]}:
            raise ValueError(f"{label} artifacts differ from their build metadata")
    return binaries, sizes, profile


def measure_case(args, bench, case_index, operation, corpus, record_info, binaries, aliases):
    records = args.records / f"{corpus}.records"
    fingerprint = digest(records)
    if record_info.get("sha256", fingerprint) != fingerprint:
        raise ValueError(f"staged records differ for {corpus}")
    runners = tuple(dict.fromkeys(aliases.values()))
    block = record_info["records"]
    durations = args.target_ms if len(runners) > 1 else min(args.target_ms, 20)
    counts = {}
    for label in runners:
        estimated = bench["calibrate"](binaries[label], operation, records, durations * 1_000_000)
        counts[label] = max(block, (estimated // block) * block)
    iterations = {label: counts[runner] for label, runner in aliases.items()}
    expected = {
        count: bench["measure"](binaries[args.baseline], operation, records, count)["timed_digest"]
        for count in set(counts.values())
    }

    pairs, normalized = [], []
    for index in range(args.pairs if len(runners) > 1 else 1):
        shift = (case_index + index) % len(runners)
        order = runners[shift:] + runners[:shift]
        if (index // len(runners)) % 2:
            order = order[::-1]
        measured = {label: bench["measure"](binaries[label], operation, records, iterations[label])
                    for label in order}
        measurements = {label: measured[runner] for label, runner in aliases.items()}
        if len({m["digest"] for m in measurements.values()}) != 1 or any(
                m["timed_digest"] != expected[iterations[label]] for label, m in measurements.items()):
            raise ValueError(f"workload output differs for {operation}/{corpus}")
        pairs.append({"order": order, "measurements": measurements})
        normalized.append({label: {"process_cpu_ns": m["process_cpu_ns"] / iterations[label]}
                           for label, m in measurements.items()})

    summary = {
        "cpu_ns_per_call": {
            label: statistics.median(pair[label]["process_cpu_ns"] for pair in normalized)
            for label in binaries
        },
        "peak_rss_kib": {
            label: statistics.median(pair["measurements"][label]["peak_rss_kib"] for pair in pairs)
            for label in binaries
        },
        "speedups": {},
    }
    for baseline in dict.fromkeys((args.baseline, *args.control)):
        for label in binaries:
            if label == baseline:
                continue
            exact = aliases[label] == aliases[baseline]
            comparison = {"cpu_speedup": 1.0, "bootstrap_95pct": None} if exact else (
                bench["paired_stats"](normalized, baseline, label)
            )
            summary["speedups"][f"{label}_vs_{baseline}"] = {**comparison, "byte_identical": exact}
    return {
        "operation": operation, "corpus": corpus, "records_sha256": fingerprint,
        "iterations": iterations, "timed_reference_digests": expected, "summary": summary, "pairs": pairs,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--records", type=Path, required=True)
    parser.add_argument("--profile", choices=("late-ir", "mixed-ir", "real-ir", "real-distinct32-ir",
                                             "real-twitter-ir"), required=True)
    parser.add_argument("--merged-profile", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True)
    parser.add_argument("--baseline", default="upstream")
    parser.add_argument("--control", action="append", default=[])
    parser.add_argument("--only", action="append", default=[])
    parser.add_argument("--also", action="append", default=[])
    parser.add_argument("--cpu", type=int, default=8)
    parser.add_argument("--pairs", type=int, default=7)
    parser.add_argument("--target-ms", type=int, default=45)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if len(args.variant) < 2 or args.pairs < 2 or args.target_ms < 1:
        parser.error("use two or more variants, two or more paired rounds, and a positive CPU window")
    os.sched_setaffinity(0, {args.cpu})
    bench = runpy.run_path(str(EARLY / "run.py"))
    binaries, sizes, profile = load_inputs(args, bench, parser)
    representative = {}
    aliases = {label: representative.setdefault(sizes[label]["executable_sha256"], label)
               for label in binaries}
    manifest = json.loads((args.records / "corpora.json").read_text())
    selected = cases(args.profile)
    if args.only:
        selected = [tuple(case.split(":", 1)) for case in args.only]
    selected += [tuple(case.split(":", 1)) for case in args.also]
    if any(len(case) != 2 or case[1] not in manifest for case in selected):
        parser.error("each selected case needs an operator and known corpus, separated by a colon")
    report = {
        "profile": args.profile, "profile_sha256": profile, "cpu_model": bench["cpu_model"](),
        "affinity": sorted(os.sched_getaffinity(0)), "requested_pairs": args.pairs,
        "requested_cases": len(selected), "target_ms_per_variant": args.target_ms,
        "sizes_bytes": sizes, "identical_executable_representatives": aliases, "cases": [],
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    for index, (operation, corpus) in enumerate(selected):
        result = measure_case(args, bench, index, operation, corpus, manifest[corpus], binaries, aliases)
        report["cases"].append(result)
        temp = args.output.with_suffix(".tmp")
        temp.write_text(json.dumps(report, indent=2) + "\n")
        temp.replace(args.output)
        speedups = result["summary"]["speedups"]
        print(operation, corpus, {label: round(row["cpu_speedup"], 3)
                                  for label, row in speedups.items()}, flush=True)


if __name__ == "__main__":
    main()
