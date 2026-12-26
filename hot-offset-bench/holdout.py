from direct import *
import json
profile=json.loads(Path('results/profile.json').read_text())
sp.run(['clang','-O2','single.c','-ldl','-o','w/single'],check=True)
with open('results/holdout.csv','w') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow('seed module orig dest text bytes rotation input op speed copy'.split())
 for seed in [13591,13901,14221,14461,14831,15217,15823,16007,16649,16901,17209,17659]:
  lib=['w/single-'+v+'.so' for v in ['main','chosen','copy']]
  a=build(lib[0],seed)
  b=build(lib[1],seed,profile)
  assert a[:2]==b[:2]
  shutil.copy(lib[0],lib[2])
  for m in ['cJSON','lz4']:
   j=4 if m=='cJSON' else 3
   for i in range(3):
    rows=sp.check_output(['taskset','-c','6','w/single',str(int(m=='cJSON')),*lib[i:],*lib[:i]],stdin=open('sqlite.c','rb'),text=True)
    d=collections.defaultdict(list)
    for row in rows.splitlines():
     t,k,*v=map(int,row.split());x,y,z=v[-i:]+v[:-i];d[t,k].append([x/y,x/z])
    for (t,k),vals in d.items():
     assert len(vals)==33
     w.writerow([seed,m,a[j],b[j],*a[:2],i,t,k,*map(st.median,zip(*vals))])
    f.flush()
