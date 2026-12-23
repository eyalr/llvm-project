import subprocess as sp,sys,os,random,resource,statistics as st,shlex,csv
from pathlib import Path
base,cand,ld,bc=sys.argv[1:]
def cpu():
 r=resource.getrusage(resource.RUSAGE_CHILDREN)
 return r.ru_utime+r.ru_stime
def measure(c):
 t=cpu();sp.run(c,check=True);return cpu()-t
def link(folder):
 cmd=['clang','-###','-fuse-ld=lld','--ld-path='+os.path.abspath(ld),'-shared','-Wl,-Bsymbolic,-z,defs',*[folder+'/'+m+'.o' for m in modules],'-lm','-o','w/cost.so']
 return shlex.split(sp.run(cmd,check=True,capture_output=True,text=True).stderr.splitlines()[-1])
modules='kernels lz4 cJSON hash sqlite'.split()
rng=random.Random(881)
with open('results/build.csv','w') as f:
 out=csv.writer(f,lineterminator='\n')
 out.writerow(['round','variant','codegen_s','link_s'])

 for r in range(2):
  for v in (['main','feedback'] if r else ['feedback','main']):
   folder='w/cost-'+v
   Path(folder).mkdir(exist_ok=True)
   args=[base] if v=='main' else [cand,'-x86-loop-layout=w/plain-0/addresses']
   t=sum(measure(args+['-O3','-function-sections','-relocation-model=pic','-filetype=obj',bc+'/'+m+'.bc','-o',folder+'/'+m+'.o']) for m in modules)
   cmd=link(folder)
   elapsed=st.median(measure(cmd) for i in range(9))
   target=Path('w/plain-0-'+('main' if v=='main' else 'new')+'.so')
   assert Path('w/cost.so').read_bytes()==target.read_bytes()
   out.writerow([r,v,t,elapsed]);f.flush()
