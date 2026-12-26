from pathlib import Path
import csv,statistics as st,random,subprocess as sp,sys,collections,shutil
rng=random.Random(119)
seeds=[9113,9323,9461,9533,9697,9833,9967,10079]
vs=['main','candidate','sqliteonly','cap4','copy']
with open('results/confirm.csv','w') as f:
 out=csv.writer(f,lineterminator='\n')
 out.writerow(['layout','rotation','workload']+vs[1:])
 for seed in seeds:
  for v in vs[:-1]:
   objs=[]
   for m in ['kernels','lz4','cJSON','hash','sqlite']:
    sel=v if v!='sqliteonly' else ('candidate' if m=='sqlite' else 'main')
    objs.append('w/'+sel+'/'+m+'.o')
   sp.run(['clang','-fuse-ld=lld','--ld-path='+sys.argv[1],'-shared','-Wl,-Bsymbolic,-z,defs,--shuffle-sections=.text.*='+str(seed),*objs,'-lm','-o','w/check-'+v+'.so'],check=True)
  shutil.copy('w/check-main.so','w/check-copy.so')
  order=vs.copy();rng.shuffle(order)
  for r in range(5):
   order=order[1:]+order[:1]
   s=Path('driver.c').read_text().replace('65536',str([8192,16384,28672,40960,57344][r])).replace('12000','17671').replace('913','1171').replace('r < 64','r < 23').replace('k < 80','k < 67').replace('i = 0; i < (NBYTES','i = 20; i < (NBYTES')
   Path('w/check.c').write_text(s)
   sp.run(['clang','-O2','w/check.c','-ldl','-o','w/check'],check=True)
   rows=sp.check_output(['taskset','-c','7','w/check',*['w/check-'+v+'.so' for v in order]],stdin=open('sqlite.c','rb'),text=True)
   times=collections.defaultdict(list)
   for row in rows.splitlines():
    name,_,*ts=row.split();t=dict(zip(order,map(float,ts)))
    times[name].append([t['main']/t[v] for v in vs[1:]])
   for name,samples in times.items():
    assert len(samples)==23
    out.writerow([seed,r,name,*map(st.median,zip(*samples))])
   f.flush()
