import csv,statistics as st,collections,random
from pathlib import Path
rng=random.Random(109)
def ci(xs,func=st.geometric_mean):
 b=sorted(func(rng.choices(xs,k=len(xs))) for _ in range(5000))
 return ' '.join('%.5f'%v for v in (func(xs),b[124],b[4874]))
print('runtime: main/variant, bootstrap by layout')
for k in ['lookup','hold']:
 data=collections.defaultdict(lambda:collections.defaultdict(list))
 with open('results/'+k+'.csv','w') as f:
  out=csv.writer(f,lineterminator='\n')
  out.writerow('layout order operation new old'.split())
  for p in sorted(Path('w/'+k).glob('*')):
   seed,*order=p.name.split('-')
   tmp=collections.defaultdict(list)
   for line in p.read_text().splitlines():
    i,r,*times=map(int,line.split())
    t=dict(zip(order,times))
    tmp[i].append((t['main']/t['new'],t['main']/t['old']))
   for i,t in tmp.items():
    if len(t)!=(21 if k=='hold' else 31):continue
    ratios=list(map(st.median,zip(*t)))
    data[i][seed].append(ratios)
    out.writerow([seed,'-'.join(order),i,*ratios])
 for i,layouts in data.items():
  rows=[list(map(st.geometric_mean,zip(*v))) for v in layouts.values() if len(v)==6]
  if rows:print(k,i,len(rows),'new',ci([x for x,y in rows]),'old',ci([y for x,y in rows]))
print('backend CPU: candidate/control, median paired ratio and bootstrap by pair')
times=collections.defaultdict(dict)
for p in Path('results').glob('*-paired.csv'):
 for r in csv.DictReader(open(p)):
  for field in ['seconds','prepare_s']:
   times[('sqlite_idle' if p.name.startswith('isolated') else r['module']),field,r['round']][r['variant']]=float(r[field])
for name,field in sorted(set(k[:2] for k in times)):
 pairs=[t for k,t in times.items() if k[:2]==(name,field) and len(t)==2 and t['control']]
 if pairs:print(name,field,len(pairs),ci([p['candidate']/p['control'] for p in pairs],st.median))
