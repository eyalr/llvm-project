#!/usr/bin/env python3
"""Check whether one ordinary SQL preparation reaches the changed instruction."""

import json
from pathlib import Path
import re
import resource
import signal
import struct
import subprocess
import sys
import tempfile


def executable_offset(elf, address):
    if elf[:6] != b"\x7fELF\x02\x01":
        raise SystemExit("Expected a little-endian ELF64 probe")
    start = struct.unpack_from("<Q", elf, 32)[0]
    size, count = struct.unpack_from("<HH", elf, 54)
    for entry in range(count):
        kind, flags, offset, vaddr, _, filesz = struct.unpack_from(
            "<IIQQQQ", elf, start + entry * size
        )
        if kind == 1 and flags & 1 and vaddr <= address < vaddr + filesz:
            return offset + address - vaddr
    raise SystemExit("Cannot locate the target instruction in an executable segment")


build = Path(sys.argv[1]).resolve()
cases = ("single_index", "single_prefix", "single_sort", "join_index",
         "join_sort", "wide_index", "wide_prefix", "wide_sort")
out = {}
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
for variant, mnemonic in (("main", "vphminposuw"), ("combined", "tzcnt")):
    assembly = (build / f"{variant}.trace.asm").read_text()
    matches = re.findall(rf"^\s*([0-9a-f]+):\s+{mnemonic}\b", assembly, re.M)
    if len(matches) != 1:
        raise SystemExit(f"Expected a unique {mnemonic} in {variant}")
    address = int(matches[0], 16)
    executable = (build / f"{variant}.trace").read_bytes()
    offset = executable_offset(executable, address)
    if executable[offset] == 0xcc:
        raise SystemExit("The original instruction is already a breakpoint")
    # Unlike ptrace, a one-shot x86 breakpoint needs no debugger permission.
    # Modify only a disposable verification executable, never a timed binary.
    with tempfile.TemporaryDirectory(prefix="breakpoint-", dir=build) as scratch:
        instrumented = Path(scratch) / variant
        instrumented.write_bytes(executable[:offset] + b"\xcc" + executable[offset + 1:])
        instrumented.chmod(0o700)
        out[variant] = {}
        for case in cases:
            result = subprocess.run([instrumented, case, "prepare-only"], capture_output=True)
            if result.returncode not in (0, -signal.SIGTRAP):
                raise SystemExit(f"{case}: {result.returncode}: {result.stderr.decode()}")
            out[variant][case] = result.returncode == -signal.SIGTRAP
print(json.dumps(out, indent=2))
