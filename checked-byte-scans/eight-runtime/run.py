#!/usr/bin/env python3
"""Verify automatic byte-count vectorization and execute a scalar oracle."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent

# The driver describes membership independently of these flag initializers.
KERNELS = {
    "count_zero": ("ascii", 0x06, "ne", False, True),
    "count_seeded": ("ascii", 0x06, "ne", False, False),
    "count_reversed": ("ascii", 0x06, "ne", True, False),
    "count_negated": ("ascii", 0x06, "eq", True, False),
    "count_custom": ("custom", 0x60, "ne", False, False),
    "count_custom_negated": ("custom", 0x60, "eq", True, False),
    "count_irregular": ("irregular", 0x03, "ne", False, False),
}

TARGETS = {
    "x86_64_haswell": ("x86_64-unknown-linux-gnu", "haswell", 62),
    "x86_64_baseline": ("x86_64-unknown-linux-gnu", "x86-64", 62),
    "aarch64_baseline": ("aarch64-unknown-linux-gnu", "generic", 183),
}


def write_fixture():
    ascii_flags = [0x80 if byte & 0x80 else byte & 0x10 for byte in range(256)]
    custom_flags = [byte & 0x05 for byte in range(256)]
    irregular_flags = [byte % 4 for byte in range(256)]
    for start, end, bit in [(48, 58, 2), (65, 91, 4), (97, 123, 4)]:
        for byte in range(start, end):
            ascii_flags[byte] |= bit
    for start, end, bit in [(3, 10, 0x20), (61, 84, 0x40), (199, 225, 0x60)]:
        for byte in range(start, end):
            custom_flags[byte] |= bit

    tables = {"ascii": ascii_flags, "custom": custom_flags, "irregular": irregular_flags}
    parts = ['source_filename = "byte-count-fixture.ll"']
    for name, values in tables.items():
        contents = "".join(f"\\{value:02X}" for value in values)
        parts.append(f'@{name} = internal constant [256 x i8] c"{contents}"')
    for name, (table, mask, predicate, reversed_ops, zero) in KERNELS.items():
        start = "0" if zero else "%seed"
        mask_args = f"{mask}, %flags" if reversed_ops else f"%flags, {mask}"
        compare_args = "0, %masked" if reversed_ops else "%masked, 0"
        add_args = "%bit, %count" if reversed_ops else "%count, %bit"
        parts.append(f"""
