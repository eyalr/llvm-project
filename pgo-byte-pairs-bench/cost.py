from pathlib import Path
import random,csv,subprocess as sp,statistics as st,resource,sys
rng=random.Random(719+int(sys.argv[2]) if len(sys.argv)>2 else 719)
k=sys.argv[1]
modules=['sqlite'] if k=='big' else ['kernels','cJSON','hash','lz4']
def cpu():
 r=resource.getrusage(resource.RUSAGE_CHILDREN)
 return r.ru_utime+r.ru_stime
def run(v,m):
 p=Path('w',k+(sys.argv[2] if len(sys.argv)>2 else '')+'-'+v+'.o')
 t=cpu()
 sp.run(['./'+v,'-O3','-function-sections','-relocation-model=pic','-filetype=obj','inputs/'+m+'.bc','-o',p],check=True)
 elapsed=cpu()-t
 assert p.read_bytes()==Path('w','main' if v=='control' else 'candidate',m+'.o').read_bytes()
 return elapsed
with open('results/'+k+(sys.argv[2] if len(sys.argv)>2 else '')+'-compile.csv','w') as f:
 out=csv.writer(f,lineterminator='\n');out.writerow(['round','module','control','candidate'])
 for r in range(1 if k=='big' else 15):
  for m in rng.sample(modules,len(modules)):
   d={v:run(v,m) for v in rng.sample(['control','candidate'],2)}
   out.writerow([r,m,d['control'],d['candidate']]);f.flush()
