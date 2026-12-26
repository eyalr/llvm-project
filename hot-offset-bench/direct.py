from pathlib import Path
import subprocess as sp,sys,os,random,statistics as st,collections,csv,shlex,shutil
targets=['sqlite3VdbeExec','LZ4_compress_fast_extState','parse_value']
objs=['w/main/'+m+'.o' for m in ['kernels','lz4','cJSON','hash','sqlite']]
args=shlex.split(sp.run(['clang','-###','-fuse-ld=lld','--ld-path='+str(Path('stock/ld.lld').resolve()),'-shared','-Wl,-Bsymbolic,-z,defs',*objs,'-lm','-o','w/tmp.so'],capture_output=True,text=True,check=True).stderr.splitlines()[-1])[1:]
def cmd(dst,seed,profile=None):
 a=['stock/ld.lld' if profile is None else 'native/ld.lld','--threads=1']
 if profile:
  for key,value in profile.items():a+=[f'--hot-section-offset=.text.hot.{key}:{value}']
 if seed:a+=['--no-call-graph-profile-sort','--shuffle-sections=.text.*='+str(seed)]
 return a+[dst if x=='w/tmp.so' else x for x in args]
def addresses(file):
 d={l.split()[-1]:int(l.split()[0],16) for l in sp.check_output(['nm',file],text=True).splitlines() if l.split()[-1] in targets}
 return [d[n] for n in targets]
def size(f):
 return [int(next(l.split()[1] for l in sp.check_output(['size','-A',f],text=True).splitlines() if l.split() and l.split()[0]=='.text')),Path(f).stat().st_size]
def build(dst,seed,profile=None):
 sp.run(cmd(dst,seed,profile),check=True)
 return size(dst)+addresses(dst)
def driver(stage,src,rounds):
 src=src.replace('i = 0; i < (NBYTES','i = 20; i < (NBYTES').replace('r < 64','r < '+str(rounds))
 Path('w/'+stage+'.c').write_text(src)
 sp.run(['clang','-O2','w/'+stage+'.c','-ldl','-o','w/'+stage],check=True)
def run(stage,paths,order,cpu,rounds):
 lines=sp.check_output(['taskset','-c',str(cpu),'w/'+stage,*[paths[i] for i in order]],stdin=open('sqlite.c','rb'),text=True)
 d=collections.defaultdict(list)
 for row in lines.splitlines():
  k,_,*ts=row.split()
  t=dict(zip(order,map(float,ts)))
  d[k].append([t[0]/t[v] for v in range(1,len(paths))])
 for k,v in d.items():
  assert len(v)==rounds
  yield k,list(map(st.median,zip(*v)))
