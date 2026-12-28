#!/usr/bin/env python3
"""Compare warmed SQLite in-memory queries and verify the result rows."""

import argparse
from contextlib import ExitStack
import csv
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
from tempfile import TemporaryDirectory
import time

HERE = Path(__file__).resolve().parent
VARIANTS = ("main", "tail", "final")
MODES = ("whole_file", "per_line")
MARKER = "__batch_end__"
QUERY = """SELECT source, count(*), sum(length(CAST(body AS BLOB))),
       sum(instr(lower(body), 'diff') > 0),
       sum(instr(body, 'Git') > 0 OR instr(body, 'Twitter') > 0),
       sum(instr(lower(body), 'http') > 0 AND instr(body, 'https://') = 0),
       sum(instr(body, '"id"') > 0 OR instr(lower(body), 'index') > 0)
FROM corpus GROUP BY source ORDER BY source;
"""
LIBC = ctypes.CDLL(None)
LIBC.clock_getcpuclockid.argtypes = (ctypes.c_int, ctypes.POINTER(ctypes.c_int))
LIBC.clock_getcpuclockid.restype = ctypes.c_int


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def sql_string(path):
    return "'" + str(path).replace("'", "''") + "'"


def lines(data):
    values = data.split(b"\n")
    return values[:-1] if values[-1] == b"" else values


def reference(corpora, mode):
    rows = []
    for name, _, data in corpora:
        values = [data] if mode == "whole_file" else lines(data)
        lower = [value.lower() for value in values]
        counts = (len(values), sum(map(len, values)),
                  sum(b"diff" in value for value in lower),
                  sum(b"Git" in value or b"Twitter" in value for value in values),
                  sum(b"http" in lc and b"https://" not in raw
                      for raw, lc in zip(values, lower)),
                  sum(b'"id"' in raw or b"index" in lc
                      for raw, lc in zip(values, lower)))
        rows.append("|".join((name, *(str(count) for count in counts))))
    return rows


def setup_sql(corpora, mode, work):
    sql = ["CREATE TABLE corpus(source TEXT NOT NULL, body TEXT NOT NULL);"]
    for name, path, data in corpora:
        if mode == "whole_file":
            sql.append(f"INSERT INTO corpus VALUES ('{name}', "
                       f"CAST(readfile({sql_string(path)}) AS TEXT));")
        else:
            json_path = work / f"{name}-lines.json"
            json_path.write_text(json.dumps([line.decode("utf-8") for line in lines(data)],
                                            ensure_ascii=False))
            sql.append(f"INSERT INTO corpus SELECT '{name}', value FROM "
                       f"json_each(CAST(readfile({sql_string(json_path)}) AS TEXT));")
    return "\n".join(sql) + "\n"


