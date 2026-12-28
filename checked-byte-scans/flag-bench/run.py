#!/usr/bin/env python3
"""Build and compare separate Clang variants using a single process."""
import argparse
import csv
import hashlib
import itertools
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
KERNELS = ("alnum", "nonalnum", "count", "filter", "digit", "blame")


def cli():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tools", type=Path, required=True)
    parser.add_argument("--inputs", type=Path, required=True)
    parser.add_argument("--git-src", type=Path, required=True)
    parser.add_argument("--git-archive", type=Path, required=True)
    parser.add_argument("--kernel", action="append", choices=KERNELS,
                        default=[], help="only time selected kernels")
    parser.add_argument("--no-prefixes", action="store_true")
    parser.add_argument("--short-blame-calls", type=int, default=0,
                        help="fixed calls per trial of 4/8-byte prefixes and second corpus tiny lines")
    parser.add_argument("--reverse-link-order", action="store_true")
    parser.add_argument("--only-corpus", action="append", type=Path, default=[])
    parser.add_argument("--scratch", type=Path, required=True)
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--march", default="x86-64-v3")
    parser.add_argument("--trials", type=int, default=0)
    parser.add_argument("--period-ms", type=int, default=20)
    parser.add_argument("--variant", action="append", required=True, metavar="NAME=LIBDIR")
    parser.add_argument("--corpus", action="append", type=Path, default=[])
    return parser.parse_args()


def run_with_rss(command, env, stdout, stderr):
    with stdout.open("w") as output, stderr.open("w") as errors:
        proc = os.fork()
        if proc == 0:
            os.dup2(output.fileno(), 1)
            os.dup2(errors.fileno(), 2)
            os.execvpe(command[0], command, env)
    _, status, usage = os.wait4(proc, 0)
    if status:
        raise SystemExit(f"Command failed ({os.waitstatus_to_exitcode(status)}). See {stderr}")
    return usage.ru_maxrss


def sha256(path):
    with path.open("rb") as data:
        return hashlib.file_digest(data, "sha256").hexdigest()


def prepare_git(args, inputs, build):
    archive_hash = sha256(args.git_archive)
    if archive_hash != "70130ac46c6d5e2f0fee99213b9dfe2ab9b47807863410e1a95d8bbce00fd76b":
        raise SystemExit("Git v2.48.0 archive hash mismatch")
    corpus_names = ("blame.c", "apply.c", "diff.c")
    files = {}
    with tarfile.open(args.git_archive, "r:gz") as archive:
        for name in (*corpus_names, "ctype.c", "sane-ctype.h"):
            contents = archive.extractfile("git-2.48.0/" + name).read()
            source = (args.git_src / name).resolve()
            if contents != source.read_bytes():
                raise SystemExit(f"Staged source does not match pinned archive: {source}")
            files[name] = hashlib.sha256(contents).hexdigest()
            if name in ("ctype.c", "sane-ctype.h"):
                if contents != (inputs / ("git-" + name)).read_bytes():
                    raise SystemExit(f"Bench table source differs from Git v2.48.0: {name}")
            if name == "blame.c":
                function = contents[contents.index(b"unsigned blame_entry_score("):]
                start = function.index(b"\twhile (cp < ep) {")
                end = function.index(b"\n\te->score = score;", start)
                (build / "blame-loop.inc").write_bytes(function[start:end] + b"\n")
    return dict(archive_sha256=archive_hash, file_sha256=files), [
        (args.git_src / name).resolve() for name in corpus_names
    ]


def median_interval(ratios):
    # Exact conservative central interval for a median under independent pairs.
    n = len(ratios)
    tail = 0
    k = 0
    while k <= n // 2 and 2 * (tail + math.comb(n, k)) / (2 ** n) <= 0.05:
        tail += math.comb(n, k)
        k += 1
    if k == 0:
        return None
    ordered = sorted(ratios)
    return [ordered[k - 1], ordered[n - k]]


