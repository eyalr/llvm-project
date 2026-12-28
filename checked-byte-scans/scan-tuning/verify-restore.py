#!/usr/bin/env python3
"""Check restored profiles, measured inputs, controls, and tuned scanner artifacts."""

import argparse
import hashlib
import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
PROFILES = ("late-ir", "mixed-ir", "real-ir", "real-distinct32-ir", "real-twitter-ir")


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def check(path, expected):
    actual = digest(path)
    return {"old_sha256": expected, "restored_sha256": actual, "same": actual == expected}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--early", required=True, type=Path)
    parser.add_argument("--records", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    target = args.early / args.march
    reference = json.loads((ROOT / "tiny-bench" / "rebuild-hashes.json").read_text())
    report = {"target": args.march, "inputs": {}, "profiles": {}, "records": {}}
    for name, path in (
        ("source_sha256", args.early / "src" / "kernels.c"),
        ("frontend_bitcode_sha256", target / "scan.input.bc"),
        ("driver_sha256", target / "scan.driver.o"),
    ):
        report["inputs"][name] = check(path, reference["inputs"][name])
    for mode in PROFILES:
        baseline = reference["modes"][mode]["variants"]
        merged = target / "profiles" / mode / "merged.profdata"
        report["profiles"][mode] = {"profile": check(merged, baseline["current"]["profile_sha256"])}
        for label, name in (("upstream", "upstream"), ("tuned", "early")):
            side = "upstream" if label == "upstream" else "current"
            original = baseline[side]["sizes"]
            prefix = target / f"{name}-{mode}.scan"
            report["profiles"][mode][label] = {
                "object": check(Path(f"{prefix}.o"), original["object_sha256"]),
                "executable": check(prefix, original["executable_sha256"]),
            }
    previous_runs = {
        "rounded-bench": ("late-results.json", "mixed-mismatch-results.json"),
        "mask-bench": ("real-ir-results.json", "real-distinct32-ir-results.json",
                       "real-twitter-ir-results.json"),
    }
    for directory, runs in previous_runs.items():
        for run in runs:
            prior = json.loads((ROOT / directory / run).read_text())
            for name, metadata in prior["corpora"].items():
                if "sha256" in metadata and name not in report["records"]:
                    report["records"][name] = check(args.records / f"{name}.records", metadata["sha256"])
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    for mode, evidence in report["profiles"].items():
        print(mode, "profile", evidence["profile"]["same"],
              "upstream obj/elf", tuple(item["same"] for item in evidence["upstream"].values()),
              "tuned obj/elf", tuple(item["same"] for item in evidence["tuned"].values()))
    print("inputs", {k: value["same"] for k, value in report["inputs"].items()})
    print("record matches", sum(row["same"] for row in report["records"].values()), "of", len(report["records"]))


if __name__ == "__main__":
    main()
