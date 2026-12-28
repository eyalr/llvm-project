#!/usr/bin/env python3
"""Read branch weights from matched Clang pre-Loop Vectorize module dumps."""

import json
from pathlib import Path
import re
import sys


def weights(line, module):
    profile = re.search(r"!prof !(\d+)", line).group(1)
    metadata = re.search(rf"^!{profile} = !{{!\"branch_weights\"(.*)$", module, re.M).group(1)
    return [int(x) & 0xffffffff for x in re.findall(r"i32 (-?\d+)", metadata)]


def read_profile(dump, function):
    module = re.search(
        rf"^; \*\*\* IR Dump Before LoopVectorizePass on {function} \*\*\*\n"
        r"(.*?)(?=^; \*\*\* IR Dump|\Z)", dump, re.M | re.S
    ).group(1)
    body = re.search(rf"^define [^\n]* @{function}\((.*?)^\}}", module, re.M | re.S).group(1)
    header = re.search(r"^while\.body\.i:[^\n]*\n(.*?)(?=^\n)", body, re.M | re.S).group(1)
    branch = next(line for line in header.splitlines() if "br i1 " in line)
    continue_target = "if.end.i" if function.startswith("jsonb_") else "while.cond.i"
    continue_idx = re.findall(r"label %([.\w]+)", branch).index(continue_target)
    branch_weights = weights(branch, module)

    # The .nonchr scalar copy from profile-guided specialization has a
    # different header. Match the loop that feeds the vector path.
    latch = next(line for line in body.splitlines() if "!llvm.loop !" in line
                 and "while.body.i" in re.findall(r"label %([.\w]+)", line))
    backedge_idx = re.findall(r"label %([.\w]+)", latch).index("while.body.i")
    latch_weights = weights(latch, module)
    backedge = latch_weights[backedge_idx]
    exit_weight = latch_weights[1 - backedge_idx]
    return {
        "early_exit": branch_weights[1 - continue_idx],
        "early_continue": branch_weights[continue_idx],
        "latch_exit": exit_weight,
        "latch_backedge": backedge,
        "latch_trip_estimate": (
            min((2 * backedge + exit_weight) // (2 * exit_weight) + 1, (1 << 32) - 1)
            if exit_weight else None
        ),
    }


profiles = ("real-distinct32-ir", "real-ir", "real-twitter-ir", "late-ir", "mixed-ir")
functions = ("git_blank_bounded", "git_blank_local", "jsonb_text_bounded", "jsonb_text_local")
dumps = Path(sys.argv[1])
report = {}
for name in profiles:
    dump = (dumps / f"{name}.dump").read_text()
    report[name] = {f: read_profile(dump, f) for f in functions}
print(json.dumps(report, indent=2))
