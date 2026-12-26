from pathlib import Path
import csv,statistics as st,random,subprocess as sp,sys,collections
rng=random.Random(93)
seeds=[5923,6121,6361,6547,6763,6917,7177,7411]
vs=['main','cap1','cap4','cap8','cap12']
out=csv.writer(open('results/train.csv','w'),lineterminator='\n')
out.writerow(['layout','rotation','workload']+vs[1:])
data=collections.defaultdict(list)
for seed in seeds:
 for v in vs:
  sp.run(['clang','-fuse-ld=lld','--ld-path='+sys.argv[1],'-shared','-Wl,-Bsymbolic,-z,defs,--shuffle-sections=.text.*='+str(seed),*['w/'+v+'/'+m+'.o' for m in ['kernels','lz4','cJSON','hash','sqlite']],'-lm','-o','w/'+v+'.so'],check=True)
 for r in range(2):
  order=vs.copy();rng.shuffle(order)
  n=[32768,49152][r]
  s=Path('driver.c').read_text().replace('65536',str(n)).replace('12000','7963').replace('913','1031').replace('r < 64','r < 29').replace('k < 80','k < 53').replace('i = 0; i < (NBYTES','i = 20; i < (NBYTES')
  Path('w/train.c').write_text(s)
  sp.run(['clang','-O2','w/train.c','-ldl','-o','w/train'],check=True)
  rows=sp.check_output(['taskset','-c','2','w/train',*['w/'+v+'.so' for v in order]],stdin=open('sqlite.c','rb'),text=True)
  times=collections.defaultdict(list)
  for row in rows.splitlines():
   name,_,*ts=row.split();t=dict(zip(order,map(float,ts)))
   times[name].append([t['main']/t[v] for v in vs[1:]])
  for name,samples in times.items():
   assert len(samples)==29
   med=list(map(st.median,zip(*samples)));out.writerow([seed,r,name,*med]);data[name].append(med)
for k,v in data.items():
 print(k,*['%.4f(%d/16)'%(st.geometric_mean(x),sum(a>1 for a in x)) for x in zip(*v)])
