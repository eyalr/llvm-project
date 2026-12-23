import csv,os,time,resource,sys,shlex,subprocess as sp,random,statistics as st
from pathlib import Path
base,patch=map(os.path.abspath,sys.argv[1:3])
rng=random.Random(6255)
def command(ld,folder):
    opts=['clang','-Wl,--threads=1','-###','-fuse-ld=lld','--ld-path='+ld]
    if folder.startswith('lua-'):
        opts.extend([*sorted(str(p) for p in Path('w',folder).glob('*.o')),'-lm','-ldl'])
    else:
        opts.extend(['-shared','-Wl,-Bsymbolic,-z,defs',*['w/'+folder+'/'+m+'.o' for m in ('kernels','lz4','cJSON','hash','sqlite')],'-lm'])
    return shlex.split(sp.run(opts+['-o','w/testlink'],capture_output=True,text=True,check=True).stderr.splitlines()[-1])
def cpu():
    r=resource.getrusage(resource.RUSAGE_CHILDREN)
    return r.ru_utime+r.ru_stime
with open('results/final-pinned.csv','w') as f:
    out=csv.writer(f,lineterminator='\n')
    out.writerow(['objects','round','cpu_ms_main','cpu_ms_hint','wall_ms_main','wall_ms_hint'])
    cmds={k:[command(base,k),command(patch,h)] for k,h in [('lua-main','lua-hint'),('main','hint2'),('plain','pplain2')]}
    rows={k:[] for k in cmds}
    for i in range(-5,151):
        for k in rng.sample(list(cmds),len(cmds)):
            row=[0]*4
            for j in rng.sample([0,1],2):
                c=cpu()
                t=time.perf_counter()
                sp.run(cmds[k][j],check=True)
                row[j+2]=1000*(time.perf_counter()-t)
                row[j]=1000*(cpu()-c)
            if i>=0:
                rows[k].append(row)
                out.writerow([k,i,*[round(x,5) for x in row]])
    for k,x in rows.items():
        for j in [0,2]:
            rat=[r[j+1]/r[j] for r in x]
            samp=sorted(st.median(rng.choices(rat,k=len(rat))) for i in range(5000))
            print(k,'cpu' if not j else 'wall','main and candidate medians (ms), paired ratio, interval',*[round(z,5) for z in (st.median(r[j] for r in x),st.median(r[j+1] for r in x),st.median(rat),samp[124],samp[4874])],flush=True)
