#!/usr/bin/env python3
"""Record scanner rebuild identity and selected ELF function evidence."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

sys.dont_write_bytecode = True
from common import previous


SYMBOLS = {
    "git_blank_bounded", "git_blank_fixed", "git_blank_local", "ws_blank_line",
    "jsonb_text_bounded", "jsonb_text_fixed", "jsonb_text_local", "jsonb_text_generic",
    "tar_null_bounded", "tar_null_generic",
}


def functions(path):
    data = path.read_bytes()
    sections = {}
    for line in subprocess.check_output(["readelf", "-SW", path], text=True).splitlines():
        m = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)\s+\S+\s+\S+\s+([0-9a-fA-F]+)", line)
        if m:
            sections[int(m[1])] = (m[2], int(m[3], 16))

    relocations = {}
    section = None
    for line in subprocess.check_output(["objdump", "-r", path], text=True).splitlines():
        if m := re.fullmatch(r"RELOCATION RECORDS FOR \[(.+)\]:", line):
            section = m[1]
        elif section and (m := re.match(r"^\s*([0-9a-fA-F]+)\s+(R_\S+)\s+(.+)$", line)):
            relocations.setdefault(section, []).append((int(m[1], 16), m[2], m[3]))

    result = {}
    for line in subprocess.check_output(["readelf", "-sW", path], text=True).splitlines():
        fields = line.split()
        if len(fields) != 8 or fields[7] not in SYMBOLS or not fields[6].isdigit():
            continue
        start, size = int(fields[1], 16), int(fields[2])
        section, section_offset = sections[int(fields[6])]
        data_start = section_offset + start
        result[fields[7]] = {
            "text_bytes": size,
            "machine_sha256": hashlib.sha256(data[data_start:data_start + size]).hexdigest(),
            "relative_relocations": [
                [offset - start, kind, operand]
                for offset, kind, operand in relocations.get(section, [])
                if start <= offset < start + size
            ],
        }
    return result


def disassembly_sha256(executable, name):
    output = subprocess.check_output(
        ["objdump", "-d", f"--disassemble={name}", executable], text=True,
    )
    # Ignore the filename header and preserve instruction locations and targets.
    symbol = re.search(rf"^[0-9a-f]+ <{re.escape(name)}>:$", output, re.MULTILINE)
    if not symbol:
        raise ValueError(f"missing linked disassembly for {name} in {executable.name}")
    instructions = output[symbol.start():]
    return hashlib.sha256(instructions.encode()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--before", default="candidate")
    parser.add_argument("--after", default="candidate-tuned")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    early, verifier = previous("run.py"), previous("verify-rebuild.py")
    target = args.build.resolve() / args.march
    modes = {}
    for mode in verifier.SCANNER_RESULTS:
        suffix = "" if mode == "no-profile" else f"-{mode}"
        variants = {}
        for label in ("current", args.before, args.after):
            executable = target / f"{label}{suffix}.scan"
            object_file = executable.with_suffix(".scan.o")
            metadata = json.loads(Path(str(executable) + ".build.json").read_text())
            figures = early.sizes(executable)
            if metadata["rebuilt"] != {
                "object": figures["object_sha256"], "executable": figures["executable_sha256"],
            }:
                raise ValueError(f"staged {label}/{mode} differs from its build metadata")
            hot_functions = functions(object_file)
            for name, evidence in hot_functions.items():
                evidence["linked_disassembly_sha256"] = disassembly_sha256(executable, name)
            variants[label] = {
                "metadata": metadata,
                "sizes": figures,
                "functions": hot_functions,
            }
        hashes = {variant["metadata"]["same_merged_profile_sha256"] for variant in variants.values()}
        if len(hashes) != 1:
            raise ValueError(f"profile mismatch in {mode}")
        before, after = (variants[label] for label in (args.before, args.after))
        before_sizes, after_sizes = before["sizes"], after["sizes"]
        both_match = {key: before_sizes[key] == after_sizes[key]
                      for key in ("object_sha256", "executable_sha256")}
        names = before["functions"].keys() & after["functions"].keys()
        modes[mode] = {
            "variants": variants,
            "candidate_rebuild_matches": both_match,
            "can_reuse_timed_executable": all(both_match.values()),
            "same_machine_bytes_and_relocations": {
                name: all(before["functions"][name][key] == after["functions"][name][key]
                          for key in ("machine_sha256", "relative_relocations"))
                for name in sorted(names)
            },
        }
        print(f"{mode}: {'byte-identical' if all(both_match.values()) else 'changed'}")
    args.output.write_text(json.dumps(modes, indent=2) + "\n")


if __name__ == "__main__":
    main()
