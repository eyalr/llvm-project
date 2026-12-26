import collections as co,csv,statistics as st,random,json
from pathlib import Path
rng=random.Random(85)
def ci(xs,func=st.geometric_mean):
 b=sorted(func(rng.choices(xs,k=len(xs))) for _ in range(4000))
 return '%.5f [%.5f,%.5f]'%(func(xs),b[99],b[3899])
def read(key):return csv.DictReader(open('results/'+key+'.csv'))
def group(rows):return list(map(st.geometric_mean,zip(*rows)))
links={(r['seed'],r['variant']):r for r in read('links')}
for name,want in json.load(open('results/profile.json')).items():
 pairs=[(int(r[name]),int(links[s,'chosen'][name])) for (s,v),r in links.items() if v=='main']
 print(name,'already',sum(a%64==want for a,b in pairs),'moved',sum(a!=b for a,b in pairs),'missed',sum(b%64!=want for a,b in pairs))
d=co.defaultdict(lambda:co.defaultdict(list))
for stage in ['driver','held']:
 for r in read(stage):
  d[r['work']][r['seed']].append([float(r[v]) for v in ['chosen','allzero','copy']])
print('Speed: chosen, allzero, identical copy')
sets=co.defaultdict(list)
for name,rows in d.items():
 z={k:group(v) for k,v in rows.items() if len(v)==4}
 if z:
  for seed,values in z.items():sets[seed].append(values)
  print(name,len(z),*[ci(x) for x in zip(*z.values())])
  target={'compress':'LZ4_compress_fast_extState','json':'parse_value'}.get(name)
  if target:
   moved=[v[0] for k,v in z.items() if links[k,'main'][target]!=links[k,'chosen'][target]]
   if moved:print('  moved',len(moved),ci(moved))
if len(d)==14:
 allrows=[group(v) for v in sets.values() if len(v)==14]
 if allrows:print('overall',len(allrows),*[ci(x) for x in zip(*allrows)])
 if len(sets['0'])==14:print('default',group(sets['0']))
t=co.defaultdict(lambda:co.defaultdict(dict))
for r in read('direct'):t[r['seed']][r['round']][r['variant']]=int(r['cpu_us'])
for v in ('chosen','off'):
 vals=[st.median(round[v]/round['main'] for round in s.values()) for s in t.values() if len(s)==12]
 print(v,'link CPU / main',len(vals),ci(vals))
for v in ('main','off','chosen'):
 print(v,'median CPU us',st.median(round[v] for s in t.values() for round in s.values()))
