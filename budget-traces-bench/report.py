import collections, statistics as st, random
from pathlib import Path

names=['fit','cap','both','copy','both/cap']
groups={'apps':'compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup'.split(),
        'held':'join distinct like recursive range order'.split()}
data=collections.defaultdict(lambda:collections.defaultdict(list))
for p in sorted(Path('times').glob('*.dat')):
    seed,cpu,driver=p.stem.split('-')
    for row in p.read_text().splitlines():
        name,r,*v=row.split()
        a,b,c,d,e=map(float,v)
        data[name][int(seed)].append([a/b,a/c,a/d,a/e,c/d])
groups['loops']=[n for n in data if n not in groups['held']+groups['apps']]
def fmt(xs):return ' '.join('%.4f'%x for x in xs)
def gm(rows):return [st.geometric_mean(xs) for xs in zip(*rows)]
def summarize(d):
    return [[st.median(xs) for xs in zip(*d[k])] for k in sorted(d)]
print('workload',*names)
values={}
for n,by in data.items():
    assert all(len(z)==128 for z in by.values())
    values[n]=summarize(by)
    print(n,fmt(gm(values[n])))
rng=random.Random(9245)
for group,ns in groups.items():
    g=[gm(row) for row in zip(*(values[n] for n in ns))]
    print(group,fmt(gm(g)))
    for k,row in zip(sorted(data[ns[0]]),g):print(group,k,fmt(row))
    scores=sorted(st.geometric_mean(row[0] for row in rng.choices(g,k=len(g))) for _ in range(5000))
    print('fit layout bootstrap',fmt([scores[124],scores[4874]]))
