#!/usr/bin/env python3
"""Stage the verified tip SQLite controls for timing a changed SQLite build."""

import argparse
import hashlib
import json
from pathlib import Path


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tip-build", required=True, type=Path)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--mode", choices=("no-profile", "mixed-ir"), required=True)
    args = parser.parse_args()
    tip, build = (path.resolve() / args.march for path in (args.tip_build, args.build))
    if tip == build:
        parser.error("the verified tip build and timing build must be separate")
    suffix = "" if args.mode == "no-profile" else f"-{args.mode}"
    for label, source in (("upstream", "upstream"), ("current", "candidate")):
        original = tip / f"{source}{suffix}.sqlite"
        destination = build / f"{label}{suffix}.sqlite"
        meta = json.loads(Path(f"{original}.build.json").read_text())
        for kind, extension in (("object", ".o"), ("executable", "")):
            artifact, output = (Path(f"{name}{extension}") for name in (original, destination))
            if digest(artifact) != meta["rebuilt"][kind]:
                raise ValueError(f"{artifact.name} differs from tip build record")
            if not output.is_symlink() or output.resolve() != artifact.resolve():
                output.symlink_to(artifact)
        meta["variant"] = label
        Path(f"{destination}.build.json").write_text(json.dumps(meta, indent=2) + "\n")


if __name__ == "__main__":
    main()
