import sys
orig=sys.argv[1]
from pathlib import Path
from statistics import median,geometric_mean as gm
from collections import defaultdict
from random import Random
import csv
rng=Random(39951)
apps='compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup join distinct like recursive range order'.split()
data=defaultdict(lambda:defaultdict(list))
for p in sorted(Path('w/'+orig+'-runs').glob('*.dat')):
    seed,order,suite=p.stem.split('-')
    for line in p.read_text().splitlines():
        name,r,x,y,z=line.split()
        a,b,c=map(float,[x,y,z] if order=='normal' else [z,x,y])
        data['apps' if name in apps else ('short' if suite=='short' else 'loops'),name][int(seed),order].append((a/b,a/c))
assert len(data)==54
print('group task speed copy')
def avg(items):return [gm(a) for a in zip(*items)]
def output(row):return ' '.join('%.5f'%x for x in row)
groups=defaultdict(list)
with open('results/'+orig+'-medians.csv','w') as f:
    w=csv.writer(f,lineterminator='\n')
    w.writerow(['group','name','seed','order','speed','copy'])
    for (group,n),runs in sorted(data.items()):
        assert len(runs)==16 and all(len(xs)==64 for xs in runs.values())
        pairs=defaultdict(list)
        for (seed,order),xs in runs.items():
            row=list(map(median,zip(*xs)))
            w.writerow([group,n,seed,order,*[round(x,6) for x in row]])
            pairs[seed].append(row)
        rows=[avg(pairs[s]) for s in sorted(pairs)]
        groups[group].append(rows)
        print(group,n,output(avg(rows)))
for group,rows in groups.items():
    by=[avg(x) for x in zip(*rows)]
    samples=sorted(gm(x[0] for x in rng.choices(by,k=8)) for _ in range(5000))
    print(group,'all',output(avg(by)),'layout_interval',output([samples[124],samples[4874]]))
    print('by_layout',output(x[0] for x in by))
