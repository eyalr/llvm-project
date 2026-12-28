#!/usr/bin/env python3
"""Measure short count prefixes with matched function, table and input addresses."""

import argparse
import csv
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
from tempfile import TemporaryDirectory

from run import HERE, SOURCE, load_harness
from scalar import ENTRY, TABLE, capture


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "inputs", "git-src", "git-archive"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=LIBDIR")
    parser.add_argument("--epilogue-vf4", action="append", default=[], metavar="NAME")
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--trials", type=int, default=12)
    parser.add_argument("--calls", type=int, default=5000000)
    parser.add_argument("--length", nargs="+", type=int, default=[7, 8, 15, 23, 31])
    parser.add_argument("--entry-offset", nargs="+", type=int, default=[0, 16, 32, 48])
    parser.add_argument("--output", type=Path, default=HERE)
    args = parser.parse_args()
    if args.trials < 1 or args.calls < 1 or any(not 0 <= n <= 64 for n in args.length):
        parser.error("positive trial and call counts and lengths between zero and 64 are required")
    if any(offset < 0 or offset % 16 for offset in args.entry_offset):
        parser.error("entry offsets must be nonnegative multiples of 16")
    return args


def variants(args, build, driver, harness):
    executables = {}
    libraries = {}
    for specification in args.variant:
        name, directory = specification.split("=", 1)
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", name) or name in libraries:
            raise SystemExit(f"Invalid or duplicate variant {name}")
        lib = Path(directory).resolve()
        env = os.environ.copy()
        env["LD_LIBRARY_PATH"] = f"{lib}:{env.get('LD_LIBRARY_PATH', '')}"
        options = (["-mllvm", "-epilogue-vectorization-force-VF=4"]
                   if name in args.epilogue_vf4 else [])
        compile_command = [str(args.tools / "clang"), "-O3", "-march=x86-64-v3",
                           "-ffunction-sections", "-fdata-sections", "-DVARIANT=probe",
                           "-I", str(build), "-I", str(args.inputs), *options, str(SOURCE)]
        obj = build / f"{name}.o"
        subprocess.run(compile_command + ["-c", "-o", str(obj)], env=env, check=True)
        llvm_ir = subprocess.check_output(compile_command + ["-S", "-emit-llvm", "-o", "-"],
                                          env=env, text=True)
        function = re.search(r"^define[^\n]+@probe_count\(.*?^}", llvm_ir, re.M | re.S)[0]
        text = capture("llvm-nm", args.tools, "--format=posix", "--print-size", obj)
        size = int(re.search(r"^probe_count T [0-9a-f]+ ([0-9a-f]+)", text, re.M)[1], 16)
        libraries[name] = dict(dso_sha256=harness.sha256(lib / "libLLVM.so.24.0"),
                               compiler_options=options, count_text_bytes=size,
                               count_table_references=function.count("@probe_table"),
                               vector_byte_load_widths=sorted({
                                   int(v) for v in re.findall(r"\bload <(\d+) x i8>", function)
                               }))
        renamed = build / f"{name}.renamed.o"
        subprocess.run([str(args.tools / "llvm-objcopy"), "--rename-section",
                        ".text.probe_count=.probe_count", "--rename-section",
                        ".rodata.probe_table=.probe_table", str(obj), str(renamed)], check=True)
        for offset in args.entry_offset:
            executable = build / f"{name}-{offset}"
            subprocess.run([str(args.tools / "clang"), "-no-pie", "-Wl,--gc-sections",
                            f"-Wl,--section-start=.probe_count={ENTRY + offset:#x}",
                            f"-Wl,--section-start=.probe_table={TABLE:#x}",
                            str(driver), str(renamed), "-o", str(executable)], check=True)
            text = capture("llvm-nm", args.tools, "--format=posix", executable)
            addresses = {symbol: int(re.search(rf"^{symbol} [TRb] ([0-9a-f]+)", text, re.M)[1], 16)
                         for symbol in ("probe_count", "probe_table", "prefix")}
            if addresses["probe_count"] != ENTRY + offset or addresses["probe_table"] != TABLE:
                raise SystemExit("Controlled linker placement failed")
            executables[name, offset] = executable, addresses
    if len({addresses["prefix"] for _, addresses in executables.values()}) != 1:
        raise SystemExit("Source bytes differ in address across layouts")
    if set(args.epilogue_vf4) - libraries.keys():
        raise SystemExit("The forced epilogue setting must name a benchmark variant")
    return executables, libraries


def main(args, build, harness):
    git, _ = harness.prepare_git(args, args.inputs, build)
    (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
    prefix = args.inputs / "git-t4100-apply3.patch"
    driver = build / "driver.o"
    subprocess.run([str(args.tools / "clang"), "-O2", "-march=x86-64-v3", "-fno-pie",
                    "-DCHECK_COUNT", "-c", str(HERE / "scalar-driver.c"), "-o", str(driver)],
                   check=True)
    executables, libraries = variants(args, build, driver, harness)
    names = list(libraries)
    settings = [(length, offset) for length in args.length for offset in args.entry_offset]
    results = {(key[0], key[1], name): [] for key in settings for name in names}
    args.output.mkdir(parents=True, exist_ok=True)
    with (args.output / "count-layout-timing.tsv").open("w") as raw:
        writer = csv.writer(raw, delimiter="\t", lineterminator="\n")
        writer.writerow(["length", "entry_offset", "trial", "variant", "cpu_ns", "calls"])
        for trial in range(args.trials):
            for i in range(len(settings)):
                length, offset = settings[(i + trial) % len(settings)]
                for position in range(len(names)):
                    slot = (position + trial) % len(names)
                    if trial // len(names) % 2:
                        slot = len(names) - 1 - slot
                    name = names[slot]
                    executable, _ = executables[name, offset]
                    elapsed = int(subprocess.check_output([
                        "taskset", "-c", str(args.cpu), str(executable), str(prefix),
                        str(args.calls), str(length),
                    ]))
                    results[length, offset, name].append(elapsed / args.calls)
                    writer.writerow([length, offset, trial, name, elapsed, args.calls])

    comparisons = []
    for length, offset in settings:
        for i, reference in enumerate(names):
            for name in names[i + 1:]:
                base = results[length, offset, reference]
                candidate = results[length, offset, name]
                ratios = [a / b for a, b in zip(base, candidate, strict=True)]
                comparisons.append(dict(length=length, entry_offset=offset,
                                        reference=reference, variant=name,
                                        median_cpu_speedup=statistics.median(ratios),
                                        median_95_interval=harness.median_interval(ratios),
                                        reference_median_cpu_ns_per_call=statistics.median(base),
                                        variant_median_cpu_ns_per_call=statistics.median(candidate)))
    report = dict(cpu=args.cpu, trials=args.trials, calls=args.calls, git=git,
                  source_sha256=harness.sha256(prefix), variants=libraries,
                  addresses={name: {offset: executables[name, offset][1]
                                    for offset in args.entry_offset} for name in names},
                  comparisons=comparisons)
    (args.output / "count-layout-results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="eight-count-layout-") as directory:
        main(cli(), Path(directory), load_harness())
