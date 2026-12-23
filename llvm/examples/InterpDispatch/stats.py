import sys,statistics as st,collections
vs=sys.argv[2:];d=collections.defaultdict(list)
for l in open(sys.argv[1]):
 r,n,*t=l.split();assert len(t)==len(vs)
 d[n].append([float(t[0])/float(x) for x in t[1:]])
print('workload',*vs[1:])
def fmt(xs):return ' '.join('%.4f'%x for x in xs)
rows=[]
for n,g in d.items():
 rows.append([st.median(z) for z in zip(*g)])
 print(n,fmt(rows[-1]))
for n,g in [('all',rows),('related',rows[:3]),('held',rows[3:])]:
 if g:print(n,fmt(st.geometric_mean(x) for x in zip(*g)))
