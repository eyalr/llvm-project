from collections import defaultdict
from statistics import geometric_mean as gm
from pathlib import Path
import csv

apps=set('compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup join distinct like recursive range order'.split())
def summarize(name,rows,p):
    old=after=prevent=introduced=oldcopy=clean=0
    rates=[]
    for pair in rows:
        assert len(pair)==2
        m=all(x>p for x,y,z,r in pair)
        s=all(y>p for x,y,z,r in pair)
        duplicate=all(z>p for x,y,z,r in pair)
        recovered=all(y<=p for x,y,z,r in pair)
        old+=m
        after+=s
        prevent+=m and recovered
        introduced+=s and all(x<=p for x,y,z,r in pair)
        oldcopy+=m and duplicate
        clean+=m and duplicate and recovered
        rates.extend(r for x,y,z,r in pair)
    print(name,p,len(rows),old,prevent,introduced,after,oldcopy,clean,round(gm(rates),5))
for mode,dirs in [('default',['second','confirm']),('strict',['strict'])]:
    data=defaultdict(list)
    for root in dirs:
        for r in csv.DictReader(open(Path(root)/'pairs.csv')):
            key=r['seed'],r['edit'],r['workload']
            data[key].append(tuple(float(r[k]) for k in ('main_over_prior','stable_over_prior','copy_over_prior','main_over_stable')))
    print(mode,'threshold cases old prevented introduced after old_confirmed_by_copy prevented_confirmed_by_copy speed')
    assert len(data)==1632
    for t in (1.02,1.03,1.05,1.10):
        summarize('all',list(data.values()),t)
        summarize('loop',[v for k,v in data.items() if k[2] not in apps],t)
        summarize('app',[v for k,v in data.items() if k[2] in apps],t)
