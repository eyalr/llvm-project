#!/usr/bin/env python3
"""Stage the existing rounded and control corpus files without modifying them."""

import argparse
import hashlib
import json
from pathlib import Path


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("build", "rounded", "check"):
        parser.add_argument(f"--{option}", required=True, type=Path)
    args = parser.parse_args()
    build, rounded, check = (path.resolve() for path in (args.build, args.rounded, args.check))
    if any(build.is_relative_to(path) or path.is_relative_to(build) for path in (rounded, check)):
        parser.error("output must be independent of both existing corpus directories")

    corpora = {}
    build.mkdir(parents=True, exist_ok=True)
    for source in (rounded, check):
        manifest = json.loads((source / "corpora.json").read_text())
        for name, metadata in manifest.items():
            target = source / f"{name}.records"
            observed = digest(target)
            if metadata.get("sha256", observed) != observed:
                raise ValueError(f"published corpus hash differs: {name}")
            if name in corpora:
                if corpora[name]["sha256"] != observed:
                    raise ValueError(f"existing suites disagree on corpus bytes: {name}")
                continue
            staged = build / target.name
            if not staged.is_symlink() or staged.resolve() != target.resolve():
                staged.symlink_to(target)
            corpora[name] = {**metadata, "sha256": observed}
    (build / "corpora.json").write_text(json.dumps(corpora, indent=2) + "\n")
    print(f"staged {len(corpora)} existing corpora")


if __name__ == "__main__":
    main()
