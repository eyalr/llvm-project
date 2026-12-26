from direct import *
import json
profile={'LZ4_compress_fast_extState':32}
sp.run(['clang','-O2','single.c','-ldl','-o','w/corpus'],check=True)
with open('results/corpus.csv','w') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow('seed module orig dest text bytes rotation input op speed copy'.split())
 for seed in [0,18211,18307,18433,18617,18743,18947,19121,19207,19391,19913,20231]:
  lib=['w/corpus-'+v+'.so' for v in ['main','chosen','copy']]
  a=build(lib[0],seed);b=build(lib[1],seed,profile)
  assert a[:2]==b[:2]
  shutil.copy(lib[0],lib[2])
  for m,buf in [('source',Path('sqlite.c').read_bytes()[500000:700000]),('object',Path('w/main/sqlite.o').read_bytes()[100000:300000]),('json',b''.join(json.dumps({'key':i,'payload':i%79,'value':'some text'}).encode()+b'\n' for i in range(3200))),('random',random.Random(117).randbytes(131072))]:
   for i in range(3):
    rows=sp.check_output(['taskset','-c','6','w/corpus','0',*lib[i:],*lib[:i]],input=buf).decode().splitlines()
    d=collections.defaultdict(list)
    for row in rows:
     t,k,*v=map(int,row.split());x,y,z=v[-i:]+v[:-i];d[t,k].append([x/y,x/z])
    for (t,k),vals in d.items():
     assert len(vals)==33
     w.writerow([seed,m,a[3],b[3],*a[:2],i,t,k,*map(st.median,zip(*vals))])
    f.flush()
