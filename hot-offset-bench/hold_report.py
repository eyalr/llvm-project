exec(open('report.py').read().split('links={')[0])
d=co.defaultdict(lambda:co.defaultdict(list))
for r in read('holdout'):
 for sub in ['all','moved' if r['orig']!=r['dest'] else 'same']:
  d[r['op'],sub][r['seed']].append([float(r['speed']),float(r['copy'])])
for k,rows in sorted(d.items()):
 assert all(len(v)==12 for v in rows.values())
 print(k,len(rows),*[ci(x) for x in zip(*map(group,rows.values()))])
