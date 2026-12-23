import collections,csv,sys,statistics as st
from pathlib import Path
from statistics import geometric_mean as gm
data=collections.defaultdict(lambda:collections.defaultdict(list))
for path in sorted(Path('times').glob('*.dat')):
    seed,edit,cpu,d=path.stem.split('-')
    for line in path.read_text().splitlines():
        name,r,*numbers=line.split()
        a,b,c,e,f=map(float,numbers[::-1] if cpu in ('4','5') else numbers)
        data[seed,edit,name][cpu].append((c/a,e/b,e/a,f/a,c/e,a/b,c/f))
assert len(data)==1632
rows={}
with open('pairs.csv','w') as out:
    w=csv.writer(out,lineterminator='\n')
    w.writerow('seed edit workload cpu main_loss_ratio candidate_loss_ratio candidate_over_main_prior copy_loss_ratio speed original_speed copy_speed'.split())
    for key,cpu_data in data.items():
        assert len(cpu_data)==2
        rows[key]=[]
        for cpu,raw in cpu_data.items():
            assert len(raw)==32
            med=list(map(st.median,zip(*raw)))
            w.writerow([*key,cpu,*[round(x,6) for x in med]])
            rows[key].append(med)
def summarize(label,keys,t):
    old=new=recovered=intro=clean=confirmed=copy=0
    allratios=[]
    for k in keys:
        pair=rows[k]
        def loss(i):return all(x[i]>t for x in pair)
        def safe(i):return all(x[i]<=t for x in pair)
        old+=loss(0)
        new+=loss(1)
        intro+=safe(0) and loss(1)
        recovered+=loss(0) and safe(1)
        clean+=loss(0) and safe(1) and safe(2)
        copy+=loss(0) and loss(3)
        confirmed+=loss(0) and loss(3) and safe(1) and safe(2)
        allratios+=pair
    print(label,t,len(keys),old,new,recovered,intro,clean,copy,confirmed,
          *[round(gm(x[i] for x in allratios),5) for i in [4,5,6]])
apps=set('compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup join distinct like recursive range order'.split())
print('group threshold cases main remaining prevented introduced absolute copy_confirmed absolute_confirmed speed original_speed copy_speed')
for t in (1.02,1.03,1.05,1.1):
    summarize('all',list(rows),t)
    for g in ('loops','applications'):
        summarize(g,[k for k in rows if (k[2] in apps)==(g=='applications')],t)
for label in ['initial','additional']:
    summarize(label,[k for k in rows if (int(k[0])<100)==(label=='initial')],1.03)
for idx in [1,2]:
    for label in sorted({k[idx] for k in rows}):
        summarize(label,[k for k in rows if k[idx]==label],1.03)
