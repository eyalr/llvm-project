"""Time ratios are edited/main-before-edit. Require confirmation on both CPUs."""
from pathlib import Path
from collections import defaultdict, Counter
from statistics import median, geometric_mean as gm
import csv,sys
mode=sys.argv[1]
cpus=('1','4') if mode=='confirm' else ('2','5')

apps=set("compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup".split())
held=set("join distinct like recursive range order".split())
def group(n):
    return 'apps' if n in apps else 'held' if n in held else 'loop'
data=defaultdict(lambda:defaultdict(list))
for p in sorted(Path('times').glob('*.dat')):
    seed,edit,cpu,driver=p.stem.split('-')
    for line in p.read_text().splitlines():
        name,r,*v=line.split()
        a,b,c,d=map(float,v[::-1] if cpu==cpus[1] else v)
        data[seed,edit,name][cpu].append((b/a,c/a,d/a,b/c,b/d))
assert len(data)==(8 if mode=="strict" else 4)*6*34
rows={}
for key,by in data.items():
    assert set(by)==set(cpus) and all(len(v)==32 for v in by.values())
    rows[key]=[[median(c) for c in zip(*by[cpu])] for cpu in cpus]
def classify(v,t,col=1):
    # A confirmed loss must exceed the cost threshold in both orders.
    old=all(x[0]>t for x in v)
    new=all(x[col]>t for x in v)
    better=all(x[col]<=t for x in v)
    safe=all(x[0]<=t for x in v)
    if old and new:return 'persistent'
    if old and better:return 'prevented'
    if old:return 'unresolved'
    if safe and new:return 'introduced'
    if new:return 'new-uncertain'
    return 'other'
with open('pairs.csv','w') as f:
    w=csv.writer(f)
    w.writerow('seed edit workload cpu main_over_prior stable_over_prior copy_over_prior main_over_stable main_over_copy classification'.split())
    for k,v in rows.items():
        for cpu,x in zip(cpus,v):w.writerow([*k,cpu,*[round(a,6) for a in x],classify(v,1.03)])
def show(title,v,t=1.03):
    c=Counter(classify(x,t) for x in v)
    orig=sum(c[s] for s in ['prevented','persistent','unresolved'])
    after=sum(c[s] for s in ['introduced','persistent','new-uncertain'])
    copy=Counter(classify(x,t,2) for x in v)
    print(title,len(v),orig,c['prevented'],c['persistent'],c['unresolved'],c['introduced'],c['new-uncertain'],after,copy['prevented'],copy['introduced'],
          '%.5f %.5f'%(gm(y[3] for x in v for y in x),gm(y[4] for x in v for y in x)))
print('set cases old prevented persistent unresolved introduced new-uncertain after copy-prevented copy-introduced speed copy-speed')
for t in (1.02,1.03,1.05,1.10):show(str(t),rows.values(),t)
for title in ('loop','apps','held'):
    show(title,[v for k,v in rows.items() if group(k[2])==title])
for e in sorted(set(k[1] for k in rows)):show(e,[v for k,v in rows.items() if k[1]==e])
for n in sorted(set(k[2] for k in rows)):show(n,[v for k,v in rows.items() if k[2]==n])
sizes=list(csv.DictReader(open('sizes.txt'),delimiter=' '))
assert len(sizes)==(48 if mode=="strict" else 24)
for key in ['displaced','restored','introduced','kernels_displaced','kernels_restored']:
    print(key,sum(int(r[key]) for r in sizes))
