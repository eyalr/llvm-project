import os,sys,subprocess as sp,shlex,random,resource,statistics as st,math,csv
from pathlib import Path
base,patch,scan=map(os.path.abspath,sys.argv[1:4])
def command(ld,folder,*flags):
    cmd=['clang','-###','-fuse-ld=lld','--ld-path='+ld,'-shared','-Wl,-Bsymbolic,-z,defs',*flags,*['w/'+folder+'/'+m+'.o' for m in ('kernels','lz4','cJSON','hash','sqlite')],'-lm','-o','w/cost.so']
    return shlex.split(sp.run(cmd,capture_output=True,text=True,check=True).stderr.splitlines()[-1])
def cpu():
    r=resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.ru_utime+r.ru_stime
rng=random.Random(752)
with open('results/cost.csv','w') as f:
    out=csv.writer(f,lineterminator='\n')
    out.writerow(['objects','threads','round','main','off','metadata','scan'])
    for orig,hint in [('main','hint2'),('plain','pplain2')]:
        for threads in [1,0]:
            os.sched_setaffinity(0,[3] if threads else [0,1,2,3,5,6,7,8])
            commands=[command(base,orig),command(patch,orig),command(patch,hint,'-Wl,-mllvm,-x86-use-loop-hints'),command(scan,orig,'-Wl,-mllvm,-x86-avoid-split-loops')]
            if threads:
                for cmd in commands:cmd.append('--threads=1')
            rows=[]
            for i in range(-4,121):
                row=[0]*len(commands)
                for j in rng.sample(range(len(row)),len(row)):
                    t=cpu()
                    sp.run(commands[j],check=True)
                    row[j]=1000*(cpu()-t)
                if i>=0:
                    out.writerow([orig,threads,i,*[round(x,4) for x in row]])
                    rows.append(row)
            print(orig,threads,'median ms',*[round(st.median(x),3) for x in zip(*rows)],flush=True)
            for j in (1,2,3):
                ratios=[r[j]/r[0] for r in rows]
                samples=sorted(st.median(rng.choices(ratios,k=len(rows))) for _ in range(5000))
                print(j,'paired median, interval',*[round(x,5) for x in (st.median(ratios),samples[124],samples[4874])],flush=True)
