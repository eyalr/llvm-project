import csv,collections,statistics as st,random,math
rng=random.Random(350)
def ci(xs):
 b=sorted(st.geometric_mean(rng.choices(xs,k=len(xs))) for _ in range(5000))
 return ' '.join('%.5f'%v for v in (st.geometric_mean(xs),b[124],b[4874]))
for k in (18,19):
 d=collections.defaultdict(list)
 for r in csv.DictReader(open('results/paired%d.csv'%k)):
  h,n,c=[int(r[v]) for v in ('hint','nop','control')]
  d[r['variant'],r['op'],r['seed']].append((math.sqrt(n*c)/h,n/c))
 assert len(d)==48 and all(len(v)==24 for v in d.values())
 for name in ('new','old'):
  for op in '012':
   z=[list(map(st.median,zip(*v))) for (a,b,s),v in d.items() if a==name and b==op]
   print(1<<k,name,op,'nop/hint',ci([x for x,y in z]),'control',ci([y for x,y in z]))
