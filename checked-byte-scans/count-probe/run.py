#!/usr/bin/env python3
"""Run a standalone forced-VF diagnostic on the existing 64-bit count kernel."""

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
BENCH = HERE.parent / "flag-bench"
VARIANTS = {"normal": None, "vf8": 8, "vf16": 16, "vf32": 32}


def load_harness():
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("flag_bench", BENCH / "run.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "lib", "inputs", "git-src", "git-archive"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--trials", type=int, default=12)
    parser.add_argument("--period-ms", type=int, default=80)
    parser.add_argument("--output", type=Path, default=HERE)
    return parser.parse_args()


def build_variants(args, harness, build, tools, affinity, env):
    source = BENCH / "kernels.c"
    lines = source.read_text().splitlines()
    start = next(i for i, line in enumerate(lines) if "FN(_count)" in line)
    loop_line = next(i + 1 for i in range(start, len(lines)) if "for (" in lines[i])
    objects = []
    stats = {}
    for name, width in VARIANTS.items():
        clang = affinity + [
            str(tools / "clang"), "-std=c11", "-O3", f"-march={args.march}",
            "-I", str(build), "-I", str(args.inputs.resolve()), f"-DVARIANT={name}",
        ]
        options = ["-mllvm", f"-force-vector-width={width}"] if width else []
        obj = build / f"{name}.o"
        remarks_file = build / f"{name}.remarks"
        harness.run_with_rss(
            clang + options + ["-Rpass=loop-vectorize", "-c", str(source), "-o", str(obj)],
            env, build / f"{name}.stdout", remarks_file,
        )
        remarks = remarks_file.read_text()
        count_remark = re.search(
            rf":{loop_line}:\d+: remark: vectorized loop "
            r"\(vectorization width: (\d+), interleaved count: (\d+)\)", remarks
        )
        if not count_remark:
            raise SystemExit(f"The {name} count loop did not vectorize")
        actual_width, interleave = (int(x) for x in count_remark.groups())
        if width and actual_width != width:
            raise SystemExit(f"{name} requested VF{width} but compiled VF{actual_width}")

        llvm_ir = subprocess.check_output(
            clang + options + ["-S", "-emit-llvm", str(source), "-o", "-"],
            env=env, text=True,
        )
        count = re.search(rf"^define[^\n]+@{name}_count\(.*?^}}", llvm_ir, re.M | re.S)[0]
        symbols = subprocess.check_output(
            [str(tools / "llvm-nm"), "--format=posix", "--print-size", str(obj)],
            text=True,
        )
        start, size = (int(x, 16) for x in re.search(
            rf"^{name}_count T ([0-9a-f]+) ([0-9a-f]+)$", symbols, re.M
        ).groups())
        text_file = build / f"{name}.text"
        subprocess.run(
            [str(tools / "llvm-objcopy"), f"--dump-section=.text={text_file}",
             str(obj), str(build / f"{name}.copy.o")],
            check=True,
        )
        text = text_file.read_bytes()
        code = text[start:start + size]
        if len(code) != size:
            raise SystemExit(f"Invalid symbol boundaries for {name}")
        stats[name] = dict(
            llvm_options=options,
            vector_width=actual_width,
            interleave=interleave,
            count_text_bytes=size,
            count_text_sha256=hashlib.sha256(code).hexdigest(),
            count_table_references=count.count(f"@{name}_table"),
            vector_byte_load_widths=sorted({
                int(v) for v in re.findall(r"\bload <(\d+) x i8>", count)
            }),
        )
        objects.append(str(obj))
    return objects, stats


def main():
    args = cli()
    if args.trials < 1 or args.period_ms < 1:
        raise SystemExit("Trials and calibration period must be positive")
    harness = load_harness()
    # Share the original driver and kernel source. Names distinguish the
    # otherwise identical objects, and the forced-VF option is the only
    # per-variant LLVM setting.
    args.march = "x86-64-v3"
    args.kernel = ["count"]
    args.short_blame_calls = 0
    args.no_prefixes = False
    args.reverse_link_order = False
    tools = args.tools.resolve()
    affinity = ["taskset", "-c", str(args.cpu)]
    patch = (args.inputs / "git-t4100-apply3.patch").resolve()
    diff = (args.git_src / "diff.c").resolve()
    twitter = (args.inputs / "twitter.json").resolve()
    corpora = [patch, diff, twitter]
    lib = args.lib.resolve()
    library = (lib / "libLLVM.so.24.0").resolve(strict=True)
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = f"{lib}:{env.get('LD_LIBRARY_PATH', '')}"

    with TemporaryDirectory(prefix="count-probe-") as temporary:
        build = Path(temporary)
        git, _ = harness.prepare_git(args, args.inputs.resolve(), build)
        (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
        objects, stats = build_variants(args, harness, build, tools, affinity, env)
        driver = harness.build_driver(args, tools, affinity, build, list(VARIANTS),
                                      objects, corpora, args.trials)
        cases = [case for case in harness.summarize(build / "timing.tsv", list(VARIANTS))
                 if case["reference"] == "normal"]
        timing = (build / "timing.tsv").read_text()
        report = {
            "llvm_dso_sha256": harness.sha256(library),
            "kernel_source_sha256": harness.sha256(BENCH / "kernels.c"),
            "git_archive_sha256": git["archive_sha256"],
            "cpu": args.cpu,
            "march": args.march,
            "trials": args.trials,
            "calibration_ms": args.period_ms,
            "oracle_calls": driver["oracle_calls"],
            "inputs": {
                path.name: {"bytes": path.stat().st_size, "sha256": harness.sha256(path)}
                for path in corpora
            },
            "variants": stats,
            "cases": cases,
        }

    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")
    (args.output / "timing.tsv").write_text(timing)
    print(f"oracle_calls={driver['oracle_calls']}; comparative cases={len(cases)}")


if __name__ == "__main__":
    main()
