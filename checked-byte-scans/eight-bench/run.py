#!/usr/bin/env python3
"""Measure count and blame with each variant choosing its own vector width."""

import argparse
import csv
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent / "flag-bench"
SOURCE = BENCH / "kernels.c"


def load_harness():
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("flag_bench", BENCH / "run.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "inputs", "git-src", "git-archive"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=LIBDIR")
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--trials", type=int, default=10)
    parser.add_argument("--period-ms", type=int, default=20)
    parser.add_argument("--short-calls", type=int, default=2000000)
    parser.add_argument("--reverse-link", action="store_true")
    parser.add_argument("--count-only", action="store_true")
    parser.add_argument("--rss-by-corpus", action="store_true")
    parser.add_argument("--output", type=Path, default=HERE)
    args = parser.parse_args()
    if args.trials < 0 or args.period_ms < 1 or args.short_calls < 1:
        parser.error("trials must be nonnegative and both period and short call count positive")
    return args


def build_variants(args, harness, build, env):
    clang = [str(args.tools / "clang"), "-std=c11", "-O3", "-march=x86-64-v3",
             "-I", str(build), "-I", str(args.inputs)]
    loop_line = next(i for i, line in enumerate(SOURCE.read_text().splitlines(), 1)
                     if "count += isalnum" in line) - 1
    stats = {}
    for specification in args.variant:
        name, directory = specification.split("=", 1)
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", name) or name in stats:
            raise SystemExit(f"Invalid or duplicate variant name {name}")
        lib = Path(directory).resolve()
        library = (lib / "libLLVM.so.24.0").resolve(strict=True)
        build_env = env | {"LD_LIBRARY_PATH": f"{lib}:{env.get('LD_LIBRARY_PATH', '')}"}
        compile_flags = clang + [f"-DVARIANT={name}", str(SOURCE)]
        obj = build / f"{name}.o"
        remarks = build / f"{name}.remarks"
        try:
            rss = harness.run_with_rss(compile_flags + [
                "-Rpass=loop-vectorize", "-c", "-o", str(obj),
            ], build_env, build / f"{name}.stdout", remarks)
        except SystemExit as error:
            raise SystemExit(f"{name} code generation failed:\n{remarks.read_text()}") from error
        llvm_ir = subprocess.check_output(compile_flags + ["-S", "-emit-llvm", "-o", "-"],
                                          env=build_env, text=True)
        symbols = subprocess.check_output([str(args.tools / "llvm-nm"), "--format=posix",
                                           "--print-size", str(obj)], env=env, text=True)
        text_file = build / f"{name}.text"
        subprocess.run([str(args.tools / "llvm-objcopy"), f"--dump-section=.text={text_file}",
                        str(obj), str(build / "dump.o")], env=env, check=True)
        text = text_file.read_bytes()
        record = dict(dso_sha256=harness.sha256(library), compile_peak_rss_kib=rss,
                      text_section_bytes=len(text))
        for kernel, line in (("count", rf"kernels\.c:{loop_line}"), ("blame", r"blame-loop\.inc:1")):
            match = re.search(line + r":\d+: remark: vectorized loop "
                              r"\(vectorization width: (\d+), interleaved count: (\d+)\)",
                              remarks.read_text())
            if not match:
                raise SystemExit(f"{name} {kernel} loop did not vectorize")
            width, interleave = map(int, match.groups())
            function = re.search(rf"^define[^\n]+@{name}_{kernel}\(.*?^}}",
                                 llvm_ir, re.M | re.S)[0]
            start, size = map(lambda x: int(x, 16), re.search(
                rf"^{name}_{kernel} T ([0-9a-f]+) ([0-9a-f]+)$", symbols, re.M,
            ).groups())
            code = text[start:start + size]
            if len(code) != size:
                raise SystemExit(f"Symbol {name}_{kernel} is outside .text")
            record[kernel] = dict(vector_width=width, interleave=interleave, bytes=size,
                                  text_sha256=hashlib.sha256(code).hexdigest(),
                                  table_references=function.count(f"@{name}_table"),
                                  vector_byte_load_widths=sorted({
                                      int(v) for v in re.findall(r"\bload <(\d+) x i8>", function)
                                  }))
        stats[name] = record
    return stats


def link(args, build, names, executable):
    (build / "variants.h").write_text("#define VARIANTS(X) " +
                                      " ".join(f"X({v})" for v in names) + "\n")
    order = reversed(names) if args.reverse_link else names
    subprocess.run([str(args.tools / "clang"), "-O2", "-march=x86-64-v3", "-I", str(build),
                    *(["-DCOUNT_ONLY"] if args.count_only else []),
                    str(HERE / "driver.c"), *(str(build / f"{v}.o") for v in order),
                    "-o", str(executable)], check=True)
    sections = subprocess.check_output([str(args.tools / "llvm-size"), "-A", str(executable)],
                                       text=True)
    return int(re.search(r"^\.text\s+(\d+)", sections, re.M)[1])


