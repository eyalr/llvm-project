from pathlib import Path
import subprocess as sp,statistics as st,csv
for site in ['cell','index']:
 src=Path(site+'.s').read_text().replace('$127,ticks_left','$251,ticks_left')
 Path('resample.s').write_text(src)
 sp.run(['clang','-shared','-fPIC','-fuse-ld=lld','-Wl,-Bsymbolic,-z,defs','resample.s','-lm','-o',site+'251.so'],check=True)
with open('results/survey.csv','w') as f:
 w=csv.writer(f,lineterminator='\n')
 w.writerow('rows site op sample_count excess64 p95 ticks_remaining checksum'.split())
 for k in [12,16,17,18,19]:
  src=Path('collect.c').read_text().replace('262144',str(1<<k)).replace('x >> 14','x >> '+str(32-k)).replace('r+93281','r+74922').replace('r<100','r<45').replace('*left=91','*left=149').replace('%lu\\n",argv[1],k,*n,*drops,sum','%lu %u\\n",argv[1],k,*n,*drops,sum,*left')
  Path('resample.c').write_text(src)
  sp.run(['clang','-O2','resample.c','-ldl','-o','resample'],check=True)
  sums={}
  for site in ['cell','index']:
   r=sp.run(['taskset','-c','4','./resample','./'+site+'251.so'],text=True,capture_output=True,check=True)
   for line in r.stderr.splitlines():
    _,op,n,drop,total,remain=line.split()
    vals=sorted(int(x)-int(y) for i,x,y in csv.reader(r.stdout.splitlines()) if i==op)
    assert len(vals)==int(n) and sums.setdefault(op,total)==total
    if op=='1':assert remain=='149' and n==drop=='0'
    w.writerow([1<<k,site,op,n,sum(t>=64 for t in vals),vals[int(len(vals)*.95)] if vals else '',remain,total])
    f.flush()