class Worker:
    def __init__(self, sqlite, setup):
        self.process = subprocess.Popen(
            [sqlite, "-batch", "-bail", "-init", "/dev/null", ":memory:"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True,
        )
        try:
            clock = ctypes.c_int()
            error = LIBC.clock_getcpuclockid(self.process.pid, ctypes.byref(clock))
            if error:
                raise OSError(error, os.strerror(error))
            self.clock_id = clock.value
            output = self.execute(setup)
            if output:
                raise ValueError(f"SQLite setup emitted unexpected rows: {output}")
        except BaseException:
            self.close()
            raise

    def close(self):
        self.process.stdin.close()
        self.process.wait()
        self.process.stdout.close()
        self.process.stderr.close()

    def execute(self, sql):
        self.process.stdin.write(sql + f".print {MARKER}\n")
        self.process.stdin.flush()
        result = []
        while True:
            line = self.process.stdout.readline()
            if not line:
                error = self.process.stderr.read().strip()
                raise RuntimeError(f"SQLite ended before the batch marker: {error}")
            if line.rstrip("\n") == MARKER:
                return result
            result.append(line.rstrip("\n"))

    def measure(self, repeats, expected):
        before = time.clock_gettime_ns(self.clock_id)
        for _ in range(repeats):
            if self.execute(QUERY) != expected:
                raise RuntimeError("SQLite result differed from the Python oracle")
        elapsed = time.clock_gettime_ns(self.clock_id) - before
        status = Path(f"/proc/{self.process.pid}/status").read_text()
        peak_rss = int(re.search(r"^VmHWM:\s+(\d+) kB$", status, re.M)[1])
        return elapsed, peak_rss


def executable_info(bin_path, tools, work):
    dump, copy = work / "section.bin", work / "copy.elf"
    subprocess.run([tools / "llvm-objcopy", f"--dump-section=.text={dump}",
                    bin_path, copy], check=True)
    return {"sha256": sha256(bin_path), "file_bytes": bin_path.stat().st_size,
            "text_sha256": sha256(dump), "text_bytes": dump.stat().st_size}


def median_interval(values):
    ordered = sorted(values)
    n = len(ordered)
    rank = 0
    tail = 0
    for k in range(n // 2):
        tail += math.comb(n, k)
        if 40 * tail > 2 ** n:
            break
        rank = k
    return [ordered[rank], ordered[n - 1 - rank]]


def measure(args, binaries, corpora, work):
    workers = {}
    expected = {mode: reference(corpora, mode) for mode in MODES}
    setups = {mode: setup_sql(corpora, mode, work) for mode in MODES}
    observations, repeats = {}, {}
    with ExitStack() as stack:
        for mode in MODES:
            for name in VARIANTS:
                worker = Worker(binaries[name], setups[mode])
                stack.callback(worker.close)
                workers[mode, name] = worker
                worker.measure(1, expected[mode])

            reference_worker = workers[mode, "main"]
            calls = 1
            while True:
                elapsed, _ = reference_worker.measure(calls, expected[mode])
                if elapsed >= args.target_ms * 500_000:
                    break
                calls *= 2
            repeats[mode] = max(1, math.ceil(calls * args.target_ms * 1_000_000 /
                                            elapsed))

        with (args.output / "timings.tsv").open("w", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
            writer.writerow(("trial", "mode", "position", "variant", "queries",
                             "cpu_ns", "peak_rss_kib"))
            for trial in range(args.trials):
                base_order = VARIANTS if trial // len(VARIANTS) % 2 == 0 else VARIANTS[::-1]
                shift = trial % len(VARIANTS)
                order = base_order[shift:] + base_order[:shift]
                for mode in MODES if trial % 2 == 0 else MODES[::-1]:
                    for position, name in enumerate(order):
                        result = workers[mode, name].measure(repeats[mode], expected[mode])
                        observations[trial, mode, name] = result
                        writer.writerow((trial, mode, position, name, repeats[mode], *result))

    modes = {}
    for mode in MODES:
        variant_results = {}
        for name in VARIANTS:
            values = [observations[trial, mode, name] for trial in range(args.trials)]
            variant_results[name] = {
                "median_cpu_ms_per_batch": statistics.median(x[0] for x in values) / 1e6,
                "median_peak_rss_kib": statistics.median(x[1] for x in values),
                "max_peak_rss_kib": max(x[1] for x in values),
            }
        comparisons = []
        for i, base in enumerate(VARIANTS):
            for candidate in VARIANTS[i + 1:]:
                ratios = [observations[t, mode, base][0] /
                          observations[t, mode, candidate][0] for t in range(args.trials)]
                comparisons.append({"reference": base, "candidate": candidate,
                                    "median_cpu_speedup": statistics.median(ratios),
                                    "median_95_interval": median_interval(ratios)})
        modes[mode] = dict(queries_per_batch=repeats[mode],
                           expected_rows=expected[mode], variants=variant_results,
                           comparisons=comparisons)
    return modes


def main(args):
    os.sched_setaffinity(0, {args.cpu})
    corpora = [(name, path.resolve(), path.read_bytes()) for name, path in
               (("git_diff", args.git_diff), ("git_patch", args.git_patch),
                ("twitter", args.twitter))]
    binaries = {name: args.controls / name / "sqlite3" for name in VARIANTS}
    with TemporaryDirectory(dir=HERE, prefix=".work-") as directory:
        work = Path(directory)
        executables = {name: executable_info(bin_path, args.tools, work)
                       for name, bin_path in binaries.items()}
        args.output.mkdir(parents=True, exist_ok=True)
        modes = measure(args, binaries, corpora, work)
    report = {
        "cpu": args.cpu, "trials": args.trials,
        "corpora": {name: {"basename": path.name, "sha256": sha256(path),
                           "bytes": len(data), "lf_records": len(lines(data))}
                    for name, path, data in corpora},
        "sqlite_sources": {name: sha256(args.controls / name)
                           for name in ("sqlite3.c", "shell.c")},
        "executables": executables, "modes": modes,
    }
    (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("controls", "tools", "git-diff", "git-patch", "twitter"):
        parser.add_argument(f"--{option}", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=HERE)
    parser.add_argument("--cpu", type=int, choices=(4, 5), default=5)
    parser.add_argument("--trials", type=int, default=21)
    parser.add_argument("--target-ms", type=int, default=50)
    args = parser.parse_args()
    if args.trials < 9 or args.trials % 3 or args.target_ms < 1:
        parser.error("use positive target-ms and at least nine trials in multiples of three")
    main(args)
