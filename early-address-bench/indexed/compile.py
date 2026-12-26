import csv,itertools,os,re,subprocess as sp
from pathlib import Path
names={'control':'main','previous':'old','candidate':'candidate'}
with open('results/compilation.csv','w') as out:
 w=csv.writer(out,lineterminator='\n')
 w.writerow(['round','module','variant','cpu','seconds','maxrss_kib','fixup_s'])
 for r,order in enumerate(itertools.permutations(names)):
  for m in ['sqlite','lz4','cJSON','hash','kernels']:
   jobs=[]
   for v,cpu in zip(order,[0,3,5]):
    log=Path('w',v+'.time')
    dst=Path('w',v+'.obj')
    with log.open('w') as f:
     p=sp.Popen(['taskset','-c',str(cpu),'./'+v,*(['-x86-early-indexed-prefetch'] if v=='candidate' else ['-x86-prefetch-indirect-loop'] if v=='previous' else []),'-time-passes','-O3','-function-sections','-relocation-model=pic','-filetype=obj','inputs/'+m+'.bc','-o',dst],stderr=f)
    jobs.append((p,log,dst,v,cpu))
   for p,log,dst,v,cpu in jobs:
    _,s,ru=os.wait4(p.pid,0)
    p.returncode=os.waitstatus_to_exitcode(s)
    assert p.returncode==0
    assert dst.read_bytes()==Path('w',names[v],m+'.o').read_bytes()
    line=next(l for l in log.read_text().splitlines() if l.strip().endswith('X86 LEA Fixup'))
    times=re.findall(r'(\d+\.\d+) \(',line)
    w.writerow([r,m,v,cpu,ru.ru_utime+ru.ru_stime,ru.ru_maxrss,times[-2] if len(times)>=2 else 0])
    out.flush()
