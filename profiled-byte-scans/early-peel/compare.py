"""Time matched first-byte prologue experiments on a pinned CPU."""

import importlib.util
import json
import os
from pathlib import Path
import sys


def main():
    work, corpora, benchmark = map(Path, sys.argv[1:])
    spec = importlib.util.spec_from_file_location("early_bench_run", benchmark)
    runner = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(runner)
    os.sched_setaffinity(0, {int(os.getenv("PEEL_CPU", "7"))})
    cases = (
        ("git-bounded", "git", "git-apply-test"),
        ("json-bounded", "json", "json-citm-test"),
    )
    comparisons = (("before", "peeled", 11), ("before", "precheck", 9),
                   ("upstream", "precheck", 13))
    results = {}
    for baseline, variant, default_pairs in comparisons:
        pair_count = int(os.getenv("PEEL_PAIRS", str(default_pairs)))
        target_ns = int(os.getenv("PEEL_TARGET_MS", "100")) * 1_000_000
        name = f"{baseline}-vs-{variant}"
        binaries = {mode: work / f"{mode}.scan" for mode in (baseline, variant)}
        results[name] = []
        for operation, prefix, real in cases:
            for corpus in (f"{prefix}-long-first", f"{prefix}-long-last", real):
                records = corpora / f"{corpus}.records"
                iterations = runner.calibrate(binaries[baseline], operation,
                                              records, target_ns)
                pairs = []
                for i in range(pair_count):
                    order = list(binaries)
                    if i % 2:
                        order.reverse()
                    pair = {
                        mode: runner.measure(binaries[mode], operation, records, iterations)
                        for mode in order
                    }
                    assert pair[baseline]["digest"] == pair[variant]["digest"]
                    assert pair[baseline]["timed_digest"] == pair[variant]["timed_digest"]
                    pairs.append(pair)
                summary = runner.paired_stats(pairs, baseline, variant)
                results[name].append({
                    "operation": operation, "corpus": corpus,
                    "iterations": iterations, "summary": summary, "pairs": pairs,
                })
                print(name, operation, corpus, f"{summary['cpu_speedup']:.3f}×",
                      summary["bootstrap_95pct"], flush=True)
                (work / "results.json").write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
