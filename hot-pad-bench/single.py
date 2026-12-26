import subprocess as sp,shutil,sys,statistics as st,csv,collections
from pathlib import Path
sp.run(['clang','-O2','single.c','-ldl','-o','w/single'],check=True)
with open('results/single.csv','w') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow('seed module offset size_delta rotation input op speed copy'.split())
 for seed in [13591,13901,14221,14461,14831,15217,15823,16007,16649,16901,17209,17659]:
  for m in ['cJSON','lz4']:
   addr=[]
   for v in ['main','candidate']:
    p='w/'+m+v+'.so'
    sp.run(['clang','-fuse-ld=lld','--ld-path='+sys.argv[1],'-shared','-Wl,-Bsymbolic,-z,defs,--no-call-graph-profile-sort,--shuffle-sections=.text.*='+str(seed),'w/'+v+'/'+m+'.o','-lm','-o',p],check=True)
    addr.append(int(next(l.split()[0] for l in sp.check_output(['nm',p],text=True).splitlines() if l.endswith(' parse_value' if m=='cJSON' else ' LZ4_compress_fast_extState')),16))
   lib=['w/'+m+v+'.so' for v in ['main','candidate','copy']]
   shutil.copy(lib[0],lib[2]);delta=Path(lib[1]).stat().st_size-Path(lib[0]).stat().st_size
   for i in range(3):
    rows=sp.check_output(['taskset','-c','4','w/single',str(int(m=='cJSON')),*lib[i:],*lib[:i]],stdin=open('sqlite.c','rb'),text=True)
    d=collections.defaultdict(list)
    for row in rows.splitlines():
     t,k,*v=map(int,row.split());a,b,c=v[-i:]+v[:-i];d[t,k].append([a/b,a/c])
    for (t,k),vals in d.items():
     assert len(vals)==33
     w.writerow([seed,m,addr[0]%64,delta,i,t,k,*map(st.median,zip(*vals))])
    f.flush()
