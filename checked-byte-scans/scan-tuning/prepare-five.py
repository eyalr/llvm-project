#!/usr/bin/env python3
"""Add a five-byte Git late-hit record group using the existing generators."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy


ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("records", type=Path)
    args = parser.parse_args()
    original = runpy.run_path(str(ROOT / "early-bench" / "prepare.py"))
    name = "git-n5-last"
    manifest = args.records / "corpora.json"
    corpora = json.loads(manifest.read_text())
    rows = [(b" \t\n\r" * (5 + 32))[start:start + 4] + b"x" for start in range(32)]
    original["records"](args.records, name, rows, [original["blank"](row) for row in rows],
                        "5-byte deterministic boundary input with last-byte hit", corpora)
    corpora[name]["sha256"] = hashlib.sha256((args.records / f"{name}.records").read_bytes()).hexdigest()
    manifest.write_text(json.dumps(corpora, indent=2) + "\n")


if __name__ == "__main__":
    main()
