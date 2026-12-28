#!/usr/bin/env python3
"""Compare count throughput at matched function-entry and VF4 loop phases."""

import argparse
from collections import defaultdict
from contextlib import ExitStack
import csv
from dataclasses import dataclass
import importlib.util
import json
import math
import os
from pathlib import Path
import random
import re
import statistics
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
EIGHT_BENCH = HERE.parent / "eight-bench"
sys.dont_write_bytecode = True
sys.path.insert(0, str(EIGHT_BENCH))
spec = importlib.util.spec_from_file_location("count_layout", EIGHT_BENCH / "count-layout.py")
count_layout = importlib.util.module_from_spec(spec)
spec.loader.exec_module(count_layout)
from scalar import capture, section

ENTRY_OFFSETS = (0, 16, 32, 48)
CACHE_LINE = 64


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "inputs", "git-src", "git-archive", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=LIBDIR")
    parser.add_argument("--compare", action="append", metavar="BASE:CANDIDATE",
                        help="defaults to first:first and first vs each other variant")
    parser.add_argument("--cpu", type=int, required=True)
    parser.add_argument("--trials", type=int, default=24)
    parser.add_argument("--calls", type=int, default=200000)
    parser.add_argument("--length", nargs="+", type=int, default=[4, 7, 8, 9, 15, 31])
    parser.add_argument("--match", nargs="+", choices=("entry", "vf4"), default=["entry", "vf4"])
    parser.add_argument("--seed", type=int, default=7497)
    parser.add_argument("--epilogue-vf4", action="append", default=[], metavar="NAME")
    args = parser.parse_args()
    args.entry_offset = ENTRY_OFFSETS
    if args.cpu not in os.sched_getaffinity(0):
        parser.error(f"CPU {args.cpu} is outside this process's affinity")
    if args.trials < 1 or args.calls < 8 or not all(0 <= n <= 64 for n in args.length):
        parser.error("use positive trials, at least eight calls and lengths between 0 and 64")
    if len(set(args.length)) != len(args.length) or len(set(args.match)) != len(args.match):
        parser.error("each length and matching method must appear only once")
    if any("=" not in item or not item.split("=", 1)[1] for item in args.variant):
        parser.error("variants must be written as NAME=LIBDIR")
    names = [item.split("=", 1)[0] for item in args.variant]
    pairs = [tuple(item.split(":")) for item in args.compare] if args.compare else [
        (names[0], candidate) for candidate in names
    ]
    if len(set(pairs)) != len(pairs) or any(
        len(pair) != 2 or any(name not in names for name in pair) for pair in pairs
    ):
        parser.error("each comparison must name two variants and occur only once")
    args.pairs = pairs
    return args


INSTRUCTION = re.compile(
    r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2}\s+)+)([a-z][a-z0-9]*)\s*(.*)$"
)
ADDRESS = re.compile(r"^0x([0-9a-f]+)\b")
STEP_FOUR = re.compile(r"^(?:\$(?:0x)?4,|\$-(?:0x)?4,|(?:0x)?4\()")


def loop_layout(disassembly, entry):
    instructions = {}
    for line in disassembly.splitlines():
        if match := INSTRUCTION.match(line):
            address, octets, mnemonic, operands = match.groups()
            instructions[int(address, 16)] = (len(octets.split()), mnemonic, operands)

    if entry not in instructions:
        raise ValueError(f"could not disassemble count entry {entry:#x}")

    loops = []
    for latch, (latch_bytes, mnemonic, operands) in instructions.items():
        target = ADDRESS.match(operands)
        if not mnemonic.startswith("j") or target is None:
            continue
        header = int(target[1], 16)
        if header >= latch or header not in instructions:
            continue
        body = [item for addr, item in instructions.items() if header <= addr <= latch]
        ymm_count_updates = sum(
            op in ("vpaddq", "vpsubq") and "%ymm" in operands
            for _, op, operands in body
        )
        has_step_four = any(
            op in ("addq", "subq", "leaq") and STEP_FOUR.match(operands)
            for _, op, operands in body
        )
        has_vector = any(re.search(r"%[xyz]mm\d+", operands) for _, _, operands in body)
        kind = "vf4" if ymm_count_updates == 1 and has_step_four else (
            "vector" if has_vector else "scalar"
        )
        loops.append(dict(
            kind=kind, address=header, offset=header - entry, phase=header % CACHE_LINE,
            latch_address=latch, end_address=latch + latch_bytes,
            instruction_count=len(body), bytes=latch + latch_bytes - header,
            ymm_qword_updates=ymm_count_updates, has_step_four=has_step_four,
        ))
    return loops


def inspect(args, build, executables, libraries, harness):
    layouts = {}
    asm_dir = args.output / "disassembly"
    asm_dir.mkdir(parents=True, exist_ok=True)
    driver_addresses = set()
    for name in libraries:
        code = section(args.tools, build / f"{name}.renamed.o", ".probe_count",
                       build / f"{name}-count.bin")
        libraries[name]["count_text_sha256"] = harness.sha256(build / f"{name}-count.bin")
        if len(code) != libraries[name]["count_text_bytes"]:
            raise ValueError(f"count section and symbol size differ for {name}")
        layouts[name] = {}
        for offset in ENTRY_OFFSETS:
            executable, addresses = executables[name, offset]
            symbols = capture("llvm-nm", args.tools, "--format=posix", executable)
            main = int(re.search(r"^main T ([0-9a-f]+)", symbols, re.M)[1], 16)
            driver_addresses.add(main)
            assembly = capture("llvm-objdump", args.tools, "-d", "--disassemble-symbols=probe_count",
                               executable)
            (asm_dir / f"{name}-{offset}.txt").write_text(assembly)
            layouts[name][offset] = dict(
                addresses, main=main, loops=loop_layout(assembly, addresses["probe_count"]),
            )
    if len(driver_addresses) != 1:
        raise ValueError("driver addresses differ across layouts")
    return layouts


