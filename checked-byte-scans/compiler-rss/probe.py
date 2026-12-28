#!/usr/bin/env python3
"""Attribute opt peak RSS with per-mapping Linux smaps samples."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import time

HERE = Path(__file__).resolve().parent
PIPELINES = {
    "vectorize": "require<globals-aa>,function(loop-vectorize)",
    "globals_only": "require<globals-aa>",
    "parse_only": "no-op-module",
}
METRICS = (
    "rss", "llvm_file", "llvm_anon", "llvm_exec_file", "llvm_nonexec_file",
    "other_file", "bitcode_file", "heap_anon", "unlabeled_anon", "other_anon",
    "private_dirty", "pss", "anon_huge_pages", "status_hwm",
)
HEADER = re.compile(
    r"^[0-9a-f]+-[0-9a-f]+\s+(\S+)\s+[0-9a-f]+\s+\S+\s+\d+(?:\s+(.*))?$"
)
FIELD = re.compile(r"^(Rss|Anonymous|Pss|Private_Dirty|AnonHugePages):\s+(\d+) kB")
HWM = re.compile(r"^VmHWM:\s+(\d+) kB$", re.M)


def snapshot(pid, library, bitcode):
    proc = Path(f"/proc/{pid}")
    try:
        smaps = (proc / "smaps").read_text()
        status = (proc / "status").read_text()
    except (FileNotFoundError, ProcessLookupError):
        return None

    totals = dict.fromkeys(METRICS, 0)
    path, perm, values = None, None, {}
    observed_library = False

    def add_mapping():
        nonlocal observed_library
        if path is None or "Rss" not in values or "Anonymous" not in values:
            return
        rss, anonymous = values["Rss"], values["Anonymous"]
        file_rss = rss - anonymous
        totals["rss"] += rss
        totals["pss"] += values.get("Pss", 0)
        totals["private_dirty"] += values.get("Private_Dirty", 0)
        totals["anon_huge_pages"] += values.get("AnonHugePages", 0)
        if path == library:
            observed_library = True
            totals["llvm_file"] += file_rss
            totals["llvm_anon"] += anonymous
            key = "llvm_exec_file" if "x" in perm else "llvm_nonexec_file"
            totals[key] += file_rss
        else:
            key = "bitcode_file" if path == bitcode else "other_file"
            totals[key] += file_rss
            if path == "[heap]":
                totals["heap_anon"] += anonymous
            elif not path or path.startswith("[anon:"):
                totals["unlabeled_anon"] += anonymous
            else:
                totals["other_anon"] += anonymous

    for line in smaps.splitlines():
        if match := HEADER.match(line):
            add_mapping()
            perm, path = match.groups()
            path = (path or "").removesuffix(" (deleted)")
            values = {}
        elif match := FIELD.match(line):
            key, value = match.groups()
            values[key] = int(value)
    add_mapping()

    if not observed_library or not (high_water := HWM.search(status)):
        return None
    totals["status_hwm"] = int(high_water[1])
    return totals


def run_one(args, lib, pipeline, scratch):
    library = (lib / "libLLVM.so.24.0").resolve(strict=True)
    bitcode = args.bitcode.resolve(strict=True)
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.pathsep.join(
        entry for entry in (str(lib.resolve()), env.get("LD_LIBRARY_PATH")) if entry
    )
    command = [args.opt, "-passes=" + PIPELINES[pipeline], "-disable-verify",
               "-disable-output", "-time-passes", bitcode]
    samples = []
    errors = scratch / "opt.stderr"
    with errors.open("w") as err:
        start = time.monotonic_ns()
        child = subprocess.Popen(command, env=env, stdout=subprocess.DEVNULL, stderr=err)
        try:
            while True:
                waited, status, usage = os.wait4(child.pid, os.WNOHANG)
                if waited:
                    child.returncode = os.waitstatus_to_exitcode(status)
                    break
                before = time.monotonic_ns()
                sample = snapshot(child.pid, str(library), str(bitcode))
                now = time.monotonic_ns()
                if sample:
                    samples.append(dict(elapsed_ns=now-start,
                                        snapshot_ns=now-before, **sample))
                time.sleep(args.period_ms / 1000)
        finally:
            if child.returncode is None:
                child.kill()
                child.wait()
    if child.returncode:
        raise RuntimeError(errors.read_text())
    if not samples:
        raise RuntimeError("no usable samples")
    largest = max(samples, key=lambda sample: sample["rss"])
    record = {
        "samples": len(samples), "wait4_peak_rss_kib": usage.ru_maxrss,
        "task_cpu_ns": round((usage.ru_utime + usage.ru_stime) * 1e9),
        "at_sample_peak_kib": {key: largest[key] for key in METRICS},
        "largest_snapshot_elapsed_ms": largest["elapsed_ns"] / 1e6,
    }
    match = re.search(r"^ +[\d.]+ \([^)]+\) +[\d.]+ \([^)]+\) +"
                      r"([\d.]+) \([^)]+\).+LoopVectorizePass$",
                      errors.read_text(), re.M)
    if match:
        record["loop_vectorize_cpu_s"] = float(match[1])
    return record, samples


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def main(args):
    os.sched_setaffinity(0, {args.cpu})
    args.output.mkdir(parents=True, exist_ok=True)
    args.scratch.mkdir(parents=True, exist_ok=True)
    libs = {name: Path(path) for name, path in (item.split("=", 1) for item in args.variant)}
    base = next(iter(libs))
    observed = {}
    with tempfile.TemporaryDirectory(dir=args.scratch, prefix="probe-") as scratch:
        path = args.output / "samples.tsv"
        with path.open("w", newline="") as raw:
            writer = csv.writer(raw, delimiter="\t", lineterminator="\n")
            writer.writerow(("pipeline", "round", "variant", "elapsed_ns",
                             "snapshot_ns", *METRICS))
            for pipeline in args.pipeline:
                for round_number in range(args.rounds):
                    variants = tuple(libs)
                    shift = round_number % len(variants)
                    variants = variants[shift:] + variants[:shift]
                    for name in variants:
                        record, samples = run_one(args, libs[name], pipeline, Path(scratch))
                        observed[pipeline, round_number, name] = record
                        for sample in samples:
                            writer.writerow((pipeline, round_number, name, sample["elapsed_ns"],
                                             sample["snapshot_ns"],
                                             *(sample[key] for key in METRICS)))
                        print(f"{pipeline} {round_number + 1} {name} "
                              f"{record['wait4_peak_rss_kib']} KiB", flush=True)
                    raw.flush()

    summaries = {}
    for pipeline in args.pipeline:
        profiles = {name: [observed[pipeline, round_number, name]
                           for round_number in range(args.rounds)] for name in libs}
        medians = {}
        for name, records in profiles.items():
            medians[name] = {
                "wait4_peak_rss_kib": statistics.median(x["wait4_peak_rss_kib"] for x in records),
                "task_cpu_ns": statistics.median(x["task_cpu_ns"] for x in records),
                "at_sample_peak_kib": {
                    key: statistics.median(x["at_sample_peak_kib"][key] for x in records)
                    for key in METRICS
                },
            }
        differences = {
            name: {key: statistics.median(a["at_sample_peak_kib"][key] -
                                           b["at_sample_peak_kib"][key]
                                           for a, b in zip(records, profiles[base]))
                   for key in METRICS}
            for name, records in profiles.items() if name != base
        }
        summaries[pipeline] = dict(pipeline=PIPELINES[pipeline], records=profiles,
                                   medians=medians, paired_peak_delta_kib=differences)
    report = dict(cpu=args.cpu, sample_period_ms=args.period_ms, rounds=args.rounds,
                  opt_sha256=digest(args.opt), bitcode_sha256=digest(args.bitcode),
                  libraries={name: dict(sha256=digest(lib / "libLLVM.so.24.0"),
                                        bytes=(lib / "libLLVM.so.24.0").stat().st_size)
                             for name, lib in libs.items()},
                  modes=summaries)
    (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--opt", type=Path, required=True)
    parser.add_argument("--bitcode", type=Path, required=True)
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=LIBDIR")
    parser.add_argument("--cpu", type=int, default=5)
    parser.add_argument("--period-ms", type=float, default=8)
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--pipeline", nargs="+", choices=PIPELINES, default=list(PIPELINES))
    parser.add_argument("--output", type=Path, default=HERE)
    main(parser.parse_args())
