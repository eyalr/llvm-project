#!/usr/bin/env python3
"""Exercise optimized byte counts against ordinary scalar table lookup."""

import argparse
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import random
import re
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
SEED = 0x51E9A17
TRIPLE = "x86_64-unknown-linux-gnu"
CPU = "x86-64-v3"


@dataclass(frozen=True)
class Case:
    name: str
    category: str
    table: tuple[int, ...]
    mask: int
    negate: bool
    commute: bool


def make_cases() -> list[Case]:
    rng = random.Random(SEED)
    cases = []

    def add(name, category, ranges, *, mask=6, negate=False, noisy=True):
        members = {i for start, end in ranges for i in range(start, end)}
        bits = [bit for bit in range(1, 256) if bit & ~mask == 0]
        table = []
        for i in range(256):
            unused = rng.randrange(256) & ~mask if noisy else 0
            flags = rng.choice(bits) if i in members else 0
            table.append(unused | flags)
        cases.append(Case(name, category, tuple(table), mask, negate,
                          bool(len(cases) % 2)))

    add("ascii", "paired", [(48, 58), (65, 91), (97, 123)])
    add("ascii_complement", "paired", [(48, 58), (65, 91), (97, 123)],
        negate=True)
    add("high_pair", "paired", [(129, 146), (193, 210), (230, 241)])
    add("misaligned_pair", "paired", [(5, 19), (37, 51), (177, 185)])
    add("crossing_pair", "bit_crossing", [(24, 38), (56, 70)])
    add("high_crossing_pair", "bit_crossing", [(152, 166), (184, 198)])
    add("signed_boundary", "general", [(117, 137), (161, 170), (242, 256)])
    add("asymmetric", "unequal", [(5, 19), (37, 53)])
    add("two_bits", "two_bits", [(66, 81), (98, 113), (162, 177)])
    add("empty", "constant", [], noisy=False)
    add("empty_complement", "constant", [], negate=True)
    add("full", "constant", [(0, 256)])
    add("first", "singleton", [(0, 1)], mask=1)
    add("last", "singleton", [(255, 256)], mask=0x81, negate=True)
    add("stripes", "irregular", [(i, i + 1) for i in range(0, 256, 4)])

    for i in range(48):
        kind = i % 6
        bit = rng.choice((8, 16, 32, 64))
        base = rng.randrange(0, 256, 2 * bit)
        offset = rng.randrange(1, bit - 1)
        start = base + offset
        pair = start + bit
        span = rng.randrange(2, bit - offset + 1)
        if kind == 0:
            category, ranges = "paired", [(start, start + span),
                                           (pair, pair + span)]
        elif kind == 1:
            span = bit - offset + 1
            # Keep both intervals disjoint and within the byte domain.
            if pair + span > 256:
                start -= 2 * bit
                pair -= 2 * bit
            category, ranges = "bit_crossing", [(start, start + span),
                                                (pair, pair + span)]
        elif kind == 2:
            span = min(span, bit - 1)
            category, ranges = "unequal", [(start, start + span),
                                            (pair, pair + span - 1)]
        elif kind == 3:
            pair -= 1
            span = min(span, pair - start)
            category, ranges = "two_bits", [(start, start + span),
                                              (pair, pair + span)]
        elif kind == 4:
            cuts = sorted(rng.sample(range(1, 256), 6))
            category, ranges = "general", list(zip(cuts[::2], cuts[1::2]))
        else:
            points = rng.sample(range(256), 9)
            category, ranges = "irregular", [(j, j + 1) for j in points]
        add(f"random_{i:02}", category, ranges,
            mask=rng.choice((1, 6, 0x21, 0x81, 0xC0)),
            negate=bool(rng.getrandbits(1)), noisy=bool(rng.getrandbits(1)))
    return cases


def emit_ir(cases):
    yield 'source_filename = "range-oracle"'
    yield f'target triple = "{TRIPLE}"'
    for case in cases:
        name = case.name
        data = "".join(f"\\{value:02X}" for value in case.table)
        yield f'@table_{name} = internal constant [256 x i8] c"{data}"'
        flag_args = (f"{case.mask}, %flags" if case.commute else
                     f"%flags, {case.mask}")
        compare = "eq" if case.negate else "ne"
        compare_args = "0, %masked" if case.commute else "%masked, 0"
        add_args = "%match, %acc" if case.commute else "%acc, %match"
        yield f"""
define i64 @count_{name}(ptr readonly %src, i64 %n, i64 %seed) {{
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %index = phi i64 [ 0, %entry ], [ %next, %loop ]
  %acc = phi i64 [ %seed, %entry ], [ %updated, %loop ]
  %address = getelementptr inbounds i8, ptr %src, i64 %index
  %input = load i8, ptr %address, align 1
  %idx = zext i8 %input to i64
  %ptr = getelementptr inbounds [256 x i8], ptr @table_{name}, i64 0, i64 %idx
  %flags = load i8, ptr %ptr, align 1
  %masked = and i8 {flag_args}
  %class = icmp {compare} i8 {compare_args}
  %match = zext i1 %class to i64
  %updated = add i64 {add_args}
  %next = add nuw i64 %index, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %total = phi i64 [ %seed, %entry ], [ %updated, %loop ]
  ret i64 %total
}}"""


