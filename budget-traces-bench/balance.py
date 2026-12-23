from collections import defaultdict
from pathlib import Path
from statistics import median,geometric_mean as gm
from random import Random
rng=Random(8421)
d=defaultdict(dict)
for p in sorted(Path('pairs').glob('*.dat')):
    seed,order,suite=p.stem.split('-')
    for line in p.read_text().splitlines():
        n,r,x,y=line.split()
        a,b=float(x),float(y)
        d[n].setdefault((int(seed),int(order)),[]).append(b/a if int(order) else a/b)
apps='compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup'.split()
held='join distinct like recursive range order'.split()
seeds=[0,11,22,33,44,55,101,203,307,409,511,613]
def fmt(row):return ' '.join('%.5f'%x for x in row)
rows={}
print('workload normal reversed balanced by_layout')
for n in apps+held:
    assert all(len(v)==64 for v in d[n].values())
    values=[[median(d[n][s,k]) for s in seeds] for k in (0,1)]
    rows[n]=[gm(pair) for pair in zip(*values)]
    print(n,fmt([*map(gm,values),gm(rows[n]),*rows[n]]))
for label,ns in [('apps',apps),('held',held),('sqlite',apps[5:]+held),('all',apps+held)]:
    values=[gm(row) for row in zip(*(rows[n] for n in ns))]
    trials=sorted(gm(rng.choices(values,k=12)) for _ in range(5000))
    print(label,fmt([gm(values),trials[124],trials[4874]]),'new',fmt([gm(values[6:])]))
