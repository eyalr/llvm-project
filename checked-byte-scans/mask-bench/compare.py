#!/usr/bin/env python3
"""Compare mask candidate artifacts with tuned and previously tested builds."""

import argparse
import json
from pathlib import Path


def differences(candidate, baseline):
    keys = ("object_sha256", "executable_sha256")
    fields = ("elf_file", "elf_text", "elf_rodata", "object_text", "object_rodata")
    symbols = candidate["function_sizes"]
    before = baseline["function_sizes"]
    return {
        **{key: candidate[key] == baseline[key] for key in keys},
        "size_delta_bytes": {key: candidate[key] - baseline[key] for key in fields},
        "functions_delta_bytes": {key: symbols[key] - before[key]
                                  for key in sorted(symbols.keys() & before.keys())},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hashes", type=Path)
    parser.add_argument("--against", action="append", default=[], help="label=prior-scanner-report")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    candidate = json.loads(args.hashes.read_text())
    references = {}
    for reference in args.against:
        label, sep, path = reference.partition("=")
        if not sep or not label or label in {"tuned", *references}:
            parser.error("each reference must be a unique label=prior-scanner-report")
        references[label] = json.loads(Path(path).read_text())
    report = {"target": candidate["target"], "modes": {}}
    for mode, build in candidate["modes"].items():
        variants = build["variants"]
        current = variants["current"]
        tested = variants["candidate"]
        compared = {"tuned": current}
        for label, reference in references.items():
            if reference["target"] != candidate["target"] or reference["inputs"] != candidate["inputs"]:
                raise ValueError(f"{label} used different scanner inputs or target")
            past = reference["modes"][mode]["variants"]
            for side in ("upstream", "current"):
                if past[side]["sizes"] != variants[side]["sizes"]:
                    raise ValueError(f"{label} used different timing control for {mode}/{side}")
            compared[label] = past["candidate"]
        if any(entry["profile_sha256"] != tested["profile_sha256"] for entry in compared.values()):
            raise ValueError(f"profile changed in {mode}")
        checks = {label: differences(tested["sizes"], ref["sizes"]) for label, ref in compared.items()}
        reusable = [label for label, check in checks.items() if check["executable_sha256"]]
        report["modes"][mode] = {
            "compiler": tested["compiler"],
            "comparisons": checks,
            "matching_executables": reusable,
            "needs_fresh_timing": not reusable,
        }
        print(f"{mode}: {'same ELF as ' + ', '.join(reusable) if reusable else 'new ELF'}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
