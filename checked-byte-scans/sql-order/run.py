#!/usr/bin/env python3
"""Benchmark preparation and validate the exact EXPLAIN QUERY PLAN rows."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import statistics
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("results", type=Path)
    parser.add_argument("--cpu", type=int, default=5)
    parser.add_argument("--pairs", type=int, default=13)
    parser.add_argument("--target-ms", type=int, default=115)
    args = parser.parse_args()
    os.sched_setaffinity(0, {args.cpu})
    early = runpy.run_path(str(Path(__file__).resolve().parents[1] / "early-bench" / "run.py"))
    bench = args.build.resolve()
    variants = ("main", "tuned", "combined")
    cases = ("wide_prefix", "wide_sort", "wide_index", "single_index", "single_prefix",
             "single_sort", "join_index", "join_sort")
    report = {
        "cpu_model": early["cpu_model"](), "affinity": sorted(os.sched_getaffinity(0)),
        "requested_pairs": args.pairs, "target_ms": args.target_ms,
        "builds": json.loads((bench / "build-evidence.json").read_text()), "cases": [],
    }

    def measure(variant, query, count):
        cpu, rss, digest = subprocess.check_output(
            [bench / variant, query, str(count)], text=True).strip().split("\t")
        return {"process_cpu_ns": int(cpu), "peak_rss_kib": int(rss), "eqp_digest": digest}

    for rank, query in enumerate(cases):
        plans = {v: subprocess.check_output([bench / v, query, "plan"]) for v in variants}
        if len(set(plans.values())) != 1:
            raise SystemExit(f"{query}: EXPLAIN QUERY PLAN rows differ")
        count = 64
        while True:
            sample = measure("tuned", query, count)["process_cpu_ns"]
            if sample >= args.target_ms * 250_000:
                count = max(1, round(count * args.target_ms * 1_000_000 / sample))
                break
            count *= 4
        pairs = []
        for repetition in range(args.pairs):
            i = (rank + repetition) % len(variants)
            order = variants[i:] + variants[:i]
            if repetition % 2:
                order = order[::-1]
            points = {v: measure(v, query, count) for v in order}
            if len({point["eqp_digest"] for point in points.values()}) != 1:
                raise SystemExit(f"{query}: timed plan digest differs")
            pairs.append({"order": order, **points})
        stats = {
            f"{new}_vs_{old}": early["paired_stats"](pairs, old, new)
            for new, old in (("tuned", "main"), ("combined", "main"), ("combined", "tuned"))
        }
        report["cases"].append({
            "query": query, "iterations": count, "eqp": plans["main"].decode().splitlines(),
            "eqp_sha256": hashlib.sha256(plans["main"]).hexdigest(),
            "median_cpu_ns_per_prepare": {
                v: statistics.median(p[v]["process_cpu_ns"] for p in pairs) / count
                for v in variants
            },
            "median_peak_rss_kib": {
                v: statistics.median(p[v]["peak_rss_kib"] for p in pairs) for v in variants
            },
            "speedups": stats, "pairs": pairs,
        })
        args.results.write_text(json.dumps(report, indent=2) + "\n")
        print(query, *(f"{s['cpu_speedup']:.3f}x" for s in stats.values()), flush=True)


if __name__ == "__main__":
    main()
