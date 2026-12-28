#!/usr/bin/env python3
"""Probe scalar fallback unrolling using the original late-profile scan driver."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import subprocess

FUNCTIONS = ("git_blank_bounded", "jsonb_text_bounded")
FACTORS = {"unroll2": 2, "unroll4": 4}
VARIANTS = ("upstream", "default", *FACTORS)


def run(env, *args, input_text=None):
    result = subprocess.run(args, input=input_text, text=True, capture_output=True, env=env)
    if result.returncode:
        raise RuntimeError(f"{args[0]} exited {result.returncode}\n{result.stderr}")
    return result


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def use_library(path):
    return dict(os.environ, LD_LIBRARY_PATH=str(path.resolve()) + ":" + os.environ.get("LD_LIBRARY_PATH", ""))


def function_module(dump, function):
    return re.search(
        rf"^; \*\*\* IR Dump After LoopVectorizePass on {function} \*\*\*\n"
        r"(.*?)(?=^; \*\*\* IR Dump|\Z)", dump, re.M | re.S
    ).group(1)


def forced_fallback_unroll(module, function, factor):
    body = re.search(rf"^define [^\n]* @{function}\(.*?^\}}", module, re.M | re.S).group()
    ids = re.findall(r"^\s*br i1 [^\n]*!prof !\d+, !llvm.loop !(\d+)", body, re.M)
    if len(ids) != 1:
        raise ValueError(f"{function}: cannot identify a unique profiled scalar latch")
    disable = re.search(r'^!(\d+) = !\{!"llvm\.loop\.unroll\.runtime\.disable"\}$', module, re.M)[1]
    loop = re.search(rf"^!{ids[0]} = distinct !\{{[^\n]*\}}$", module, re.M)
    new_id = max(map(int, re.findall(r"^!(\d+) = ", module, re.M))) + 1
    replaced, changes = re.subn(rf", !{disable}(?=[,}}])", f", !{new_id}", loop[0])
    if changes != 1:
        raise ValueError(f"{function}: expected one fallback runtime-unroll marker")
    return (module[:loop.start()] + replaced + module[loop.end():] +
            f'\n!{new_id} = !{{!"llvm.loop.unroll.count", i32 {factor}}}\n')


def disassemble(env, binary):
    # The common object also contains local copies with the same names.
    # Disassemble only the exported implementations reached by the driver.
    symbols = run(env, "llvm-nm", "-S", "--defined-only", "--extern-only", binary).stdout
    parts = []
    for fn in FUNCTIONS:
        start, size = (int(n, 16) for n in re.search(
            rf"^([0-9a-f]+) ([0-9a-f]+) T {fn}$", symbols, re.M).groups())
        parts.append(run(
            env, "llvm-objdump", "--disassemble", f"--start-address={start}",
            f"--stop-address={start + size}", "--no-show-raw-insn",
            "--x86-asm-syntax=intel", binary
        ).stdout)
    return "\n".join(parts)


def build(args, timing):
    out = args.output
    source = args.early / "src/kernels.c"
    profile = args.early / "x86-64-v3/profiles/late-ir/merged.profdata"
    driver = args.early / "x86-64-v3/scan.driver.o"
    complete = args.tip_bench / "x86-64-v3"
    existing = complete / "candidate-late-ir.scan.o"
    envs = {"upstream": use_library(args.upstream_lib), "default": use_library(args.tip_lib)}
    codegen = envs["upstream"]
    default = envs["default"]
    dumps = {}
    for name, env in envs.items():
        dumps[name] = run(
            env, "clang", "-O3", "-march=x86-64-v3", "-gline-tables-only",
            "-fno-discard-value-names", "-fno-pic", "-fno-pie", "-DNDEBUG",
            f"-fprofile-use={profile}", "-mllvm", f"-filter-print-funcs={','.join(FUNCTIONS)}",
            "-mllvm", "-print-after=loop-vectorize", "-mllvm", "-print-module-scope",
            "-S", "-emit-llvm", source, "-o", out / f"{name}.whole.ll",
        ).stderr
        (out / f"{name}.dump").write_text(dumps[name])

    common = out / "common.o"
    run(default, "llvm-objcopy", *(f"--localize-symbol={fn}" for fn in FUNCTIONS), existing, common)
    metadata = {
        "profile_sha256": digest(profile),
        "driver_sha256": digest(driver),
        "common_sha256": digest(common),
        "candidate_lib_sha256": digest(args.tip_lib / "libLLVM.so.24.0"),
        "upstream_lib_sha256": digest(args.upstream_lib / "libLLVM.so.24.0"),
        "build": {},
    }
    for variant in VARIANTS:
        original = variant if variant in envs else "default"
        env = envs[original]
        pipeline = run(env, "opt", "-passes=default<O3>", "-print-pipeline-passes",
                       "-disable-output", input_text='target triple = "x86_64-unknown-linux-gnu"\n').stdout.strip()
        suffix = "function(" + re.split(r"loop-vectorize<[^>]+>,", pipeline, maxsplit=1)[1]
        objects, unroll = [], {}
        for fn in FUNCTIONS:
            module = function_module(dumps[original], fn)
            if variant in FACTORS:
                module = forced_fallback_unroll(module, fn, FACTORS[variant])
            stem = out / f"{variant}.{fn}"
            plain, bitcode, opt, obj = (Path(str(stem) + ext) for ext in (".ll", ".bc", ".opt.ll", ".o"))
            plain.write_text(module)
            run(env, "llvm-extract", "--keep-const-init", f"--func={fn}", plain, "-o", bitcode)
            remarks = run(env, "opt", f"-passes={suffix}", "-verify-each", "-pass-remarks=loop-unroll",
                          bitcode, "-S", "-o", opt).stderr
            (out / f"{variant}.{fn}.remarks").write_text(remarks)
            unroll[fn] = list(map(int, re.findall(r"unrolled loop by a factor of (\d+)", remarks)))
            run(codegen, "llc", "-O3", "-verify-machineinstrs", "-relocation-model=static",
                "-filetype=obj", opt, "-o", obj)
            run(codegen, "llvm-objcopy", "--localize-symbol=sane_ctype", "--localize-symbol=jsonIsOk", obj)
            objects.append(obj)

        combined = out / f"{variant}.scan.o"
        binary = out / f"{variant}.scan"
        run(codegen, "ld", "-r", *objects, common, "-o", combined)
        run(codegen, "clang", "-no-pie", combined, driver, "-o", binary)
        asm = disassemble(codegen, binary)
        (out / f"{variant}.asm").write_text(asm)
        metadata["build"][variant] = {
            "binary_sha256": digest(binary),
            "object_sha256": digest(combined),
            "reported_unroll_factors": unroll,
            "text_bytes": {fn: timing["sizes"](binary)["function_sizes"][fn] for fn in FUNCTIONS},
        }
    for variant, full_name in (("upstream", "upstream"), ("default", "candidate")):
        full = complete / f"{full_name}-late-ir.scan"
        metadata["build"][variant]["complete_binary_sha256"] = digest(full)
        metadata["build"][variant]["complete_text_bytes"] = {fn: timing["sizes"](full)["function_sizes"][fn] for fn in FUNCTIONS}
    return metadata


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("early", "records", "tip_bench", "tip_lib", "upstream_lib", "output", "report"):
        parser.add_argument(field, type=Path)
    parser.add_argument("--cpu", type=int, default=3)
    parser.add_argument("--pairs", type=int, default=7)
    parser.add_argument("--target-ms", type=int, default=45)
    parser.add_argument("--cross-check", action="store_true",
                        help="reuse the probe binaries and include the complete builds at 31 and 4096 bytes")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    os.sched_setaffinity(0, {args.cpu})
    timing = runpy.run_path(str(Path(__file__).resolve().parents[1] / "early-bench/run.py"))
    if args.cross_check:
        variants = ("upstream_full", "default_full", "default", *FACTORS)
        bins = {v: args.output / f"{v}.scan" for v in VARIANTS if v != "upstream"}
        complete = args.tip_bench / "x86-64-v3"
        bins.update(upstream_full=complete / "upstream-late-ir.scan",
                    default_full=complete / "candidate-late-ir.scan")
        report = {"build": {v: timing["sizes"](bins[v]) for v in variants}}
        comparisons = (("default", "default_full"), ("unroll2", "default"),
                       ("unroll4", "default"), ("unroll2", "upstream_full"),
                       ("unroll4", "upstream_full"), ("unroll2", "default_full"),
                       ("unroll4", "default_full"))
        lengths = (31, 4096)
    else:
        variants = VARIANTS
        report = build(args, timing)
        bins = {v: args.output / f"{v}.scan" for v in variants}
        comparisons = (("default", "upstream"), ("unroll2", "default"), ("unroll4", "default"),
                       ("unroll2", "upstream"), ("unroll4", "upstream"))
        lengths = (31, 32, 33, 4096)
    report.update(cpu=timing["cpu_model"](), affinity=sorted(os.sched_getaffinity(0)),
                  pairs=args.pairs, target_ms=args.target_ms, cases=[])
    print(json.dumps(report["build"], indent=2), flush=True)
    for kernel in ("git", "json"):
        for length in lengths:
            for hit in ("last", "none"):
                tag = "long" if length == 4096 else f"n{length}"
                records = args.records / f"{kernel}-{tag}-{hit}.records"
                operation = f"{kernel}-bounded"
                iterations = timing["calibrate"](bins["default"], operation, records, args.target_ms * 1_000_000)
                pairs = []
                for rep in range(args.pairs):
                    shift = (len(report["cases"]) + rep) % len(variants)
                    order = variants[shift:] + variants[:shift]
                    if rep % 2:
                        order = order[::-1]
                    stats = {v: timing["measure"](bins[v], operation, records, iterations) for v in order}
                    for key in ("digest", "timed_digest"):
                        if len({stat[key] for stat in stats.values()}) != 1:
                            raise RuntimeError(f"{kernel} {length} {hit}: mismatching {key}")
                    pairs.append({"order": order, **stats})
                stats = {f"{after}_vs_{before}": timing["paired_stats"](pairs, before, after)
                         for after, before in comparisons}
                report["cases"].append({
                    "operation": operation, "length": length, "hit": hit,
                    "record_sha256": digest(records), "iterations": iterations,
                    "summary": stats, "pairs": pairs,
                })
                args.report.write_text(json.dumps(report, indent=2) + "\n")
                print(kernel, length, hit, *(round(s["cpu_speedup"], 3) for s in stats.values()), flush=True)


if __name__ == "__main__":
    main()
