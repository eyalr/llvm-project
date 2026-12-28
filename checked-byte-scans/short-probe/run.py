#!/usr/bin/env python3
"""Measure scanner width choices with existing records and process CPU timers."""
import argparse
import json
import os
from pathlib import Path
import runpy


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prepared_check_bench", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--cpu", type=int, default=5)
    parser.add_argument("--pairs", type=int, default=9)
    parser.add_argument("--target-ms", type=int, default=80)
    args = parser.parse_args()
    os.sched_setaffinity(0, {args.cpu})

    root = Path(__file__).resolve().parents[1]
    probe = runpy.run_path(str(root / "check-crossover" / "run.py"))
    bench = runpy.run_path(str(root / "early-bench" / "run.py"))
    make = runpy.run_path(str(root / "early-bench" / "prepare.py"))
    variants = ("main", "tuned", "tuned128")
    binaries = {v: args.build / f"{v}.scan" for v in variants}
    manifest = json.loads((args.prepared_check_bench / "corpora.json").read_text())
    source_digests = (args.build / "input-digests").read_text().splitlines()
    report = {
        "cpu_model": bench["cpu_model"](), "affinity": sorted(os.sched_getaffinity(0)),
        "requested_pairs": args.pairs, "target_ms_per_variant": args.target_ms,
        "inputs": dict(zip(("profile", "driver", "main_lib", "tuned_lib"), source_digests)),
        "size_bytes": {v: bench["sizes"](b) for v, b in binaries.items()}, "cases": [],
    }

    for length in (31, 4096, 16, 32, 33, 15):
        for kernel, pattern, marker, oracle in (
                ("git", b" \t\n\r", b"x", make["blank"]),
                ("json", b"SQLite's ordinary JSONB text. ", b'"', make["invalid_jsonb_text"])):
            for hit in ("last", "none"):
                tag = f"n{length}" if length < 4096 else "long"
                name = f"{kernel}-{tag}-{hit}"
                mode = f"{kernel}-bounded"
                records = args.prepared_check_bench / f"{name}.records"
                if length == 16:
                    rows = [(pattern * (length + 32))[start:start + length] for start in range(32)]
                    if hit == "last":
                        rows = [row[:-1] + marker for row in rows]
                    make["records"](args.build, name, rows, list(map(oracle, rows)),
                                    "16-byte boundary input", manifest)
                    records = args.build / f"{name}.records"
                entries = manifest[name]["records"]
                counts = {}
                for v, binary in binaries.items():
                    estimated = bench["calibrate"](binary, mode, records, args.target_ms * 1_000_000)
                    counts[v] = max(entries, estimated // entries * entries)
                expected = {
                    n: bench["measure"](binaries["tuned"], mode, records, n)["timed_digest"]
                    for n in set(counts.values())
                }
                pairs, normalized = [], []
                for round_index in range(args.pairs):
                    shift = (len(report["cases"]) + round_index) % len(variants)
                    order = variants[shift:] + variants[:shift]
                    if round_index % 2:
                        order = order[::-1]
                    points = {v: bench["measure"](binaries[v], mode, records, counts[v]) for v in order}
                    if len({m["digest"] for m in points.values()}) != 1 or any(
                        points[v]["timed_digest"] != expected[counts[v]] for v in variants
                    ):
                        raise SystemExit(f"{name}: digest mismatch")
                    pairs.append({"order": order, **points})
                    normalized.append({
                        v: {"process_cpu_ns": points[v]["process_cpu_ns"] / counts[v]}
                        for v in variants
                    })
                stats = {
                    f"{new}_vs_{old}": bench["paired_stats"](normalized, old, new)
                    for new, old in (("tuned", "main"), ("tuned128", "main"), ("tuned128", "tuned"))
                }
                report["cases"].append({
                    "corpus": name, "length": length, "hit": hit, "operation": mode,
                    "counts": counts, "records_sha256": probe["sha256"](records),
                    "timed_digest_by_count": expected, "summary": stats, "pairs": pairs,
                })
                args.report.write_text(json.dumps(report, indent=2) + "\n")
                print(name, *(round(x["cpu_speedup"], 3) for x in stats.values()), flush=True)


if __name__ == "__main__":
    main()
