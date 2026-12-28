#!/usr/bin/env python3
"""Benchmark the 64-bit alphanumeric count on natural LF-delimited records."""

import argparse
from collections import Counter
import csv
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent / "eight-bench"
INPUT_HASHES = {
    "git-t4100-apply3.patch": "913b0d81b313aebae33816a46c7a82401537f6ab393766edd2f0cc5da4e474bf",
    "diff.c": "f278bc2ed29d8fa5f4aac9e05e9e4f00010784dee84c123ec29abb502b9c0d78",
    "twitter.json": "30721e496a8d73cfc50658923c34eb2c0fbe15ee6835005e43ee624d8dedf200",
}


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "inputs", "git-src", "git-archive"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--variant", action="append", metavar="NAME=LIBDIR", required=True)
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--trials", type=int, default=12)
    parser.add_argument("--period-ms", type=int, default=20)
    parser.add_argument("--calls", type=int, default=0,
                        help="target calls per sample, or zero to calibrate each workload")
    parser.add_argument("--reverse-link", action="store_true")
    parser.add_argument("--output", type=Path, default=HERE)
    args = parser.parse_args()
    if args.trials < 0 or args.period_ms < 1 or args.calls < 0:
        parser.error("trials and calls must be nonnegative and period positive")
    args.count_only = True
    return args


def load_bench():
    sys.dont_write_bytecode = True
    module_spec = importlib.util.spec_from_file_location("eight_bench", BENCH / "run.py")
    module = importlib.util.module_from_spec(module_spec)
    module_spec.loader.exec_module(module)
    # The shared linker takes the driver from this directory.
    module.HERE = HERE
    return module


def read_lengths(path):
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != INPUT_HASHES[path.name]:
        raise SystemExit(f"Pinned input hash mismatch for {path.name}")
    pieces = data.split(b"\n")
    lengths = Counter(len(line) + 1 for line in pieces[:-1])
    if pieces[-1]:
        lengths[len(pieces[-1])] += 1
    return digest, lengths, bool(pieces[-1])


def describe(lengths):
    def workload(predicate):
        matching = [(n, count) for n, count in lengths.items() if predicate(n)]
        return dict(records=sum(count for _, count in matching),
                    bytes=sum(n * count for n, count in matching))

    groups = {
        "all": workload(lambda n: True),
        "1-15": workload(lambda n: 1 <= n <= 15),
        "16-plus": workload(lambda n: n >= 16),
    }
    total = groups["all"]["records"]
    for group in groups.values():
        group["record_fraction"] = group["records"] / total
    frequencies = {str(n): dict(records=lengths[n], record_fraction=lengths[n] / total)
                   for n in (4, 7, 9, 15)}
    return dict(workloads=groups, exact_length_frequencies=frequencies)


def check_timing(timing, names, trials, inputs):
    expected = {
        f"{name}:{group}": (record["bytes"], record["records"])
        for name, corpus in inputs.items() for group, record in corpus["workloads"].items()
        if record["records"]
    }
    observed = set()
    with timing.open() as raw:
        for row in csv.DictReader(raw, delimiter="\t"):
            key = (row["dataset"], row["variant"], int(row["trial"]))
            work = (int(row["bytes"]), int(row["records"]))
            if (expected.get(key[0]) != work or row["kernel"] != "count"
                    or int(row["repeats"]) < 1 or key in observed):
                raise SystemExit(f"Unexpected timing row for {key}")
            observed.add(key)
    if observed != {(dataset, name, trial) for dataset in expected
                    for name in names for trial in range(trials)}:
        raise SystemExit("Timing rows do not cover every expected comparison")
    return len(observed)


def main():
    args = cli()
    bench = load_bench()
    harness = bench.load_harness()
    env = os.environ.copy()
    corpora = (args.inputs / "git-t4100-apply3.patch", args.git_src / "diff.c",
               args.inputs / "twitter.json")
    inputs = {}
    aggregate = Counter()
    for path in corpora:
        digest, lengths, partial = read_lengths(path)
        inputs[path.name] = dict(sha256=digest, ends_with_partial_line=partial,
                                 **describe(lengths))
        aggregate.update(lengths)
    totals = describe(aggregate)
    affinity = ["taskset", "-c", str(args.cpu)]

    with TemporaryDirectory(prefix="eight-lines-") as temporary:
        build = Path(temporary)
        git, _ = harness.prepare_git(args, args.inputs, build)
        (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
        stats = bench.build_variants(args, harness, build, env)
        names = list(stats)
        executable = build / "driver"
        text_bytes = bench.link(args, build, names, executable)
        timing = build / "timing.tsv"
        checks = build / "checks.log"
        try:
            harness.run_with_rss(
                affinity + [str(executable), str(args.trials), str(args.period_ms),
                            str(args.calls), *map(str, corpora)], env, timing, checks,
            )
        except SystemExit as error:
            raise SystemExit(checks.read_text().strip() or str(error)) from error
        usage = dict(line.split("=") for line in checks.read_text().splitlines())
        oracle_calls = int(usage["oracle_calls"])
        if oracle_calls != len(names) * totals["workloads"]["all"]["records"]:
            raise SystemExit("The scalar oracle did not check every line for every variant")
        samples = check_timing(timing, names, args.trials, inputs)
        report = dict(cpu=args.cpu, march="x86-64-v3", trials=args.trials,
                      period_ms=args.period_ms, target_calls=args.calls, reverse_link=args.reverse_link,
                      git=git, inputs=inputs, aggregate_records=totals, oracle_calls=oracle_calls,
                      timing_samples=samples, paired_peak_rss_kib=int(usage["peak_rss_kib"]),
                      paired_executable_text_bytes=text_bytes, variants=stats,
                      kernel_source_sha256=harness.sha256(bench.SOURCE),
                      shared_driver_source_sha256=harness.sha256(BENCH / "driver.c"),
                      driver_source_sha256=harness.sha256(HERE / "driver.c"),
                      cases=bench.summarize(harness, timing, names))
        args.output.mkdir(parents=True, exist_ok=True)
        (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")
        (args.output / "timing.tsv").write_text(timing.read_text())
    print(f"Oracle calls: {oracle_calls}. Timing samples: {samples}.")


if __name__ == "__main__":
    main()
