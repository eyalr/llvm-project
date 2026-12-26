exec(open('report.py').read().split('links={')[0])
d=co.defaultdict(lambda:co.defaultdict(list))
for r in read('corpus'):
 for sub in ['all',r['module']]:
  d[r['op'],sub][r['seed']].append([float(r['speed']),float(r['copy'])])
for k,rows in sorted(d.items()):
 assert len(rows)==12 and all(len(v)==(48 if k[1]=='all' else 12) for v in rows.values())
 print(k,len(rows),*[ci(x) for x in zip(*map(group,rows.values()))])