def summarize(harness, timing, names):
    with timing.open() as raw:
        grouped = {}
        for row in csv.DictReader(raw, delimiter="\t"):
            key = (row["dataset"], int(row["bytes"]), row["kernel"])
            group = grouped.setdefault(key, {})
            group.setdefault(row["trial"], {})[row["variant"]] = row

    cases = []
    for (dataset, length, kernel), samples in grouped.items():
        orders = list(samples.values())
        if any(set(trial) != set(names) or len({trial[v]["repeats"] for v in names}) != 1
               for trial in orders):
            raise SystemExit(f"Unequal work or missing timing for {dataset}/{kernel}/{length}")
        records = int(orders[0][names[0]]["records"])
        cpu = {name: [int(trial[name]["cpu_ns"]) /
                      (int(trial[name]["repeats"]) * records) for trial in orders]
               for name in names}
        for baseline in names[:-1]:
            for name in names[names.index(baseline) + 1:]:
                ratios = [a / b for a, b in zip(cpu[baseline], cpu[name], strict=True)]
                cases.append(dict(dataset=dataset, bytes=length, kernel=kernel, records=records,
                                  reference=baseline, variant=name, trials=len(orders),
                                  reference_median_cpu_ns_per_record=statistics.median(cpu[baseline]),
                                  variant_median_cpu_ns_per_record=statistics.median(cpu[name]),
                                  median_cpu_speedup=statistics.median(ratios),
                                  median_95_interval=harness.median_interval(ratios)))
    return cases



def standalone_rss(args, harness, build, env, affinity, executable, corpora):
    checks = build / "checks.log"
    harness.run_with_rss(
        affinity + [str(executable), "0", str(args.period_ms), str(args.short_calls),
                    *map(str, corpora)], env, build / "standalone.tsv", checks,
    )
    summary = dict(line.split("=") for line in checks.read_text().splitlines())
    return int(summary["peak_rss_kib"])


def main():
    args = cli()
    harness = load_harness()
    affinity = ["taskset", "-c", str(args.cpu)]
    env = os.environ.copy()
    corpora = [args.inputs / "git-t4100-apply3.patch", args.git_src / "diff.c",
               args.inputs / "twitter.json"]
    with TemporaryDirectory(prefix="eight-bench-") as temporary:
        build = Path(temporary)
        git, _ = harness.prepare_git(args, args.inputs, build)
        (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
        stats = build_variants(args, harness, build, env)
        names = list(stats)
        for name, record in stats.items():
            executable = build / f"driver-{name}"
            record["standalone_executable_text_bytes"] = link(args, build, [name], executable)
            # Keep RSS collection separate from the combined timed executable.
            record["standalone_peak_rss_kib"] = standalone_rss(
                args, harness, build, env, affinity, executable, corpora,
            )
            if args.rss_by_corpus:
                record["standalone_peak_rss_kib_by_corpus"] = {
                    corpus.name: standalone_rss(
                        args, harness, build, env, affinity, executable, [corpus],
                    ) for corpus in corpora
                }
        executable = build / "driver"
        text_bytes = link(args, build, names, executable)
        timing = build / "timing.tsv"
        checks = build / "checks.log"
        harness.run_with_rss(
            affinity + [str(executable), str(args.trials), str(args.period_ms),
                        str(args.short_calls), *map(str, corpora)], env, timing, checks,
        )
        usage = dict(line.split("=") for line in checks.read_text().splitlines())
        symbols = subprocess.check_output([str(args.tools / "llvm-nm"), "--format=posix",
                                           str(executable)], env=env, text=True)
        addresses = {f"{name}_{suffix}": re.search(
            rf"^{name}_{suffix} [TR] ([0-9a-f]+)", symbols, re.M)[1]
                     for name in names for suffix in ("count", "blame", "table")}
        report = dict(cpu=args.cpu, march="x86-64-v3", reverse_link=args.reverse_link,
                      count_only=args.count_only,
                      trials=args.trials, period_ms=args.period_ms, short_calls=args.short_calls,
                      git=git, kernel_source_sha256=harness.sha256(SOURCE),
                      driver_source_sha256=harness.sha256(HERE / "driver.c"),
                      inputs={path.name: {"bytes": path.stat().st_size,
                                          "sha256": harness.sha256(path)} for path in corpora},
                      variants=stats, paired_executable_text_bytes=text_bytes,
                      paired_peak_rss_kib=int(usage["peak_rss_kib"]),
                      paired_symbol_addresses_hex=addresses, oracle_calls=int(usage["oracle_calls"]),
                      cases=summarize(harness, timing, names))
        args.output.mkdir(parents=True, exist_ok=True)
        (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")
        (args.output / "timing.tsv").write_text(timing.read_text())
    print(f"Oracle calls: {report['oracle_calls']}; pairwise cases: {len(report['cases'])}")


if __name__ == "__main__":
    main()
