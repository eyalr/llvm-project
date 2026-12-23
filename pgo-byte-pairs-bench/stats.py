import csv,statistics as st,collections,random
from pathlib import Path
rng=random.Random(109)
def ci(xs,func):
 b=sorted(func(rng.choices(xs,k=len(xs))) for _ in range(5000))
 return ' '.join('%.5f'%v for v in (func(xs),b[124],b[4874]))
for run in ['compile','paired']:
 times=collections.defaultdict(dict)
 for p in Path('results').glob('*-'+run+'.csv'):
  for r in csv.DictReader(open(p)):
   key=r['module'],p.name,r['round']
   if run=='compile':times[key]={'control':float(r['control']),'candidate':float(r['candidate'])}
   else:times[key][r['variant']]=float(r['seconds'])
 for name in sorted(set(k[0] for k in times)):
  pairs=[t for k,t in times.items() if k[0]==name and len(t)==2]
  if not pairs:continue
  print(run,name,len(pairs),*[round(st.median(p[a] for p in pairs),4) for a in ['control','candidate']],ci([p['candidate']/p['control'] for p in pairs],st.median))
data=collections.defaultdict(lambda:collections.defaultdict(list))
with open('results/lookup.csv','w') as f:
 out=csv.writer(f,lineterminator='\n')
 out.writerow('layout order operation speed copy'.split())
 for p in sorted(Path('w/look').glob('*')):
  s,o=p.name.split('-')
  tmp=collections.defaultdict(list)
  for line in p.read_text().splitlines():
   i,r,a,b,c=map(int,line.split())
   if o=='b':a,c=c,a
   tmp[i].append((a/b,a/c))
  for i,t in tmp.items():
   if len(t)!=31:continue
   ratios=list(map(st.median,zip(*t)))
   data[i][s].append(ratios);out.writerow([s,o,i,*ratios])
for i,layouts in data.items():
 rows=[list(map(st.geometric_mean,zip(*v))) for v in layouts.values() if len(v)==2]
 print('lookup',i,len(rows),ci([x for x,y in rows],st.geometric_mean),'copy',st.geometric_mean(y for x,y in rows))
