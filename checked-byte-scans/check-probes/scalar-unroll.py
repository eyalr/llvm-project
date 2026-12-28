#!/usr/bin/env python3
"""Measure the effect of allowing runtime unrolling on the scalar fallback."""

import argparse
import json
import os
from pathlib import Path
import re
import subprocess


FUNCTIONS = ("git_blank_bounded", "jsonb_text_bounded")


def run(env, *args, input_text=None):
    result = subprocess.run(
        args, input=input_text, text=True, capture_output=True, env=env
    )
    if result.returncode:
        raise SystemExit(result.stderr)
    return result


def enable_scalar_unroll(module, function):
    body = re.search(
        rf"^define [^\n]* @{function}\(.*?^\}}", module, re.M | re.S
    ).group()
    # These profiles preserve weights on the scalar latch only.
    candidates = re.findall(
        r"^\s*br i1 [^\n]*!prof !\d+, !llvm.loop !(\d+)", body, re.M
    )
    if len(candidates) != 1:
        raise SystemExit(f"{function}: cannot identify a unique profiled scalar latch")
    loop_id = candidates[0]
    disable = re.search(
        r'^!(\d+) = !\{!"llvm\.loop\.unroll\.runtime\.disable"\}$', module, re.M
    ).group(1)
    loop_line = re.search(rf"^!{loop_id} = distinct !\{{[^\n]*\}}$", module, re.M)
    replaced, changes = re.subn(rf", !{disable}(?=[,}}])", "", loop_line.group())
    if changes != 1:
        raise SystemExit(f"{function}: expected one runtime-unroll disable marker")
    return module[:loop_line.start()] + replaced + module[loop_line.end():]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler_lib", type=Path)
    parser.add_argument("kernels", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if not (args.compiler_lib / "libLLVM.so.24.0").is_file():
        parser.error("compiler_lib must contain the LLVM 24 shared library")
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.pathsep.join(
        filter(None, (str(args.compiler_lib.resolve()), env.get("LD_LIBRARY_PATH")))
    )
    args.output.mkdir(parents=True, exist_ok=True)

    dump = run(
        env, "clang", "-O3", "-march=x86-64-v3", "-gline-tables-only",
        "-fno-pic", "-fno-pie", "-DNDEBUG", f"-fprofile-use={args.profile}",
        "-mllvm", f"-filter-print-funcs={','.join(FUNCTIONS)}",
        "-mllvm", "-print-after=loop-vectorize", "-mllvm", "-print-module-scope",
        "-S", "-emit-llvm", args.kernels, "-o", args.output / "whole.ll",
    ).stderr
    pipeline = run(
        env, "opt", "-passes=default<O3>", "-print-pipeline-passes",
        "-disable-output", input_text='target triple = "x86_64-unknown-linux-gnu"\n',
    ).stdout.strip()
    suffix = "function(" + re.split(r"loop-vectorize<[^>]+>,", pipeline, maxsplit=1)[1]

    results = {}
    for function in FUNCTIONS:
        module = re.search(
            rf"^; \*\*\* IR Dump After LoopVectorizePass on {function} \*\*\*\n"
            rf"(.*?)(?=^; \*\*\* IR Dump|\Z)", dump, re.M | re.S
        ).group(1)
        results[function] = {}
        for variant, source in (
            ("original", module), ("allow_unroll", enable_scalar_unroll(module, function))
        ):
            name = f"{function}.{variant}"
            ir = args.output / f"{name}.ll"
            ir.write_text(source)
            extracted = args.output / f"{name}.bc"
            run(env, "llvm-extract", "--keep-const-init", f"--func={function}",
                ir, "-o", extracted)
            optimized = args.output / f"{name}.opt.ll"
            remarks = run(
                env, "opt", f"-passes={suffix}", "-verify-each",
                "-pass-remarks=loop-unroll", extracted, "-S", "-o", optimized,
            ).stderr
            obj = args.output / f"{name}.o"
            run(env, "llc", "-O3", "-relocation-model=static", "-filetype=obj",
                optimized, "-o", obj)
            symbols = run(env, "llvm-nm", "-S", "--defined-only", obj).stdout
            size = re.search(rf"^[0-9a-f]+ ([0-9a-f]+) T {function}$", symbols, re.M)
            factors = re.findall(r"unrolled loop by a factor of (\d+)", remarks)
            results[function][variant] = {
                "text_bytes": int(size.group(1), 16),
                "runtime_unroll_factors": [int(factor) for factor in factors],
            }

    report = json.dumps(results, indent=2) + "\n"
    (args.output / "results.json").write_text(report)
    print(report, end="")


if __name__ == "__main__":
    main()