@dataclass(frozen=True)
class Setting:
    reference: str
    candidate: str
    reference_offset: int
    candidate_offset: int
    length: int


def match_settings(args, layouts):
    by_phase = {}
    for name, offsets in layouts.items():
        vf4_phases = {}
        for offset, layout in offsets.items():
            vf4 = [loop for loop in layout["loops"] if loop["kind"] == "vf4"]
            if len(vf4) == 1:
                vf4_phases[vf4[0]["phase"]] = offset
        by_phase[name] = {"entry": {n: n for n in ENTRY_OFFSETS}, "vf4": vf4_phases}

    settings = defaultdict(list)
    unavailable = []
    for reference, candidate in args.pairs:
        for method in args.match:
            left = by_phase[reference][method]
            right = by_phase[candidate][method]
            common_phases = sorted(left.keys() & right.keys())
            if not common_phases:
                unavailable.append(dict(reference=reference, candidate=candidate, match=method))
            for phase in common_phases:
                for length in args.length:
                    key = Setting(reference, candidate, left[phase], right[phase], length)
                    settings[key].append(dict(match=method, phase=phase))
    return settings, unavailable


class Worker:
    def __init__(self, stack, executable, prefix, cpu):
        self.process = stack.enter_context(subprocess.Popen(
            ["taskset", "-c", str(cpu), str(executable), str(prefix)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1,
        ))
        # Close stdin before Popen's cleanup waits for the worker to exit.
        stack.callback(self.process.stdin.close)
        if self.process.stdout.readline().strip() != "ready":
            raise ValueError(f"benchmark worker failed to start: {executable}")

    def measure(self, length, calls):
        self.process.stdin.write(f"{length} {calls}\n")
        self.process.stdin.flush()
        fields = self.process.stdout.readline().split()
        if len(fields) != 2:
            raise ValueError(f"benchmark worker failed at length {length}")
        return tuple(map(int, fields))


def timing(args, settings, executables, prefix, writer):
    generator = random.Random(args.seed)
    results = defaultdict(list)
    keys = list(settings)
    # Two workers even for A/A. That keeps the process handoff in the control.
    with ExitStack() as stack:
        workers = {}
        for trial in range(args.trials):
            generator.shuffle(keys)
            for key in keys:
                names = ((key.reference, key.reference_offset), (key.candidate, key.candidate_offset))
                samples = [[], []]
                order = (0, 1, 1, 0) if trial % 2 == 0 else (1, 0, 0, 1)
                for position, side in enumerate(order):
                    worker_key = (side, *names[side])
                    if worker_key not in workers:
                        executable, _ = executables[names[side]]
                        workers[worker_key] = Worker(stack, executable, prefix, args.cpu)
                    cpu, wall = workers[worker_key].measure(key.length, args.calls)
                    writer.writerow([*vars(key).values(), trial, position, side, cpu, wall, args.calls])
                    samples[side].append((cpu, wall))
                results[key].append(samples)
    return results


def summarize(args, settings, results, harness):
    rows = []
    for key, matches in settings.items():
        # Geometric averaging cancels first-order log-time drift within ABBA.
        base, candidate = zip(*results[key], strict=True)
        left = [math.sqrt(a[0] * b[0]) / args.calls for a, b in base]
        right = [math.sqrt(a[0] * b[0]) / args.calls for a, b in candidate]
        ratios = [a / b for a, b in zip(left, right, strict=True)]
        median = statistics.median(ratios)
        delayed = sum(wall > cpu * 1.1 for trial in results[key] for side in trial for cpu, wall in side)
        for match in matches:
            rows.append(dict(
                **vars(key), **match, pairs=args.trials, median_cpu_speedup=median,
                median_95_interval=harness.median_interval(ratios),
                median_absolute_deviation=statistics.median(abs(ratio - median) for ratio in ratios),
                reference_median_cpu_ns_per_call=statistics.median(left),
                candidate_median_cpu_ns_per_call=statistics.median(right),
                chunks_with_wall_over_110_percent_of_cpu=delayed,
            ))
    return rows


def main(args, build):
    harness = count_layout.load_harness()
    git, _ = harness.prepare_git(args, args.inputs, build)
    (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
    prefix = args.inputs / "git-t4100-apply3.patch"
    driver = build / "driver.o"
    subprocess.run([str(args.tools / "clang"), "-O2", "-march=x86-64-v3", "-fno-pie",
                    "-c", str(HERE / "driver.c"), "-o", str(driver)], check=True)
    executables, libraries = count_layout.variants(args, build, driver, harness)
    layouts = inspect(args, build, executables, libraries, harness)
    settings, unavailable = match_settings(args, layouts)
    if not settings:
        raise ValueError(f"No runnable comparisons: {unavailable}")
    with (args.output / "timing.tsv").open("w") as raw:
        writer = csv.writer(raw, delimiter="\t", lineterminator="\n")
        writer.writerow(["reference", "candidate", "reference_offset", "candidate_offset", "length",
                         "trial", "position", "side", "cpu_ns", "wall_ns", "calls"])
        results = timing(args, settings, executables, prefix, writer)

    report = dict(cpu=args.cpu, trials=args.trials, calls_per_chunk=args.calls, seed=args.seed,
                  git=git, source_sha256=harness.sha256(prefix), variants=libraries,
                  layouts=layouts, unavailable=unavailable,
                  comparisons=summarize(args, settings, results, harness))
    (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="short-count-layout-") as directory:
        main(cli(), Path(directory))
