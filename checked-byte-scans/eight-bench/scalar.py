#!/usr/bin/env python3
"""Place scalar blame code and its lookup table at controlled virtual addresses."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import statistics
import struct
import subprocess
from tempfile import TemporaryDirectory

from run import HERE, SOURCE, load_harness

ENTRY = 0x500000
TAIL = 0x510000
TABLE = 0x520000
# Exact single-instruction NOPs found in the original blame functions.
PADDING = {
    9: bytes.fromhex("66 0f 1f 84 00 00 00 00 00"),
    13: bytes.fromhex("66 66 66 66 2e 0f 1f 84 00 00 00 00 00"),
}


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("tools", "inputs", "git-src", "git-archive"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=LIBDIR")
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--trials", type=int, default=12)
    parser.add_argument("--calls", type=int, default=4000000)
    parser.add_argument("--output", type=Path, default=HERE)
    args = parser.parse_args()
    if args.trials < 1 or args.calls < 1:
        parser.error("trial and call counts must be positive")
    return args


def capture(path, tools, *arguments):
    return subprocess.check_output([str(tools / path), *map(str, arguments)], text=True)


def section(tools, binary, name, destination):
    subprocess.run([str(tools / "llvm-objcopy"), f"--dump-section={name}={destination}",
                    str(binary), str(destination.with_suffix(".dump.o"))], check=True)
    return destination.read_bytes()


def symbols(tools, executable):
    text = capture("llvm-nm", tools, "--format=posix", executable)
    names = ("probe_blame", "probe_table", "prefix")
    return {name: int(re.search(rf"^{name} [TRb] ([0-9a-f]+)", text, re.M)[1], 16)
            for name in names}


def link(tools, driver, kernel, executable, entry, tail=None):
    subprocess.run([str(tools / "clang"), "-no-pie", "-Wl,--gc-sections",
                    f"-Wl,--section-start=.probe_blame={entry:#x}",
                    f"-Wl,--section-start=.probe_table={TABLE:#x}",
                    *([f"-Wl,--section-start=.probe_tail={tail:#x}"] if tail else []),
                    str(driver), str(kernel), "-o", str(executable)], check=True)
    addresses = symbols(tools, executable)
    if addresses["probe_blame"] != entry or addresses["probe_table"] != TABLE:
        raise SystemExit("Controlled linker placement failed")
    return addresses


def split_scalar_path(code):
    split = 0x25
    if code[split] != 0xe9 or code[0x1c:0x20] != bytes.fromhex("48 83 f8 08"):
        raise SystemExit("Short path no longer has expected entry dispatch")
    preheader = split + 5 + struct.unpack_from("<i", code, split + 1)[0]
    if code[preheader:preheader + 7] != bytes.fromhex("48 8d 05 00 00 00 00"):
        raise SystemExit("Short path no longer has expected table relocation")
    loop = code.index(bytes.fromhex("0f b6 11 0f b6 14 02"), preheader + 7)
    padding = code[preheader + 7:loop]
    if padding != PADDING.get(len(padding)):
        raise SystemExit("Short path has unrecognized loop padding")
    body = code[loop:]
    if len(body) != 32 or body[-4:] != bytes.fromhex("c5 f8 77 c3"):
        raise SystemExit("Short path loop or return changed")
    return code[:split + 1], code[split + 5:0x30], code[preheader:preheader + 3], body, {
        "loop_offset": loop, "preheader_offset": preheader, "padding_bytes": len(padding),
        "entry_bytes_before_jump_hex": code[:split + 1].hex(),
        "loop_and_return_hex": body.hex(),
    }


def bytes_directive(contents):
    return ".byte " + ",".join(f"{byte:#04x}" for byte in contents)


def replay_assembly(path, entry, empty_return, lea, body, padding, table):
    # Jump to the original scalar instructions in a section with controlled placement.
    path.write_text("\n".join([
        '.section .probe_blame,"ax",@progbits',
        ".globl probe_blame",
        "probe_blame:",
        bytes_directive(entry),
        ".long replay_tail - . - 4",
        bytes_directive(empty_return),
        '.section .probe_tail,"ax",@progbits',
        "replay_tail:",
        bytes_directive(lea),
        ".long probe_table - . - 4",
        bytes_directive(padding),
        bytes_directive(body),
        '.section .probe_table,"a",@progbits',
        ".globl probe_table",
        "probe_table:",
        bytes_directive(table),
        '.section .note.GNU-stack,"",@progbits',
    ]) + "\n")


def profiles(args, build, driver, harness):
    executables = {}
    info = {}
    for specification in args.variant:
        name, directory = specification.split("=", 1)
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", name) or name in info:
            raise SystemExit(f"Invalid or duplicate variant {name}")
        lib = Path(directory).resolve()
        env = os.environ.copy()
        env["LD_LIBRARY_PATH"] = f"{lib}:{env.get('LD_LIBRARY_PATH', '')}"
        obj = build / f"{name}.o"
        subprocess.run([str(args.tools / "clang"), "-O3", "-march=x86-64-v3",
                        "-ffunction-sections", "-fdata-sections", "-DVARIANT=probe",
                        "-I", str(build), "-I", str(args.inputs), "-c", str(SOURCE),
                        "-o", str(obj)], env=env, check=True)
        renamed = build / f"{name}.renamed.o"
        subprocess.run([str(args.tools / "llvm-objcopy"), "--rename-section",
                        ".text.probe_blame=.probe_blame", "--rename-section",
                        ".rodata.probe_table=.probe_table", str(obj), str(renamed)], check=True)
        entry, empty_return, lea, body, metrics = split_scalar_path(
            section(args.tools, renamed, ".probe_blame", build / f"{name}.blame"))
        table = section(args.tools, renamed, ".probe_table", build / f"{name}.table")
        metrics["table_sha256"] = hashlib.sha256(table).hexdigest()
        metrics["dso_sha256"] = harness.sha256(lib / "libLLVM.so.24.0")
        info[name] = metrics
        for offset in (0, 16, 32, 48):
            label = ("original", offset, name)
            executable = build / f"original-{offset}-{name}"
            addresses = link(args.tools, driver, renamed, executable, ENTRY + offset)
            executables[label] = executable, addresses | {
                "scalar_preheader": ENTRY + offset + metrics["preheader_offset"],
                "scalar_loop": ENTRY + offset + metrics["loop_offset"],
            }
        for pad in PADDING:
            # Fix the entry, loop body and table addresses. The NOP length
            # independently sets the address at which control reaches the tail.
            label = ("replay", pad, name)
            assembly = build / f"replay-{pad}-{name}.s"
            replay_assembly(assembly, entry, empty_return, lea, body, PADDING[pad], table)
            executable = assembly.with_suffix("")
            tail = TAIL + 32 - 7 - pad
            addresses = link(args.tools, driver, assembly, executable, ENTRY, tail)
            executables[label] = executable, addresses | {
                "scalar_preheader": tail, "scalar_loop": TAIL + 32,
            }
    if len({item["table_sha256"] for item in info.values()}) != 1:
        raise SystemExit("Variants do not share the same Git table bytes")
    if len({addresses["prefix"] for _, addresses in executables.values()}) != 1:
        raise SystemExit("Source bytes differ in address across layouts")
    return executables, info


def run(args, build, harness):
    git, _ = harness.prepare_git(args, args.inputs, build)
    (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
    prefix = args.inputs / "git-t4100-apply3.patch"
    driver = build / "scalar-driver.o"
    subprocess.run([str(args.tools / "clang"), "-O2", "-march=x86-64-v3", "-fno-pie",
                    "-c", str(HERE / "scalar-driver.c"), "-o", str(driver)], check=True)
    executables, info = profiles(args, build, driver, harness)
    args.output.mkdir(parents=True, exist_ok=True)
    names = list(info)
    configurations = list(dict.fromkeys((key[0], key[1]) for key in executables))
    measurements = {key: [] for key in executables}
    with (args.output / "scalar-timing.tsv").open("w") as raw:
        writer = csv.writer(raw, delimiter="\t", lineterminator="\n")
        writer.writerow(["kind", "setting", "trial", "variant", "cpu_ns", "calls"])
        for trial in range(args.trials):
            for group in range(len(configurations)):
                kind, setting = configurations[(group + trial) % len(configurations)]
                for slot in range(len(names)):
                    index = (trial + slot) % len(names)
                    if trial // len(names) % 2:
                        index = len(names) - 1 - index
                    name = names[index]
                    executable, _ = executables[kind, setting, name]
                    elapsed = int(subprocess.check_output([
                        "taskset", "-c", str(args.cpu), str(executable), str(prefix),
                        str(args.calls),
                    ]))
                    measurements[kind, setting, name].append(elapsed / args.calls)
                    writer.writerow([kind, setting, trial, name, elapsed, args.calls])

    comparisons = []
    baseline = names[0]
    for kind, setting in configurations:
        key = kind, setting, baseline
        for name in names[1:]:
            other_key = kind, setting, name
            reference = measurements[key]
            variant = measurements[other_key]
            ratios = [a / b for a, b in zip(reference, variant, strict=True)]
            comparisons.append(dict(kind=kind, setting=setting, reference=baseline,
                                    variant=name, reference_addresses=executables[key][1],
                                    variant_addresses=executables[other_key][1],
                                    reference_median_cpu_ns_per_call=statistics.median(reference),
                                    variant_median_cpu_ns_per_call=statistics.median(variant),
                                    median_cpu_speedup=statistics.median(ratios),
                                    median_95_interval=harness.median_interval(ratios)))
    report = dict(cpu=args.cpu, trials=args.trials, calls=args.calls, git=git,
                  source_sha256=harness.sha256(prefix), source_prefix_hex=prefix.read_bytes()[:4].hex(),
                  variants=info, comparisons=comparisons)
    (args.output / "scalar-results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="eight-layout-") as directory:
        run(cli(), Path(directory), load_harness())
