#!/usr/bin/env python3
"""Reuse the already-tested AVX2 movemask for the two bounded scan hits."""

from pathlib import Path
import re
import sys

whole, smoke, out = map(Path, sys.argv[1:])
module = whole.read_text()
reference = smoke.read_text()
if not re.search(r'^target datalayout = "e-', module, re.M):
    raise SystemExit("This probe requires a little-endian target")


def find_body(text, function):
    return re.search(rf"^define [^\n]* @{function}\(.*?^\}}", text, re.M | re.S)


for function in ("git_blank_bounded", "jsonb_text_bounded"):
    body = find_body(module, function)
    if body[0] != find_body(reference, function)[0]:
        raise SystemExit(f"{function} does not match the recorded post-O3 IR")
    trailing = re.search(
        r"^  (%\d+) = tail call i64 @llvm\.experimental\.cttz\.elts\.i64\.v32i1"
        r"\(<32 x i1> (%[.\w]+), i1 false\)$", body[0], re.M
    )
    result, vector = trailing.groups()
    masks = re.findall(rf"^  (%[.\w]+) = bitcast <32 x i1> {re.escape(vector)} to i32$",
                       body[0], re.M)
    if len(masks) != 1:
        raise SystemExit(f"{function}: expected a unique preexisting mask")
    replacement = (
        f"  %mask.trailing = tail call i32 @llvm.cttz.i32(i32 {masks[0]}, i1 false)\n"
        f"  {result} = zext i32 %mask.trailing to i64"
    )
    updated = body[0][:trailing.start()] + replacement + body[0][trailing.end():]
    module = module[:body.start()] + updated + module[body.end():]

if not re.search(r"^declare i32 @llvm\.cttz\.i32\(", module, re.M):
    module += "\ndeclare i32 @llvm.cttz.i32(i32, i1 immarg)\n"
out.write_text(module)
