#!/usr/bin/env python3
"""Run paired CPU timings with the original driver and checked records."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("existing", type=Path, help="prepared check benchmark records")
    parser.add_argument("probe", type=Path, help="output directory from build.sh")
    parser.add_argument("report", type=Path)
    parser.add_argument("--cpu", type=int, default=5)
    parser.add_argument("--pairs", type=int, default=7)
    parser.add_argument("--target-ms", type=int, default=65)
    args = parser.parse_args()
    os.sched_setaffinity(0, {args.cpu})
    early = Path(__file__).resolve().parents[1] / "early-bench"
    timing = runpy.run_path(str(early / "run.py"))
    manifest = json.loads((args.existing / "corpora.json").read_text())
    variants = ("parent", "candidate", "two_vectors")
    bins = {v: args.probe / f"{v}.scan" for v in variants}
    profile, driver, common = (args.probe / "input-digests").read_text().splitlines()
    report = {
        "cpu": timing["cpu_model"](), "affinity": sorted(os.sched_getaffinity(0)),
        "requested_pairs": args.pairs, "target_ms": args.target_ms,
        "late_profile_sha256": profile, "driver_sha256": driver, "common_object_sha256": common,
        "sizes": {v: timing["sizes"](b) for v, b in bins.items()}, "cases": [],
    }
    for kernel in ("git", "json"):
        for length in (31, 32, 33, 64, 4096):
            for hit in ("first", "last"):
                tag = "long" if length == 4096 else f"n{length}"
                corpus = f"{kernel}-{tag}-{hit}"
                case = f"{kernel}-bounded"
                records = args.existing / f"{corpus}.records"
                if length == 64:
                    make = runpy.run_path(str(early / "prepare.py"))
                    pattern, marker, oracle = (
                        (b" \t\n\r", b"x", make["blank"]) if kernel == "git" else
                        (b"SQLite's ordinary JSONB text. ", b'"', make["invalid_jsonb_text"])
                    )
                    pos = 0 if hit == "first" else length - 1
                    rows = [(pattern * (length + 32))[i:i + length] for i in range(32)]
                    rows = [r[:pos] + marker + r[pos + 1:] for r in rows]
                    make["records"](args.probe, corpus, rows, list(map(oracle, rows)),
                                    "64-byte boundary inputs", manifest)
                    records = args.probe / f"{corpus}.records"
                count = timing["calibrate"](bins["parent"], case, records, args.target_ms * 1_000_000)
                pairs = []
                for rep in range(args.pairs):
                    shift = (len(report["cases"]) + rep) % len(variants)
                    order = variants[shift:] + variants[:shift]
                    if rep % 2:
                        order = order[::-1]
                    stats = {v: timing["measure"](bins[v], case, records, count) for v in order}
                    for digest in ("digest", "timed_digest"):
                        if len({stat[digest] for stat in stats.values()}) != 1:
                            raise SystemExit(f"{corpus}: mismatched {digest}")
                    pairs.append({"order": order, **stats})
                stats = {
                    f"{new}_vs_{old}": timing["paired_stats"](pairs, old, new)
                    for new, old in (("candidate", "parent"), ("two_vectors", "parent"),
                                     ("two_vectors", "candidate"))
                }
                report["cases"].append({
                    "operation": case, "length": length, "hit": hit, "iterations": count,
                    "records": manifest[corpus], "records_sha256": sha256(records),
                    "summary": stats, "pairs": pairs,
                })
                args.report.write_text(json.dumps(report, indent=2) + "\n")
                print(corpus, *(round(s["cpu_speedup"], 3) for s in stats.values()), flush=True)


if __name__ == "__main__":
    main()
