import sys,statistics as st,collections,glob
p=sys.argv[1]
versions=open(p+'/versions').read().split()
d=collections.defaultdict(lambda:collections.defaultdict(list))
for path in sorted(glob.glob(p+'/*.dat')):
 pad=int(path.split('-')[-1].split('.')[0])
 for l in open(path):
  n,r,*t=l.split()
  assert len(t)==len(versions)
  d[n][pad].append([float(t[0])/float(a) for a in t[1:]])
def med(rows):
 assert len(rows)==192
 return [st.median(x) for x in zip(*rows)]
def gm(rows):return [st.geometric_mean(x) for x in zip(*rows)]
def fmt(row):return ' '.join(f'{x:.4f}' for x in row)
print('workload',*versions[1:],'first_candidate_by_layout')
a={}
pads=sorted(next(iter(d.values())))
for n,by in d.items():
 assert len(by)==len(pads)
 a[n]=[med(by[k]) for k in pads]
 print(n,fmt(gm(a[n])),fmt([x[0] for x in a[n]]))
for title,ns in [('heldout',[n for n in list(d) if n not in 'compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup'.split()]),('applications',[n for n in list(d) if n in 'compress decompress json xxh64 xxh3 sql_scan sql_sort sql_lookup'.split()])]:
 if ns:
  print(title,fmt(gm([gm(a[n]) for n in ns])),fmt([st.geometric_mean(a[n][i][0] for n in ns) for i in range(len(pads))]))
