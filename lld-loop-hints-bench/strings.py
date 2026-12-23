import subprocess as sp,statistics as st,random,collections,csv
rng=random.Random(372)
expected=None
scores=collections.defaultdict(dict)
with open('results/strings.csv','w') as f:
 w=csv.writer(f,lineterminator='\n')
 w.writerow(['seed','workload','main_over_hint','main_over_copy'])
 for seed in [0,811,929,1021,1217,1321,1487,1559]:
  by=collections.defaultdict(list)
  for r in range(-2,15):
   row={}
   for v in rng.sample(['main','hint','off'],3):
    a=sp.check_output(['w/lua-%d-%s'%(seed,v),'strings.lua'],text=True)
    lines=[l.split() for l in a.splitlines()]
    z=[(n,x) for n,t,x in lines]
    if expected is None:expected=z
    assert z==expected and len(z)==5
    row[v]={n:float(t) for n,t,x in lines}
   if r>=0:
    for n,x in expected:
     by[n].append([row['main'][n]/row[v][n] for v in ['hint','off']])
  for n,xs in by.items():
   scores[n][seed]=list(map(st.median,zip(*xs)))
   w.writerow([seed,n,*scores[n][seed]])
  f.flush()
for n,x in scores.items():print(n,*map(st.geometric_mean,zip(*x.values())))
print('all',*map(st.geometric_mean,zip(*(v for x in scores.values() for v in x.values()))))
