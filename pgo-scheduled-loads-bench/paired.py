import os,subprocess as sp,csv,re,sys
from pathlib import Path
k=sys.argv[1]
mods=['sqlite'] if k=='large' else ['hash','cJSON','kernels','lz4']
with open('results/'+k+'-paired.csv','w') as out:
 w=csv.writer(out,lineterminator='\n')
 w.writerow(['round','module','variant','cpu','seconds','prepare_s'])
 for r in range(6 if k=='large' else 8):
  for m in mods:
   jobs=[]
   for i,v in enumerate(['control','candidate'] if r%2 else ['candidate','control']):
    cpu=([3,5] if k=='large' else [2,7])[i^((r//2)%2)]
    log=Path('w',m+v+'.time')
    dst=Path('w',m+v+'.obj')
    with log.open('w') as f:
     p=sp.Popen(['taskset','-c',str(cpu),'./'+v,'-time-passes','-O3','-function-sections','-relocation-model=pic','-filetype=obj','inputs/'+m+'.bc','-o',dst],stderr=f)
    jobs.append((p,log,dst,v,cpu))
   for p,log,dst,v,cpu in jobs:
    _,s,ru=os.wait4(p.pid,0)
    p.returncode=os.waitstatus_to_exitcode(s)
    assert p.returncode==0
    assert dst.read_bytes()==Path('w','main' if v=='control' else 'candidate',m+'.o').read_bytes()
    line=next(l for l in log.read_text().splitlines() if l.strip().endswith('CodeGen Prepare'))
    times=re.findall(r'(\d+\.\d+) \(',line)
    w.writerow([r,m,v,cpu,ru.ru_utime+ru.ru_stime,times[-2] if len(times)>=2 else 0])
    out.flush()
