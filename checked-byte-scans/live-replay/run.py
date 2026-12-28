#!/usr/bin/env python3
"""Replay standalone LLVM optimization and code generation for the Git kernels."""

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
KERNEL_SOURCE = HERE.parent / "flag-bench" / "kernels.c"
KERNELS = ("alnum", "nonalnum", "count", "filter", "digit", "blame")


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "inputs", "git-src", "git-archive", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--bin", type=Path, help="directory containing the selected opt and llc")
    parser.add_argument("--reference", type=Path, help="existing eight-bench results.json")
    parser.add_argument("--replay-reference", type=Path, help="earlier replay results.json")
    parser.add_argument("--variant", metavar="NAME=LIBDIR", action="append", required=True)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--passes", default="default<O3>")
    parser.add_argument("--opt-arg", action="append", default=[])
    parser.add_argument("--llc-arg", action="append", default=[])
    parser.add_argument("--clang-control", action="store_true",
                        help="also compile directly with distro Clang and the selected libraries")
    parser.add_argument("--require-match", action="store_true",
                        help="exit nonzero when a recorded benchmark hash or size differs")
    args = parser.parse_args()
    args.tools = args.tools.resolve()
    args.bin = args.bin.resolve() if args.bin else args.tools
    if args.clang_control and args.bin != args.tools:
        parser.error("direct Clang controls require opt and llc from the distro tools directory")
    if args.require_match and args.reference is None:
        parser.error("--require-match needs --reference")
    variants = {}
    for item in args.variant:
        name, separator, directory = item.partition("=")
        if name in variants or not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", name) or not directory:
            parser.error("variants need unique names and library directories")
        if not separator:
            parser.error("variants must be written as NAME=LIBDIR")
        variants[name] = Path(directory).resolve(strict=True)
    args.variant = variants
    return args


