#!/usr/bin/env python3
"""Verify the compiled Git count's tiny ladder and test both guard-page edges."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / "flag-bench" / "kernels.c"
GIT = runpy.run_path(str(SOURCE.with_name("run.py")))
SSA = r"%[-.\w]+"
VERIFY = ["-verify-each", "-vplan-verify-each", "-verify-dom-info", "-verify-loop-info",
          "-verify-scev"]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def run(command, env):
    completed = subprocess.run(command, env=env, text=True, capture_output=True)
    if completed.returncode:
        raise RuntimeError(
            f"{Path(command[0]).name} exited with status {completed.returncode}: "
            f"{completed.stderr.strip()}"
        )
    return completed


def function(ir):
    match = re.search(r"^define [^@\n]*\bi64 @probe_count\([^\n]+\{\n(.*?)^}", ir, re.M | re.S)
    require(match, "missing the native Git count")
    return match[0]


def inspect(ir, *, optimized):
    body = function(ir)
    spelling = body.splitlines()[0]
    arguments = re.search(r"@probe_count\(([^,]+),\s*([^,]+),", spelling).groups()
    source, length = (re.search(rf"({SSA})$", parameter)[1] for parameter in arguments)
    blocks = {"entry": []}
    current = blocks["entry"]
    for line in body.splitlines()[1:-1]:
        if label := re.match(r"^([-.\w]+):", line):
            current = blocks.setdefault(label[1], [])
        elif line.startswith("  ") and not line.lstrip().startswith(";"):
            current.append(re.sub(r", ![-.\w]+ !\d+.*$", "", line.strip()))
    values = dict(line.split(" = ", 1) for lines in blocks.values()
                  for line in lines if line.startswith("%") and " = " in line)

    def split(block, predicate, number):
        branch = re.fullmatch(rf"br i1 ({SSA}), label %([-.\w]+), label %([-.\w]+)",
                              blocks[block][-1])
        require(branch and values.get(branch[1]) == f"icmp {predicate} i64 {length}, {number}",
                f"expected a guarded comparison with length {number}")
        return branch[2], branch[3]

    tiny, vector = split("entry", "ult", 4)
    zero_exit, step = split(tiny, "eq", 0)
    require(not any("load" in line for line in blocks[tiny]), "zero path reads an input byte")
    acc = "0"
    exits = []
    incoming = []
    for offset in range(3):
        # Follow the actual control flow and verify data addresses and count
        # def-use chains instead of relying on generated block names.
        definitions = [(line.split(" = ", 1)) for line in blocks[step][:-1]]
        require(all(len(pair) == 2 for pair in definitions), "unexpected operation in tiny step")
        definitions = iter(definitions)

        def take(pattern):
            name, definition = next(definitions, ("", ""))
            require(re.fullmatch(pattern, definition),
                    f"tiny step {offset + 1}: unexpected instruction {definition!r}")
            return name

        ptr = source if optimized and offset == 0 else take(
            rf"getelementptr inbounds(?: nuw)? i8, ptr {source}, i64 {offset}"
        )
        byte = take(rf"load i8, ptr {ptr}, align 1")
        index = take(rf"zext i8 {byte} to i64")
        table = take(rf"getelementptr inbounds(?: nuw)? i8, ptr @probe_table, i64 {index}")
        flags = take(rf"load i8, ptr {table}, align 1")
        masked = take(rf"and i8 {flags}, 6")
        predicate = take(rf"icmp ne i8 {masked}, 0")
        contribution = take(rf"zext i1 {predicate} to i64")
        acc = contribution if optimized and offset == 0 else take(
            rf"add(?: nuw)?(?: nsw)? i64 {acc}, {contribution}"
        )
        incoming.append(f"[ {acc}, %{step} ]")
        if offset < 2:
            take(rf"icmp eq i64 {length}, {offset + 1}")
            finish, step = split(step, "eq", offset + 1)
        else:
            branch = re.fullmatch(r"br label %([-.\w]+)", blocks[step][-1])
            require(branch, "third byte must exit the scalar ladder")
            finish = branch[1]
        exits.append(finish)
        require(next(definitions, None) is None, "unexpected extra operation in the tiny ladder")
    require(len(set(exits)) == 1, "tiny results do not share the scalar exit")
    require(any(line.startswith(("%",)) and " = phi i64 " in line and
                all(pair in line for pair in incoming) for line in blocks[exits[0]]),
            "the scalar exit must receive all three counts")
    require(any("ret i64" in line for line in blocks[zero_exit]),
            "the zero-length path must return without entering the ladder")
    require(vector != tiny and all(any(f"load <{lanes} x i8>" in line for line in blocks[block])
                                    for block, lanes in (
                                        ("vector.body", 16), ("vec.epilog.vector.body", 4))),
            "unexpected main or vector cleanup plan")
    return {"entry_threshold": 4, "step_byte_offsets": [0, 1, 2], "main_vf": 16,
            "vector_cleanup_vf": 4, "count_ir_sha256": hashlib.sha256(body.encode()).hexdigest()}


def symbol_text(tools, build, obj, env):
    names = run([tools / "llvm-nm", "--format=posix", "--print-size", obj], env).stdout
    symbol = re.search(r"^probe_count T ([0-9a-f]+) ([0-9a-f]+)$", names, re.M)
    require(symbol, "missing the compiled Git count symbol")
    start, size = (int(field, 16) for field in symbol.groups())
    section = build / "text.bin"
    run([tools / "llvm-objcopy", f"--dump-section=.text={section}", obj, build / "dump.o"], env)
    code = section.read_bytes()[start:start + size]
    require(size and len(code) == size, "the count symbol lies outside the object text section")
    return code


def verify(args, build, env):
    git, _ = GIT["prepare_git"](args, args.inputs, build)
    (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
    tools = args.tools
    clang = [tools / "clang", "-std=c11", "-O3", "-march=x86-64-v3",
             "-I", build, "-I", args.inputs, "-DVARIANT=probe", SOURCE]
    raw = build / "raw.ll"
    emit = ["-Xclang", "-disable-llvm-passes", "-S", "-emit-llvm"]
    run(clang + emit + ["-o", raw], env)
    optimized = build / "optimized.ll"
    opt = [tools / "opt", "-passes=default<O3>", *VERIFY, "-S"]
    plan = run([tools / "opt", "-passes=default<O3>", *VERIFY,
                "-print-after=loop-vectorize", "-filter-print-funcs=probe_count",
                "-disable-output", raw], env).stderr
    run(opt + [raw, "-o", optimized], env)
    plan_results = {
        "after_vectorization": inspect(plan, optimized=False),
        "after_default_o3": inspect(optimized.read_text(), optimized=True),
    }
    disabled = build / "no-popcnt.ll"
    run(clang + ["-mno-popcnt"] + emit + ["-o", raw], env)
    run(opt + [raw, "-o", disabled], env)
    require("scalar.tiny" not in function(disabled.read_text()), "tiny path selected without POPCNT")

    native = build / "native.o"
    replay = build / "replay.o"
    run(clang + ["-c", "-o", native], env)
    run([tools / "llc", "-O3", "-relocation-model=pic", "-filetype=obj", optimized, "-o", replay], env)
    native_text = symbol_text(tools, build, native, env)
    require(native_text == symbol_text(tools, build, replay, env),
            "direct Clang count differs from the IR replay")
    driver = build / "verify"
    run([tools / "clang", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
         "-fno-vectorize", "-fno-slp-vectorize", "-Wl,--gc-sections",
         HERE / "verify.c", native, "-o", driver], env)
    runtime = json.loads(run([driver], env).stdout)
    return {
        "candidate_llvm_sha256": GIT["sha256"](args.lib / "libLLVM.so.24.0"),
        "kernel_source_sha256": GIT["sha256"](SOURCE),
        "oracle_source_sha256": GIT["sha256"](HERE / "verify.c"),
        "git": git, "cpu": args.cpu, "march": "x86-64-v3", "plan_verification": plan_results,
        "analysis_verifiers": VERIFY, "rejected_without_popcnt": True,
        "native_count_bytes": len(native_text), "native_count_sha256": hashlib.sha256(native_text).hexdigest(),
        "native_matches_replay": True, "runtime": runtime,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "lib", "inputs", "git-src", "git-archive", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--cpu", type=int, required=True)
    args = parser.parse_args()
    if args.cpu not in os.sched_getaffinity(0):
        parser.error(f"CPU {args.cpu} is outside this process's affinity")
    os.sched_setaffinity(0, {args.cpu})
    lib = args.lib.resolve()
    env = os.environ | {"LD_LIBRARY_PATH": str(lib) + os.pathsep + os.environ.get("LD_LIBRARY_PATH", "")}
    for name in ("clang", "opt", "llc"):
        libraries = run(["ldd", args.tools / name], env).stdout
        match = re.search(r"^\s*libLLVM\.so\.24\.0\s+=>\s+(\S+)", libraries, re.M)
        require(match and Path(match[1]).resolve() == (lib / "libLLVM.so.24.0").resolve(),
                f"{name} has not loaded the selected candidate library")
    with TemporaryDirectory(prefix="tiny-count-verify-") as directory:
        results = verify(args, Path(directory), env)
    args.output.write_text(json.dumps(results, indent=2) + "\n")
    print(f"Verified {results['runtime']['oracle_calls']:,} guarded cases")


if __name__ == "__main__":
    main()
