import csv,statistics as st,collections,random
from pathlib import Path
rng=random.Random(109)
def ci(xs,func=st.geometric_mean):
 b=sorted(func(rng.choices(xs,k=len(xs))) for _ in range(5000))
 return ' '.join('%.5f'%v for v in (func(xs),b[124],b[4874]))
print('runtime: main/variant, bootstrap by layout')
for k in ['lookup','hold','repeat']:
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
    if len(t)!={'lookup':31,'hold':21,'repeat':25}[k]:continue
    ratios=list(map(st.median,zip(*t)))
    data[i][seed].append(ratios)
    out.writerow([seed,'-'.join(order),i,*ratios])
 for i,layouts in data.items():
  rows=[list(map(st.geometric_mean,zip(*v))) for v in layouts.values() if len(v)==(3 if k=='repeat' else 6)]
  assert len(rows)==8
  print(k,i,len(rows),'new',ci([x for x,y in rows]),'old',ci([y for x,y in rows]),
        'new_vs_old',ci([x/y for x,y in rows]),
        'new_vs_both',ci([x/y**0.5 for x,y in rows]))
print('compile process CPU and RSS: candidate / comparator. Median ratios and paired bootstrap by round.')
results=collections.defaultdict(dict)
for row in csv.DictReader(open('results/compilation.csv')):
 results[row['module'],int(row['round'])][row['variant']]=row
for name in sorted(set(n for n,r in results)):
 pairs=[p for (n,r),p in results.items() if n==name and len(p)==3]
 assert len(pairs)==6
 for col in ['seconds','maxrss_kib','fixup_s']:
  vals=lambda v:[float(p[v][col]) for p in pairs]
  print(name,col,len(pairs),'medians main previous new',*[round(st.median(vals(v)),6) for v in ['control','previous','candidate']],end=' ')
  for cmp in ['control','previous']:
   x=[a/b for a,b in zip(vals('candidate'),vals(cmp)) if b]
   if x:print(cmp,ci(x,st.median),end=' ')
  print()
print('sum over five modules, paired process CPU ratios')
for cmp in ['control','previous']:
 def cpu(r,v):return sum(float(p[v]['seconds']) for (n,k),p in results.items() if r==k)
 ratios=[cpu(r,'candidate')/cpu(r,cmp) for r in range(6) if sum(k==r and len(p)==3 for (n,k),p in results.items())==5]
 if ratios:print(cmp,len(ratios),ci(ratios,st.median))