def load_harness():
    sys.dont_write_bytecode = True
    path = HERE.parent / "flag-bench" / "run.py"
    spec = importlib.util.spec_from_file_location("flag_bench", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def ld_environment(directory):
    search = [str(directory)]
    if inherited := os.environ.get("LD_LIBRARY_PATH"):
        search.append(inherited)
    return os.environ | {"LD_LIBRARY_PATH": os.pathsep.join(search)}


def loaded_library(tool, env, directory):
    dependencies = subprocess.check_output(["ldd", str(tool)], env=env, text=True)
    mappings = re.findall(r"^\s*(libLLVM\.so\.24\.0(?:git)?)\s+=>\s+(\S+)", dependencies, re.M)
    if len(mappings) != 1:
        raise ValueError(f"cannot identify a single shared LLVM library for {tool}:\n{dependencies}")
    soname, loaded = mappings[0]
    expected = (directory / soname).resolve()
    if Path(loaded).resolve() != expected or not expected.is_file():
        raise ValueError(f"{tool} needs {soname} from {directory}, but ldd resolved {loaded}")
    return expected


def run(command, env):
    subprocess.run(list(map(str, command)), env=env, check=True)


def object_symbols(tools, name, obj, work, env):
    section = work / "dump.text"
    section.unlink(missing_ok=True)
    run([tools / "llvm-objcopy", f"--dump-section=.text={section}", obj, work / "dump.o"], env)
    code = section.read_bytes()
    output = subprocess.check_output(
        [tools / "llvm-nm", "--format=posix", "--print-size", obj], env=env, text=True,
    )
    symbols = {}
    for line in output.splitlines():
        symbol = line.split()
        if len(symbol) == 4 and symbol[1] == "T":
            symbols[symbol[0]] = tuple(int(field, 16) for field in symbol[2:])
    kernels = {}
    for kernel in KERNELS:
        start, size = symbols[f"{name}_{kernel}"]
        body = code[start:start + size]
        if not size or len(body) != size:
            raise ValueError(f"{name}_{kernel} is outside the {obj} .text section")
        kernels[kernel] = dict(bytes=size, text_sha256=hashlib.sha256(body).hexdigest())
    return kernels, len(code)


def compare(kernels, expected):
    matches = {}
    for kernel, reference in expected.items():
        if kernel in kernels and "text_sha256" in reference:
            observed = kernels[kernel]
            matches[kernel] = dict(
                matches=all(observed[key] == reference[key] for key in ("text_sha256", "bytes")),
                reference_bytes=reference["bytes"], reference_text_sha256=reference["text_sha256"],
            )
    return matches


def replay(args, scratch, harness):
    source_sha256 = harness.sha256(KERNEL_SOURCE)
    benchmark = json.loads(args.reference.read_text()) if args.reference else {}
    if benchmark and (
        benchmark["march"] != args.march or benchmark["kernel_source_sha256"] != source_sha256
    ):
        raise ValueError("benchmark target or kernel source differs from this replay")
    prior = json.loads(args.replay_reference.read_text()) if args.replay_reference else {}
    if prior and (prior["march"] != args.march or prior["kernel_source_sha256"] != source_sha256):
        raise ValueError("earlier replay target or kernel source differs from this replay")

    git, _ = harness.prepare_git(args, args.inputs, scratch)
    if benchmark and benchmark["git"] != git:
        raise ValueError("benchmark Git archive or fixture hashes differ from this replay")
    (scratch / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
    frontend_env = ld_environment(args.tools.parent / "lib")

    args.output.mkdir(parents=True, exist_ok=True)
    result = dict(
        march=args.march, passes=args.passes, kernel_source_sha256=source_sha256, git=git,
        clang=str(args.tools / "clang"), opt=str(args.bin / "opt"), llc=str(args.bin / "llc"),
        opt_args=args.opt_arg, llc_args=["-O3", "-relocation-model=pic", *args.llc_arg],
        reference=str(args.reference) if args.reference else None, variants={},
    )
    strict_success = True
    for name, libdir in args.variant.items():
        directory = args.output / name
        directory.mkdir(exist_ok=True)
        env = ld_environment(libdir)
        optimizer = args.bin / "opt"
        codegen = args.bin / "llc"
        library = loaded_library(optimizer, env, libdir)
        if loaded_library(codegen, env, libdir) != library:
            raise ValueError(f"opt and llc resolve different LLVM libraries for {name}")
        common = [args.tools / "clang", "-std=c11", "-O3", f"-march={args.march}",
                  "-I", scratch, "-I", args.inputs, f"-DVARIANT={name}", KERNEL_SOURCE]
        raw = directory / "raw.ll"
        optimized = directory / "optimized.ll"
        obj = directory / "replay.o"
        run(common + ["-Xclang", "-disable-llvm-passes", "-S", "-emit-llvm", "-o", raw], frontend_env)
        run([optimizer, f"-passes={args.passes}", *args.opt_arg, "-S", raw, "-o", optimized], env)
        run([codegen, *result["llc_args"], "-filetype=obj", optimized, "-o", obj], env)

        kernels, text_size = object_symbols(args.tools, name, obj, scratch, frontend_env)
        benchmark_variant = benchmark.get("variants", {}).get(name, {})
        match = compare(kernels, {key: benchmark_variant[key] for key in ("count", "blame")
                                  if key in benchmark_variant})
        strict_success &= set(match) == {"count", "blame"} and all(
            item["matches"] for item in match.values()
        )
        previous_kernels = prior.get("variants", {}).get(name, {}).get("kernels", {})
        record = dict(
            soname=library.name, library=str(library), dso_sha256=harness.sha256(library),
            text_section_bytes=text_size, kernels=kernels, benchmark_comparison=match,
            replay_comparison=compare(kernels, previous_kernels),
        )
        if args.clang_control:
            direct = directory / "direct.o"
            run(common + ["-c", "-o", direct], env)
            control, control_text = object_symbols(args.tools, name, direct, scratch, frontend_env)
            record.update(clang_control=dict(text_section_bytes=control_text, kernels=control),
                          clang_comparison=compare(kernels, control))
        result["variants"][name] = record

    (args.output / "results.json").write_text(json.dumps(result, indent=2) + "\n")
    for name, record in result["variants"].items():
        summaries = []
        for key in ("benchmark_comparison", "clang_comparison", "replay_comparison"):
            matches = record.get(key, {})
            if matches:
                changed = [kernel for kernel, diff in matches.items() if not diff["matches"]]
                outcome = f"differs in {', '.join(changed)}" if changed else "all match"
                summaries.append(f"{key.removesuffix('_comparison')} {outcome}")
        print(f"{name}: " + ", ".join(summaries or ["hashes recorded"]))
    return int(args.require_match and not strict_success)


if __name__ == "__main__":
    args = arguments()
    with TemporaryDirectory(prefix="llvm-live-replay-") as directory:
        raise SystemExit(replay(args, Path(directory), load_harness()))
