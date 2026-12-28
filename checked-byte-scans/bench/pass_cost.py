#!/usr/bin/env python3
"""Measure the SQLite loop vectorizer in isolation on one shared IR module."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import re
import statistics
import subprocess
import tempfile


PIPELINE = "require<globals-aa>,function(loop-vectorize)"
TIMER_ROW = re.compile(
    r"^\s*\d+\.\d+\s+\([^)]*\)\s+\d+\.\d+\s+\([^)]*\)"
    r"\s+(\d+\.\d+)\s+\([^)]*\)\s+\d+\.\d+\s+\([^)]*\)\s+(.+)$",
    re.MULTILINE,
)


def environment(directory):
    env = os.environ.copy()
    parent_path = env.get("LD_LIBRARY_PATH")
    env["LD_LIBRARY_PATH"] = f"{directory}:{parent_path}" if parent_path else str(directory)
    return env


def prepare_bitcode(opt, env, frontend, prevector):
    pipeline = subprocess.check_output(
        [opt, "-passes=default<O3>", "-print-pipeline-passes", "-disable-output", frontend],
        text=True,
        env=env,
    ).strip()
    match = re.search(r"\bloop-vectorize\b", pipeline)
    if not match:
        raise RuntimeError("could not find loop-vectorize in the default O3 pipeline")
    prefix = pipeline[:match.start()].rstrip(",")
    prefix += ")" * (prefix.count("(") - prefix.count(")"))
    subprocess.run([opt, f"-passes={prefix}", frontend, "-o", prevector], env=env, check=True)


def measure(opt, env, bitcode):
    command = [
        opt, f"-passes={PIPELINE}", "-disable-verify", "-disable-output", "-time-passes", bitcode,
    ]
    with tempfile.TemporaryFile(mode="w+b") as stderr:
        with subprocess.Popen(command, env=env, stdout=subprocess.DEVNULL, stderr=stderr) as proc:
            _, status, usage = os.wait4(proc.pid, 0)
            proc.returncode = os.waitstatus_to_exitcode(status)
            stderr.seek(0)
            report = stderr.read().decode()
            if proc.returncode:
                raise RuntimeError(f"opt exited {proc.returncode}: {report}")

    timers = {name: float(seconds) for seconds, name in TIMER_ROW.findall(report)}
    return {
        "process_cpu_ns": round((usage.ru_utime + usage.ru_stime) * 1_000_000_000),
        "peak_rss_kib": usage.ru_maxrss,
        "loop_vectorize_cpu_s": timers["LoopVectorizePass"],
        "loop_access_analysis_cpu_s": timers["LoopAccessAnalysis"],
    }


def summarize(rows, key):
    baseline = [pair["baseline"][key] for pair in rows]
    patched = [pair["patched"][key] for pair in rows]
    ratios = [b / a for a, b in zip(baseline, patched)]
    rng = random.Random(229)
    rescaled = sorted(
        statistics.median(rng.choices(ratios, k=len(ratios))) for _ in range(10000)
    )
    return {
        "baseline_median": statistics.median(baseline),
        "patched_median": statistics.median(patched),
        "patched_over_baseline_paired_median": statistics.median(ratios),
        "patched_over_baseline_bootstrap_95pct": [rescaled[250], rescaled[9749]],
    }


def run(args, bitcode, variants):
    observed = []
    for i in range(args.pairs):
        order = ("baseline", "patched") if i % 2 == 0 else ("patched", "baseline")
        row = {"order": order}
        for name in order:
            row[name] = measure(args.opt, variants[name], bitcode)
        observed.append(row)

    report = {
        "pipeline": PIPELINE,
        "target": args.target,
        "prevector_bitcode_bytes": bitcode.stat().st_size,
        "prevector_bitcode_sha256": hashlib.sha256(bitcode.read_bytes()).hexdigest(),
        "llvm_upstream_revision": args.llvm_revision,
        "host": platform.platform(),
        "cpu_affinity": sorted(os.sched_getaffinity(0)),
        "pairs": observed,
        "summary": {key: summarize(observed, key) for key in observed[0]["baseline"]},
    }
    args.output.write_text(json.dumps(report, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--opt", required=True)
    parser.add_argument("--baseline-lib", type=Path, required=True)
    parser.add_argument("--patched-lib", type=Path, required=True)
    parser.add_argument("--cpu", type=int, required=True)
    parser.add_argument("--pairs", type=int, default=15)
    parser.add_argument("--target", default="x86-64-v3", help="record the input's target architecture")
    parser.add_argument("--llvm-revision", help="record the tested upstream LLVM revision")
    parser.add_argument("--output", type=Path, required=True)
    input_kind = parser.add_mutually_exclusive_group(required=True)
    input_kind.add_argument("--prevector-bitcode", type=Path)
    input_kind.add_argument("--frontend-bitcode", type=Path)
    args = parser.parse_args()
    if args.pairs < 1:
        parser.error("--pairs must be positive")
    os.sched_setaffinity(0, {args.cpu})

    variants = {
        "baseline": environment(args.baseline_lib),
        "patched": environment(args.patched_lib),
    }
    if args.prevector_bitcode:
        run(args, args.prevector_bitcode, variants)
    else:
        with tempfile.TemporaryDirectory() as temporary:
            bitcode = Path(temporary) / "sqlite.prevector.bc"
            prepare_bitcode(args.opt, variants["baseline"], args.frontend_bitcode, bitcode)
            run(args, bitcode, variants)


if __name__ == "__main__":
    main()
