#!/usr/bin/env python3
"""Measure Git CLI CPU time and peak RSS, rotating variants each round."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import subprocess


RELEASE_FILES = ("blame.c", "diff.c", "merge-ort.c", "read-cache.c", "revision.c")


def command(binary, repo, options, ref, path):
    return [str(binary), "-C", str(repo), "blame",
            *options, ref, "--", path]


def timed_command(args, sink):
    # Git dispatches dashed executable names as builtins. Supply the same
    # argv[0] as the installed git binary for each named benchmark variant.
    pid = os.posix_spawn(args[0], ["git", *args[1:]], os.environ,
                         file_actions=[(os.POSIX_SPAWN_DUP2, sink, 1)])
    _, status, usage = os.wait4(pid, 0)
    if status:
        raise RuntimeError(f"{args} failed with {os.waitstatus_to_exitcode(status)}")
    return (usage.ru_utime + usage.ru_stime) * 1e6, usage.ru_maxrss


def run(args):
    variants = {
        name: Path(binary).resolve(strict=True)
        for name, binary in (spec.split("=", 1) for spec in args.variant)
    }
    workloads = {
        "releases_copy_move": [(["-M", "-C"], "releases", f) for f in RELEASE_FILES],
        "releases_plain": [([], "releases", f) for f in RELEASE_FILES],
        "copied_source": [(["-M", "-C", "-C"], "copied", "copied.c")],
    }
    report = {
        "rounds": args.rounds,
        "repeats_per_command": args.repeat,
        "workloads": {},
    }
    sink = os.open(os.devnull, os.O_WRONLY)
    for case, workload in workloads.items():
        if args.workload and case not in args.workload:
            continue
        digests = {}
        for name, binary in variants.items():
            h = hashlib.sha256()
            for options, ref, path in workload:
                cmd = command(binary, args.repo, options, ref, path)
                output = subprocess.check_output(["git", *cmd[1:]], executable=cmd[0])
                h.update(len(output).to_bytes(8, "little"))
                h.update(output)
            digests[name] = h.hexdigest()
        if len(set(digests.values())) != 1:
            raise RuntimeError(f"{case} output mismatch: {digests}")
        raw = {name: [] for name in variants}
        for i in range(args.rounds):
            order = list(variants)
            order = order[i % len(order):] + order[:i % len(order)]
            if (i // len(order)) % 2:
                order.reverse()
            for name in order:
                cpu_us = 0
                rss_kib = 0
                for _ in range(args.repeat):
                    for options, ref, path in workload:
                        elapsed, rss = timed_command(
                            command(variants[name], args.repo, options, ref, path), sink
                        )
                        cpu_us += elapsed
                        rss_kib = max(rss_kib, rss)
                raw[name].append({
                    "cpu_us_per_workload": cpu_us / args.repeat,
                    "peak_rss_kib": rss_kib,
                })
        first = next(iter(variants))
        summary = {
            name: {
                "median_cpu_us_per_workload": statistics.median(
                    row["cpu_us_per_workload"] for row in measurements
                ),
                "median_peak_rss_kib": statistics.median(
                    row["peak_rss_kib"] for row in measurements
                ),
                "median_paired_speedup": statistics.median(
                    base["cpu_us_per_workload"] / candidate["cpu_us_per_workload"]
                    for base, candidate in zip(raw[first], measurements)
                ),
            }
            for name, measurements in raw.items()
        }
        report["workloads"][case] = {
            "stdout_sha256": next(iter(digests.values())),
            "samples": raw,
            "summary": summary,
        }
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("variant", nargs="+", metavar="NAME=GIT_BINARY")
    parser.add_argument("--rounds", type=int, default=13)
    parser.add_argument("--repeat", type=int, default=8)
    parser.add_argument("--workload", action="append",
                        choices=("releases_copy_move", "releases_plain", "copied_source"))
    options = parser.parse_args()
    os.environ.update({"GIT_CONFIG_GLOBAL": "/dev/null",
                       "GIT_CONFIG_NOSYSTEM": "1", "LC_ALL": "C"})
    run(options)
