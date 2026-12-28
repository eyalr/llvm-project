#!/usr/bin/env python3
"""Isolate the bounded Git hit path in one known post-O3 scanner module."""

import argparse
from pathlib import Path
import re


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    ir = args.input.read_text()
    function = re.search(r"^define [^\n]* @git_blank_bounded\([^\n]*\{\n.*?^}", ir,
                         re.MULTILINE | re.DOTALL)
    if not function:
        raise ValueError("bounded Git function missing")
    body = function.group()
    hit_path = re.compile(
        r"^(?P<hit>\d+):[^\n]*\n"
        r"  (?P<lane>%\d+) = tail call range\(i32 0, 33\) i32 @llvm\.cttz\.i32\(i32 %\d+, i1 true\)\n"
        r"  (?P<offset>%\d+) = zext nneg i32 (?P=lane) to i64\n"
        r"  (?P<index>%\d+) = or disjoint i64 (?P<base>%\d+), (?P=offset)\n"
        r"  (?P<invalid>%\d+) = icmp uge i64 (?P=index), (?P<count>%\d+)\n"
        r"  (?P<result>%\d+) = zext i1 (?P=invalid) to i32\n"
        r"  br label %(?P<exit>\d+)$", re.MULTILINE,
    )
    match = hit_path.search(body)
    if not match or len(hit_path.findall(body)) != 1:
        raise ValueError("expected one known padded-vector hit path")
    hit, base, count, exit_block, result = (
        match[name] for name in ("hit", "base", "count", "exit", "result")
    )
    first_instruction = match.group().index("\n")
    replaced = match.group()[:first_instruction] + (
        f"\n  %git.hit.end = add i64 {base}, 32\n"
        f"  %git.hit.full = icmp ule i64 %git.hit.end, {count}\n"
        f"  br i1 %git.hit.full, label %{exit_block}, label %git.padded.hit\n\n"
        "git.padded.hit:"
    ) + match.group()[first_instruction:]
    new_body = body[:match.start()] + replaced + body[match.end():]
    incoming = f"[ {result}, %{hit} ]"
    if new_body.count(incoming) != 1:
        raise ValueError("expected exactly one padded hit exit incoming")
    new_body = new_body.replace(incoming, f"[ {result}, %git.padded.hit ], [ 0, %{hit} ]")
    args.output.write_text(ir[:function.start()] + new_body + ir[function.end():])


if __name__ == "__main__":
    main()
