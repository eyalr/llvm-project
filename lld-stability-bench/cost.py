"""Measure linker process CPU with a prebuilt layout map and warm inputs."""
import os,sys,subprocess as sp,shlex,random,resource,statistics as st
from pathlib import Path
patch=os.path.abspath(sys.argv[1])
def command(flags):
    cmd=['clang','-###','-fuse-ld=lld','--ld-path='+patch,'-shared','-Wl,-Bsymbolic,-z,defs',*flags,'w/api.o',
         *['inputs/'+m+'.o' for m in ('kernels','lz4','cJSON','hash','sqlite')],'-lm','-o','w/cost.so']
    return shlex.split(sp.run(cmd,capture_output=True,text=True,check=True).stderr.splitlines()[-1])
args=['-Wl,-mllvm,-x86-stable-layout=second/w/0/layout']
commands=[command([]),command(args),command(args+['-Wl,-mllvm,-x86-stable-layout-strict'])]
def cpu():
    r=resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.ru_utime+r.ru_stime
rng=random.Random(752)
times=[[],[],[]]
for i in range(-2,21):
    for j in rng.sample(range(3),3):
        t=cpu()
        sp.run(commands[j],check=True)
        elapsed=cpu()-t
        if i>=0:times[j].append(1000*elapsed)
print('median process CPU ms, disabled, normal, strict',*[round(st.median(x),3) for x in times])
