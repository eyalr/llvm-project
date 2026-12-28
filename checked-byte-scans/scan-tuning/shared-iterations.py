#!/usr/bin/env python3
"""Repeat a few scanner cases with the exact same call count for each ELF."""

import argparse
import json
import os
from pathlib import Path
import runpy


ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--records", type=Path, required=True)
    parser.add_argument("--merged-profile", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True)
    parser.add_argument("--case", action="append", required=True, help="OPERATION:CORPUS:CALLS")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--baseline", default="upstream")
    parser.add_argument("--control", action="append", default=[])
    parser.add_argument("--cpu", type=int, default=8)
    parser.add_argument("--pairs", type=int, default=17)
    args = parser.parse_args()
    if args.pairs < 2:
        parser.error("use at least two paired rounds")
    os.sched_setaffinity(0, {args.cpu})
    pilot = runpy.run_path(str(ROOT / "scan-tuning" / "pilot.py"))
    bench = runpy.run_path(str(ROOT / "early-bench" / "run.py"))
    binaries, sizes, profile = pilot["load_inputs"](args, bench, parser)
    seen = {}
    aliases = {label: seen.setdefault(sizes[label]["executable_sha256"], label) for label in binaries}
    manifest = json.loads((args.records / "corpora.json").read_text())
    report = {
        "profile_sha256": profile, "cpu_model": bench["cpu_model"](),
        "affinity": sorted(os.sched_getaffinity(0)), "requested_pairs": args.pairs,
        "requested_cases": len(args.case), "calibration": "shared fixed iteration count",
        "sizes_bytes": sizes, "identical_executable_representatives": aliases, "cases": [],
    }
    # The common measurement function still checks complete-corpus and timed
    # digests and rotates executable order. Only its iteration choice differs.
    args.target_ms = 1
    args.output.parent.mkdir(parents=True, exist_ok=True)
    for index, case in enumerate(args.case):
        fields = case.split(":")
        if len(fields) != 3 or fields[1] not in manifest or not fields[2].isdigit():
            parser.error("each case needs an operation, known corpus, and integer call count")
        operation, corpus, requested_calls = fields
        calls = int(requested_calls)
        block = manifest[corpus]["records"]
        if calls < block or calls % block:
            parser.error(f"call count must be a positive multiple of the {corpus} record count ({block})")
        case_bench = {**bench, "calibrate": lambda *_: calls}
        result = pilot["measure_case"](args, case_bench, index, operation, corpus, manifest[corpus],
                                       binaries, aliases)
        report["cases"].append(result)
        temporary = args.output.with_suffix(".tmp")
        temporary.write_text(json.dumps(report, indent=2) + "\n")
        temporary.replace(args.output)
        print(operation, corpus, {label: round(row["cpu_speedup"], 3)
                                 for label, row in result["summary"]["speedups"].items()}, flush=True)


if __name__ == "__main__":
    main()
