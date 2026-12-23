"""Summarize paired measurements in each link order, then across orders."""
import collections
import statistics as st
from pathlib import Path
import random

data = collections.defaultdict(lambda: collections.defaultdict(list))
for path in sorted(Path("final").glob("*.dat")):
    seed, cpu, suite = path.stem.split("-")
    for line in path.read_text().splitlines():
        workload, _, base, trial, copy = line.split()
        data[workload][int(seed)].append((float(base)/float(trial),float(base)/float(copy)))
apps = "compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup".split()
held = "join distinct like recursive range order".split()
loops = [n for n in data if n not in apps+held]
assert len(loops)==20
rng = random.Random(92348)
def fmt(values):
    return " ".join(f"{x:.5f}" for x in values)

def gm(rows):
    return [st.geometric_mean(col) for col in zip(*rows)]

def summarize(seeds):
    print("Seeds", *seeds)
    print("workload candidate copy")
    scores = {}
    for n, by in data.items():
        assert all(len(by[k])==128 for k in seeds)
        scores[n] = [[st.median(col) for col in zip(*by[k])] for k in seeds]
        print(n, fmt(gm(scores[n])))
    for group, names in [('apps',apps), ('held',held), ('sqlite',apps[5:]+held), ('loops',loops)]:
        rows = [gm(items) for items in zip(*(scores[n] for n in names))]
        samples = sorted(st.geometric_mean(row[0] for row in rng.choices(rows,k=len(rows))) for _ in range(5000))
        print(group,fmt(gm(rows)), 'layout interval',fmt([samples[124],samples[4874]]))
        print('by layout',fmt(row[0] for row in rows))
new = [101,203,307,409,511,613]
summarize(new)
summarize([0,11,22,33,44,55]+new)
