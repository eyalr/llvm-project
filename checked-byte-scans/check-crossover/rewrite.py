#!/usr/bin/env python3
"""Insert an experimental dispatch guard into known post-LV IR."""
from pathlib import Path
import re
import sys

out = Path(sys.argv[1])
pipeline = (out / "pipeline").read_text().strip()
(out / "suffix").write_text("function(" + re.split(r"loop-vectorize<[^>]+>,", pipeline, maxsplit=1)[1])
for variant in ("parent", "candidate"):
    dump = (out / f"{variant}.dump").read_text()
    for function in ("git_blank_bounded", "jsonb_text_bounded"):
        module = re.search(
            rf"^; \*\*\* IR Dump After LoopVectorizePass on {function} \*\*\*\n"
            r"(.*?)(?=^; \*\*\* IR Dump|\Z)", dump, re.M | re.S
        ).group(1)
        (out / f"{variant}.{function}.module.ll").write_text(module)
        if variant == "parent":
            continue
        start = re.search(rf"^define [^\n]* @{function}\(", module, re.M).start()
        end = module.index("\n}", start)
        body = module[start:end]
        match = re.search(
            r"^  %min.iters.check = icmp ult (i(?:32|64)) (%[.\w]+), 32[^\n]*\n"
            r"  br i1 %min.iters.check, label %[.\w]+, label %vector.first.check[^\n]*$",
            body, re.M,
        )
        if not match or not re.search(r"^vector.ph: +; preds = %vector.first.check$", body, re.M):
            raise SystemExit(f"Unexpected vector dispatch shape in {function}")
        type_name, count = match.groups()
        replacement = match.group().replace("label %vector.first.check", "label %vector.first.dispatch")
        replacement += (
            "\n\nvector.first.dispatch:\n"
            f"  %fewer.than.two.vectors = icmp ult {type_name} {count}, 64\n"
            "  br i1 %fewer.than.two.vectors, label %vector.ph, label %vector.first.check"
        )
        body = body[:match.start()] + replacement + body[match.end():]
        (out / f"two_vectors.{function}.module.ll").write_text(module[:start] + body + module[end:])
