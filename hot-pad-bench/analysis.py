import csv,collections,statistics as st,random,sys
rng=random.Random(94)
def ci(xs):
 b=sorted(st.geometric_mean(rng.choices(xs,k=len(xs))) for _ in range(3000))
 return ' '.join('%.4f'%v for v in (st.geometric_mean(xs),b[74],b[2924]))
r=csv.DictReader(open('results/'+sys.argv[1]+'.csv'))
d=collections.defaultdict(lambda:collections.defaultdict(list))
for row in r:
 d[row['workload']][row['layout']].append(list(map(float,list(row.values())[3:])))
print(r.fieldnames[3:])
for name,groups in d.items():
 vals=[list(map(st.geometric_mean,zip(*v))) for v in groups.values() if len(v)==5]
 if vals:print(name,len(vals),*[ci(v) for v in zip(*vals)])
