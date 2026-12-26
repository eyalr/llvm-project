import csv,statistics as st,collections,random
rng=random.Random(7823)
def ci(xs):
 b=sorted(st.geometric_mean(rng.choices(xs,k=len(xs))) for _ in range(5000))
 return ' '.join('%.5f'%v for v in (st.geometric_mean(xs),b[124],b[4874]))
for k in (16,19):
 data=collections.defaultdict(list)
 with open('results/extra%d.csv'%k) as f:
  for r in csv.DictReader(f):
   data[r['layout'],int(r['op'])].append([float(r[x]) for x in ['main_over_new','nop_over_new']])
 assert len(data)==18 and all(len(v)==3 for v in data.values())
 for i in range(3):
  z=[list(map(st.geometric_mean,zip(*v))) for (seed,j),v in data.items() if j==i]
  print(1<<k,i,'main/new',ci([x for x,y in z]),'nop/new',ci([y for x,y in z]))
