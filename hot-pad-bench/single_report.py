exec(open('analysis.py').read().split('r=csv.DictReader')[0])
d=collections.defaultdict(lambda:collections.defaultdict(list))
sizes=collections.defaultdict(dict)
for r in csv.DictReader(open('results/single.csv')):
 k=int(r['op']); t=int(r['input']);seed=r['seed']
 sizes[r['module']][seed]=int(r['size_delta'])
 for a in (t,'all'): d[k,a][seed].append((float(r['speed']),float(r['copy'])))
for k,ss in d.items():
 z=[list(map(st.geometric_mean,zip(*v))) for v in ss.values() if len(v)==(12 if k[1]=='all' else 3)]
 if z:print(k,len(z),*[ci(xs) for xs in zip(*z)])
for m,sz in sizes.items():print(m,collections.Counter(sz.values()))
