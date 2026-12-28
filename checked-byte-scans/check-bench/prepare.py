#!/usr/bin/env python3
"""Stage verified references and deterministic scan-boundary inputs."""

import argparse
import json
from pathlib import Path
import sys

sys.dont_write_bytecode = True
from common import EARLY, LENGTHS, previous


def link(source, output):
    if not source.is_file():
        raise FileNotFoundError(source)
    if output.is_symlink() and output.resolve() == source.resolve():
        return
    if output.exists() or output.is_symlink():
        raise ValueError(f"refusing to replace a staged input: {output.name}")
    output.symlink_to(source)


def prepare_boundaries(build, corpora):
    guts = previous("prepare.py")
    for length in LENGTHS:
        for hit in ("first", "last", "none"):
            if length == 0 and hit != "none" or length == 1 and hit == "last":
                continue
            for kernel, pattern, marker, oracle in (
                ("git", b" \t\n\r", b"x", guts.blank),
                ("json", b"SQLite's ordinary JSONB text. ", b'"', guts.invalid_jsonb_text),
            ):
                rows = []
                for start in range(32):
                    data = (pattern * (length + 32))[start:start + length]
                    i = 0 if hit == "first" else length - 1
                    rows.append(data if hit == "none" else data[:i] + marker + data[i + 1:])
                answers = [oracle(row) for row in rows]
                description = f"{length}-byte deterministic boundary input with {hit} hit"
                guts.records(build, f"{kernel}-n{length}-{hit}", rows, answers, description, corpora)
                if kernel == "json":
                    guts.records(build, f"sql-n{length}-{hit}", list(map(guts.jsonb_leaf, rows)),
                                 [int(answer == 0) for answer in answers],
                                 description + " encoded with a JSONB_TEXT header", corpora)


def stage_references(original, build, march):
    verifier = previous("verify-rebuild.py")
    original_target = original / march
    target = build / march
    target.mkdir(parents=True, exist_ok=True)
    provenance = {}
    for suite, modes in (
        ("scan", verifier.SCANNER_RESULTS), ("sqlite", verifier.SQLITE_RESULTS),
    ):
        provenance[suite] = {}
        for mode, result_name in modes.items():
            result = json.loads((EARLY / result_name).read_text())
            fingerprints = {}
            for variant, reference in (("upstream", "upstream"), ("current", "early")):
                measured = verifier.reference_hashes(
                    original_target, reference, mode, suite, result, march
                )
                evidence_name = f"rebuild-latest-{reference}-{suite}-{mode}.json"
                evidence = json.loads((EARLY / evidence_name).read_text())
                for name, sha in measured.items():
                    comparison = evidence["comparisons"][name]
                    if not comparison["identical"] or comparison["rebuilt_sha256"] != sha:
                        raise ValueError(f"latest-main reference is not equivalent for {suite}/{mode}")
                suffix = "" if mode == "no-profile" else f"-{mode}"
                for extension in (f".{suite}", f".{suite}.o"):
                    link(original_target / f"{reference}{suffix}{extension}",
                         target / f"{variant}{suffix}{extension}")
                fingerprints[variant] = {
                    **measured,
                    "reference_measurement": result_name,
                    "latest_equivalence_evidence": evidence_name,
                    "latest_optimizer_sha256": evidence["compiler_libraries"]["optimizer_and_clang_sha256"],
                }
            provenance[suite][mode] = fingerprints
    (build / "reference-provenance.json").write_text(json.dumps(provenance, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--fresh", action="store_true",
                        help="use local inputs without staging the published executable references")
    args = parser.parse_args()
    original, build = args.original.resolve(), args.build.resolve()
    if build.is_relative_to(original):
        parser.error("the new build directory must be outside the original benchmark build")
    build.mkdir(parents=True, exist_ok=True)
    if not args.fresh:
        stage_references(original, build, args.march)

    corpora = json.loads((original / "corpora.json").read_text())
    for key in corpora:
        link(original / f"{key}.records", build / f"{key}.records")
    prepare_boundaries(build, corpora)
    (build / "corpora.json").write_text(json.dumps(corpora, indent=2) + "\n")


if __name__ == "__main__":
    main()