def emit_header(cases):
    for case in cases:
        yield f"extern uint64_t count_{case.name}(const uint8_t *, uint64_t, uint64_t);"
    yield "static const struct kernel kernels[] = {"
    for case in cases:
        yield f'    {{"{case.name}", count_{case.name}, {case.mask}, {int(case.negate)}, {{'
        for i in range(0, 256, 32):
            yield "        " + ", ".join(str(k) for k in case.table[i:i + 32]) + ","
        yield "    }},"
    yield "};"


def coverage(ir, cases, popcnt):
    fast, signed, merged, crossing, fallback, unsigned = [], [], [], [], [], []
    for case in cases:
        body = re.search(rf"^define [^\n]*@count_{case.name}\([^\n]*\n.*?^}}",
                         ir, re.M | re.S)
        if body is None:
            raise RuntimeError(f"optimized IR lost count_{case.name}")
        body = body[0]
        if "load <8 x i8>" in body and re.search(r"icmp u(?:lt|ge) <8 x i8>", body):
            unsigned.append(case.name)
        if all(text in body for text in ("load <16 x i8>", "@llvm.ctpop.i16",
                                         "load <4 x i8>", "@llvm.ctpop.i4")):
            fast.append(case.name)
            if re.search(r"icmp s(?:lt|gt) <16 x i8>", body):
                signed.append(case.name)
            if re.search(r"and <16 x i8> .*, splat \(i8 -?\d+\)", body):
                merged.append(case.name)
            elif case.category == "bit_crossing":
                crossing.append(case.name)
        elif f"@table_{case.name}" in body:
            fallback.append(case.name)
    if not popcnt:
        if fast or not {"ascii", "high_pair", "signed_boundary"} <= set(unsigned):
            raise RuntimeError(f"expected only baseline classifiers on -popcnt, got {unsigned}")
        return {"unsigned_vf8": len(unsigned), "lookup_fallback": len(fallback)}
    if not {"ascii", "ascii_complement", "high_pair", "misaligned_pair"} <= set(merged):
        raise RuntimeError(f"expected four known merged fast paths, got {merged}")
    if not {"crossing_pair", "high_crossing_pair"} <= set(crossing):
        raise RuntimeError(f"expected crossing pairs to preserve both runs, got {crossing}")
    if not {"high_pair", "signed_boundary"} <= set(signed):
        raise RuntimeError(f"missing expected signed high-byte fast paths: {signed}")
    if not any(case.name in fallback and case.category == "irregular" for case in cases):
        raise RuntimeError("expected an irregular lookup fallback")
    return {"fast_vf16_and_vf4": len(fast), "signed_fast": len(signed),
            "merged_fast": len(merged), "crossing_fast_without_merge": len(crossing),
            "lookup_fallback": len(fallback)}


def run(args):
    os.sched_setaffinity(0, {args.cpu})
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.pathsep.join(
        item for item in (str(args.lib.resolve()), env.get("LD_LIBRARY_PATH")) if item
    )
    tools = args.tools.resolve()
    cases = make_cases()
    fixture = "\n".join(emit_ir(cases)) + "\n"

    def tool(name, *arguments):
        return subprocess.run([tools / name, *arguments], env=env, check=True,
                              stdout=subprocess.PIPE, text=True).stdout

    variants = {}
    with TemporaryDirectory(dir=HERE, prefix=".work-") as directory:
        work = Path(directory)
        unoptimized, optimized = work / "fixture.ll", work / "optimized.ll"
        obj, executable = work / "fixture.o", work / "oracle"
        unoptimized.write_text(fixture)
        (work / "cases.inc").write_text("\n".join(emit_header(cases)) + "\n")

        for name, popcnt in (("popcnt", True), ("no_popcnt", False)):
            attrs = [] if popcnt else ["-mattr=-popcnt"]
            tool("opt", "-passes=default<O3>", f"-mtriple={TRIPLE}", f"-mcpu={CPU}",
                 *attrs, "-verify-each", "-vplan-verify-each", "-S", unoptimized,
                 "-o", optimized)
            shapes = coverage(optimized.read_text(), cases, popcnt)
            tool("llc", "-O3", *attrs, "-relocation-model=pic", "-filetype=obj",
                 optimized, "-o", obj)
            tool("clang", "-O2", "-march=x86-64-v3", "-std=c11", "-Wall", "-Wextra",
                 "-Werror", "-fno-vectorize", "-fno-slp-vectorize",
                 "-I", work, HERE / "verify.c", obj, "-o", executable)
            native = subprocess.run([executable], env=env, check=True,
                                    stdout=subprocess.PIPE, text=True)
            variants[name] = {"coverage": shapes, "native": json.loads(native.stdout)}

    with (args.lib / "libLLVM.so").open("rb") as compiler:
        digest = hashlib.file_digest(compiler, "sha256").hexdigest()
    return {"seed": SEED, "cases": len(cases), "cpu": args.cpu,
            "fixture_sha256": hashlib.sha256(fixture.encode()).hexdigest(),
            "llvm_sha256": digest, "variants": variants}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tools", type=Path, required=True)
    parser.add_argument("--lib", type=Path, required=True)
    parser.add_argument("--cpu", type=int, choices=(4, 5), default=4)
    parser.add_argument("--output", type=Path)
    arguments = parser.parse_args()
    result = json.dumps(run(arguments), indent=2) + "\n"
    if arguments.output:
        arguments.output.write_text(result)
    else:
        print(result, end="")
