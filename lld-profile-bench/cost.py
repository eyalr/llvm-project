import subprocess as sp,random,resource,statistics as st,shlex
from pathlib import Path
cmd=['clang','-###','-fuse-ld=lld','-shared','-Wl,-Bsymbolic,-z,defs,--threads=1,--shuffle-sections=.text.*=44',*['inputs/'+f+'.o' for f in ['kernels','lz4','cJSON','hash','sqlite']],'-lm','-o','cost.so']
args=shlex.split(sp.check_output(cmd,stderr=sp.STDOUT,text=True).splitlines()[-1])[1:]
p=['-mllvm','-x86-redistribute-padding']
opts=[['./base/ld.lld'],['./finalld/ld.lld'],['./quick/ld.lld']+p+['-mllvm','-x86-exchange-neighbors'],['./finalld/ld.lld']+p+['-mllvm','-x86-padding-profile=hybrid.profile']]
def cpu():
 u=resource.getrusage(resource.RUSAGE_CHILDREN)
 return u.ru_utime+u.ru_stime
random.seed(319)
times=[]
for r in range(55):
 row=[0]*len(opts)
 for v in random.sample(range(len(opts)),len(opts)):
  t=cpu()
  sp.check_call(opts[v]+args)
  row[v]=1000*(cpu()-t)
 if r>=5: times.append(row)
print('main disabled unguided guided')
for row in times:print(*[round(t,4) for t in row])
print('median ms',*[round(st.median(col),4) for col in zip(*times)])
print('paired overhead (%)',*[round(100*(st.median(t[i]/t[0] for t in times)-1),2) for i in range(4)])