def summarize(timing, names):
    with timing.open() as raw:
        rows = csv.DictReader(raw, delimiter="\t")
        by_key = lambda r: (r["dataset"], int(r["bytes"]), r["kernel"])
        result = []
        for key, case in itertools.groupby(rows, by_key):
            pairs = {}
            for row in case:
                pairs.setdefault(row["trial"], {})[row["variant"]] = (
                    int(row["cpu_ns"]) / int(row["repeats"])
                )
            records = int(row["records"])
            for baseline, name in itertools.combinations(names, 2):
                ratios = [pair[baseline] / pair[name] for pair in pairs.values()]
                result.append(dict(dataset=key[0], bytes=key[1], kernel=key[2],
                                   reference=baseline, variant=name, pairs=len(ratios),
                                   records=records,
                                   median_cpu_speedup=statistics.median(ratios),
                                   median_95_interval=median_interval(ratios),
                                   min_cpu_speedup=min(ratios), max_cpu_speedup=max(ratios)))
    return result


def build_driver(args, tools, affinity, output, names, objects, corpora, trials):
    output.mkdir(parents=True, exist_ok=True)
    (output / "variants.h").write_text("#define VARIANTS(X) " +
                                       " ".join(f"X({v})" for v in names) + "\n")
    driver = output / "driver"
    if args.reverse_link_order:
        objects = list(reversed(objects))
    subprocess.run(
        affinity + [str(tools / "clang"), "-std=c11", "-O2", f"-march={args.march}",
                    "-Wall", "-Wextra", "-I", str(output), str(HERE / "driver.c"),
                    *objects, "-o", str(driver)],
        check=True,
    )
    sections = subprocess.check_output([str(tools / "llvm-size"), "-A", str(driver)],
                                       text=True)
    text_bytes = int(re.search(r"^\.text\s+(\d+)", sections, re.M)[1])
    selected = sum(1 << KERNELS.index(k) for k in set(args.kernel or KERNELS))
    timing = output / "timing.tsv"
    checks = output / "checks.log"
    run_with_rss(
        affinity + [str(driver), str(trials), str(args.period_ms), str(selected),
                    str(int(not args.no_prefixes)), str(args.short_blame_calls),
                    *map(str, corpora)],
        os.environ.copy(), timing, checks,
    )
    with checks.open() as log:
        count, rss = (int(line.split("=")[1]) for line in log)
    symbols = subprocess.check_output(
        [str(tools / "llvm-nm"), "--format=posix", str(driver)], text=True
    )
    addresses = {name: int(re.search(rf"^{name}_blame T ([0-9a-f]+)", symbols, re.M)[1], 16)
                 for name in names}
    return dict(text_bytes=text_bytes, peak_rss_kib=rss, oracle_calls=count,
                blame_addresses=addresses)


