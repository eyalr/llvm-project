"""Run on Linux x86-64-v4 with matching clang++, llc and LLVM tools on PATH."""
import argparse
from collections import defaultdict
from pathlib import Path
from statistics import median
from subprocess import check_call, check_output
import tempfile

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("main", type=Path, help="unmodified opt")
parser.add_argument("interleaved", type=Path, help="VPlan interleaved opt")
parser.add_argument("lanes", type=Path, help="byte-lane opt")
parser.add_argument("text", type=Path, help="file for warm newline scan")
parser.add_argument("--cpus", nargs="+", type=int, required=True)
args = parser.parse_args()
versions = dict(base=args.main, single=args.interleaved, small=args.lanes)
expected = args.text.read_bytes().count(b"\n") * 6

with tempfile.TemporaryDirectory() as tmp:
    def run(*cmd):
        check_call(cmd, cwd=tmp)

    def read(*cmd):
        return check_output(cmd, cwd=tmp, text=True)

    for src in ("kernels", "linecount"):
        run("clang++", "-O3", "-march=x86-64-v4", "-mprefer-vector-width=512",
            "-Xclang", "-disable-llvm-passes", "-emit-llvm", "-c",
            root / (src + ".cpp"), "-o", "raw.bc")
        for v, opt in versions.items():
            run(opt.resolve(), "-passes=default<O3>", "-verify-each",
                "raw.bc", "-o", "opt.bc")
            run("llc", "-O3", "-relocation-model=pic", "-filetype=obj",
                "opt.bc", "-o", "opt.o")
            if src == "linecount":
                run("clang++", "opt.o", "-o", v)
                continue
            run("llvm-extract", "-func=stdcount", "opt.bc", "-o", "one.bc")
            run("llc", "-O3", "-relocation-model=pic", "-filetype=obj",
                "one.bc", "-o", v + "-isolated.o")
            run("size", "-A", v + "-isolated.o")
            run("llvm-objcopy", "--prefix-symbols=" + v + "_", "opt.o", v + ".o")
            run("llvm-objcopy", "--prefix-symbols=v4_", "opt.o", "check.o")
            for check in ("guard.c", "bounds.c"):
                run("clang", "-O2", root / check, "check.o", "-o", "check")
                run("./check")

    objs = [v + ".o" for v in versions]
    for name, order in (("a", objs), ("b", objs[::-1])):
        run("clang", "-O2", root / "run.c", *order, "-o", name)
    data = defaultdict(list)
    for cpu in args.cpus:
        for exe in ("./a", "./b"):
            for line in read("taskset", "-c", str(cpu), exe).splitlines():
                n, b, s, t = map(float, line.split())
                data[int(n)].append((b/s, b/t))
        scans = defaultdict(list)
        for i in range(-2, 30):
            keys = list(versions)
            j = i % len(keys)
            for v in keys[j:] + keys[:j]:
                count, ms = read("taskset", "-c", str(cpu), "./" + v,
                                 args.text.resolve()).split(",")
                assert int(count) == expected
                if i >= 0:
                    scans[v].append(float(ms))
        print("scan CPU", cpu, "median ms", {v: median(x) for v, x in scans.items()})
    print("length samples interleaved_speedup byte_lane_speedup")
    for n, pairs in data.items():
        print(n, len(pairs), *(round(median(x), 3) for x in zip(*pairs)))