define i64 @{name}(ptr readonly %src, i64 %n, i64 %seed) {{
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ {start}, %entry ], [ %updated, %loop ]
  %input = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %input, align 1
  %index = zext i8 %byte to i64
  %address = getelementptr inbounds [256 x i8], ptr @{table}, i64 0, i64 %index
  %flags = load i8, ptr %address, align 1
  %masked = and i8 {mask_args}
  %class = icmp {predicate} i8 {compare_args}
  %bit = zext i1 %class to i64
  %updated = add i64 {add_args}
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ {start}, %entry ], [ %updated, %loop ]
  ret i64 %result
}}
""")
    return "\n".join(parts)


def block_body(function, block):
    match = re.search(
        rf"^{re.escape(block)}:[^\n]*\n(.*?)(?=^[-\w.]+:)",
        function, re.M | re.S,
    )
    return match[1] if match else ""


def accumulator_width(block):
    match = re.search(r"\bphi <(\d+) x i64>", block)
    return int(match[1]) if match else None


def inspect_functions(ir):
    result = {}
    for name, (table, *_options) in KERNELS.items():
        match = re.search(rf"^define [^@\n]*\bi64 @{name}\(.*?^}}", ir, re.M | re.S)
        if match is None:
            raise ValueError(f"Missing function {name}")
        function = match[0]
        loop = block_body(function, "vector.body")
        epilogue = block_body(function, "vec.epilog.vector.body")
        result[name] = {
            "main_vf": accumulator_width(loop),
            "epilogue_vf": accumulator_width(epilogue),
            "main_byte_loads": [int(n) for n in re.findall(r"\bload <(\d+) x i8>", loop)],
            "main_table_lookup": bool(re.search(rf"@{table}\b", loop)),
        }
    return result


def run_command(argv, env, *, data=None):
    return subprocess.run(
        argv, env=env, input=data, text=True, check=True, capture_output=True
    ).stdout


def check_target(tools, env, build, target_name, fixture):
    triple, cpu, machine = TARGETS[target_name]
    ir = run_command([
        tools / "opt", "-passes=loop-vectorize", f"-mtriple={triple}", f"-mcpu={cpu}",
        "-verify-each", "-vplan-verify-each", "-S", "-",
    ], env, data=fixture)
    details = inspect_functions(ir)
    obj = build / f"{target_name}.o"
    run_command([
        tools / "llc", "-O=3", f"-mtriple={triple}", f"-mcpu={cpu}",
        "-relocation-model=pic", "-filetype=obj", "-o", obj, "-",
    ], env, data=ir)
    with obj.open("rb") as stream:
        header = stream.read(20)
    if header[:6] != b"\x7fELF\x02\x01" or int.from_bytes(header[18:20], "little") != machine:
        raise ValueError(f"Unexpected object architecture for {target_name}")
    return {
        "triple": triple,
        "cpu": cpu,
        "elf_machine": machine,
        "functions": details,
    }, obj


def verify_native_plan(details):
    for name, result in details.items():
        if name == "count_irregular":
            if result["main_vf"] == 8 or not result["main_table_lookup"]:
                raise ValueError(f"{name}: expected a narrow loop retaining the lookup")
        elif (result["main_vf"] != 8 or result["epilogue_vf"] != 4
              or result["main_table_lookup"]
              or result["main_byte_loads"] != [8, 8]):
            raise ValueError(
                f"{name}: expected two VF8 loads, no main lookup, and a VF4 tail, got {result}"
            )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tools", type=Path, required=True, help="LLVM tools directory")
    parser.add_argument("--lib", type=Path, required=True, help="candidate LLVM DSO directory")
    parser.add_argument("--cpu", type=int, default=7, help="Linux CPU for all subprocesses")
    parser.add_argument("--output", type=Path, help="write the report to this file")
    args = parser.parse_args()

    tools = args.tools.resolve()
    lib = args.lib.resolve(strict=True)
    candidate = (lib / "libLLVM.so").resolve(strict=True)
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.pathsep.join(
        entry for entry in (str(lib), env.get("LD_LIBRARY_PATH")) if entry
    )
    os.sched_setaffinity(0, {args.cpu})
    fixture = write_fixture()
    with tempfile.TemporaryDirectory(prefix="llvm-byte-count-") as build_path:
        build = Path(build_path)
        targets = {}
        for target in TARGETS:
            targets[target], obj = check_target(tools, env, build, target, fixture)
            if target == "x86_64_haswell":
                native = obj

        verify_native_plan(targets["x86_64_haswell"]["functions"])
        for target in ("x86_64_baseline", "aarch64_baseline"):
            if any(result["main_vf"] == 8
                   for result in targets[target]["functions"].values()):
                raise ValueError(f"{target}: unexpected VF8 main loop in baseline control")

        driver = build / "runtime-check"
        run_command([
            tools / "clang", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror",
            "-fno-vectorize", "-fno-slp-vectorize",
            HERE / "verify.c", native, "-o", driver,
        ], env)
        runtime = json.loads(run_command([driver], env))

    with candidate.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    report = {
        "candidate_llvm_sha256": digest,
        "fixture_sha256": hashlib.sha256(fixture.encode()).hexdigest(),
        "cpu": args.cpu,
        "targets": targets,
        "runtime": runtime,
    }
    text = json.dumps(report, indent=2) + "\n"
    if args.output:
        args.output.write_text(text)
    else:
        print(text, end="")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.stderr or str(error)) from None
