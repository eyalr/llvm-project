"""Link 16 copies at different addresses, respecting each object's alignment."""
from pathlib import Path
from subprocess import check_call, check_output
from statistics import median
from collections import defaultdict
import sys
import tempfile

source = Path(__file__).resolve().parent / "placement.c"
cpus = sys.argv[1:]
if not cpus:
    raise SystemExit("usage: python3 layout.py CPU [CPU ...]")

def run(*cmd):
    check_call(cmd, cwd=tmp)

def read(*cmd):
    return check_output(cmd, cwd=tmp, text=True)

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "table.s").write_text('.section .data.rel.ro\n.globl variants\nvariants:\n' +
        ''.join(f'.quad slot{i}_stdcount\n' for i in range(16)) +
        '.section .note.GNU-stack,"",@progbits\n')
    pads = []
    for i in range(16):
        pad = f"pad{i}.s"
        (root / pad).write_text(f'.text\n.p2align 10\n.space {16*i}\n'
                               '.section .note.GNU-stack,"",@progbits\n')
        run("clang", "-c", pad, "-o", pad + ".o")
        pads += [pad + ".o", f"slot{i}.o"]
    run("llvm-objcopy", "--prefix-symbols=base_", Path("base-isolated.o").resolve(), "base.o")
    for name in ("aligned", "fetch", "hybrid"):
        obj = Path(name + "-isolated.o").resolve()
        for i in range(16):
            run("llvm-objcopy", f"--prefix-symbols=slot{i}_", obj, f"slot{i}.o")
        run("clang", "-O2", source, "base.o", "table.s", *pads, "-o", "test")
        addr = {line.split()[-1]: int(line.split()[0], 16)
                for line in read("nm", "test").splitlines() if "_stdcount" in line}
        data = defaultdict(list)
        for cpu in cpus:
            for row in read("taskset", "-c", cpu, "./test").splitlines():
                k, b, v = map(float, row.split())
                data[int(k) // 16].append((b/v, v))
        print(name, "slot requested_offset actual_offset_mod64 pairs speedup ns")
        for i in sorted(data):
            speed, ns = zip(*data[i])
            print(name, i, 16*i, addr[f"slot{i}_stdcount"] % 64, len(ns),
                  round(median(speed), 3), round(median(ns), 2))