def main(args):
    if args.trials < 0 or args.period_ms < 1:
        raise SystemExit("Trials must be nonnegative and period must be positive")
    affinity = ["taskset", "-c", str(args.cpu)]
    tools = args.tools.resolve()
    build = args.scratch.resolve()
    build.mkdir(parents=True, exist_ok=True)
    inputs = args.inputs.resolve()
    git, git_corpora = prepare_git(args, inputs, build)
    # Supply the include used by Git's ctype implementation without changing it.
    (build / "git-compat-util.h").write_text('#include "git-sane-ctype.h"\n')
    compile_flags = ["-std=c11", "-O3", f"-march={args.march}", "-Wall", "-Wextra",
                     "-I", str(build), "-I", str(inputs)]
    clang = affinity + [str(tools / "clang"), *compile_flags]
    base_env = os.environ.copy()
    names, objects, build_stats = [], [], {}
    for specification in args.variant:
        name, directory = specification.split("=", 1)
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", name) or name in names:
            raise SystemExit(f"Invalid or duplicate variant name {name}")
        libdir = Path(directory).resolve()
        library = (libdir / "libLLVM.so.24.0").resolve(strict=True)
        env = base_env | {"LD_LIBRARY_PATH":
                          f"{libdir}:{base_env.get('LD_LIBRARY_PATH', '')}"}
        flags = ["-DVARIANT=" + name, "-Rpass=loop-vectorize"]
        obj = build / f"{name}.o"
        rss = run_with_rss(
            clang + flags + ["-c", str(HERE / "kernels.c"), "-o", str(obj)],
            env, build / f"{name}.stdout", build / f"{name}.remarks",
        )
        subprocess.run(
            clang + flags[:1] + ["-S", "-emit-llvm", str(HERE / "kernels.c"),
                                  "-o", str(build / f"{name}.ll")],
            env=env, check=True,
        )
        symbols = subprocess.check_output(
            [str(tools / "llvm-nm"), "--format=posix", "--print-size", str(obj)],
            text=True,
        )
        text_file = build / f"{name}.text"
        subprocess.run([str(tools / "llvm-objcopy"), f"--dump-section=.text={text_file}",
                        str(obj), str(build / f"{name}.copy.o")], check=True)
        text = text_file.read_bytes()
        sizes, digests = {}, {}
        for line in symbols.splitlines():
            symbol, kind, *address_and_size = line.split()
            for kernel in KERNELS:
                if kind == "T" and symbol == f"{name}_{kernel}":
                    start, size = (int(field, 16) for field in address_and_size)
                    machine_code = text[start:start + size]
                    if len(machine_code) != size:
                        raise SystemExit(f"Symbol outside .text in {obj}: {symbol}")
                    sizes[kernel] = size
                    digests[kernel] = hashlib.sha256(machine_code).hexdigest()
        if set(sizes) != set(KERNELS):
            raise SystemExit(f"Missing symbol size in {obj}")
        build_stats[name] = dict(dso=library.name, dso_sha256=sha256(library),
                                 compile_peak_rss_kib=rss, object_sha256=sha256(obj), symbol_bytes=sizes,
                                 text_section_bytes=len(text), symbol_text_sha256=digests)
        names.append(name)
        objects.append(str(obj))
    corpora = [inputs / name for name in (
        "git-t4100-apply3.patch", "git-t4100-apply1.patch", "git-t4100-apply2.patch",
        "twitter.json", "citm_catalog.json", "git-ws.c",
    )] + git_corpora + [p.resolve() for p in args.corpus]
    if args.only_corpus:
        corpora = [p.resolve() for p in args.only_corpus]
    if args.short_blame_calls < 0 or (args.short_blame_calls and len(corpora) != 2):
        raise SystemExit("--short-blame-calls needs exactly two explicit corpora")
    if len({p.name for p in corpora}) != len(corpora):
        raise SystemExit("Corpus filenames must be distinct for aggregation")
    for name, obj in zip(names, objects, strict=True):
        build_stats[name]["standalone_driver"] = build_driver(
            args, tools, affinity, build / name, [name], [obj], corpora,
            min(args.trials, 1),
        )
    driver_stats = build_driver(args, tools, affinity, build, names, objects,
                                corpora, args.trials)
    result = dict(cpu=args.cpu, march=args.march, trials=args.trials,
                  period_ms=args.period_ms, kernel=args.kernel,
                  prefixes=not args.no_prefixes,
                  short_blame_calls=args.short_blame_calls,
                  reverse_link_order=args.reverse_link_order,
                  git=git, variants=build_stats,
                  paired_driver=driver_stats,
                  inputs={p.name: dict(bytes=p.stat().st_size, sha256=sha256(p))
                          for p in corpora},
                  timings=summarize(build / "timing.tsv", names))
    report = build / "results.json"
    report.write_text(json.dumps(result, indent=2) + "\n")
    print(report)
    print("oracle_calls =", driver_stats["oracle_calls"])


if __name__ == "__main__":
    main(cli())
