from pathlib import Path
import subprocess as sp, os, sys
base,patch=map(os.path.abspath,sys.argv[1:3])
def size(path):
    out=sp.check_output(['size','-A',path],text=True)
    return int(next(l.split()[1] for l in out.splitlines() if l.startswith('.text '))),path.stat().st_size
def link(ld,p,objects,extra=[]):
    sp.run(['clang','-fuse-ld=lld','--ld-path='+ld,'-shared','-Wl,-Bsymbolic,-z,defs',*args,*extra,*objects,'-lm','-o',p],check=True)
print('seed edit text file text_delta file_delta changed')
for seed in [0,11,22,33,101,203,307,409]:
    args=['-Wl,--shuffle-sections=.text.*='+str(seed)] if seed else []
    folder=Path('w',str(seed))
    folder.mkdir(exist_ok=True)
    for edit in ['prior','api','callback','table','bounds','check','compact']:
        objects=['inputs/'+m+'.o' for m in ['kernels','lz4','cJSON','hash','sqlite']]
        ix={'bounds':2,'check':0,'compact':1}.get(edit)
        if ix is not None:objects[ix]='w/'+edit+'.o'
        elif edit!='prior':objects.insert(0,'w/'+edit+'.o')
        main=folder/(edit+'.so')
        candidate=folder/(edit+'-new.so')
        off=folder/'off.so'
        link(base,main,objects)
        link(patch,off,objects)
        assert off.read_bytes()==main.read_bytes()
        link(patch,candidate,objects,['-Wl,-mllvm,-x86-avoid-split-loops'])
        a,b=size(main),size(candidate)
        print(seed,edit,*a,b[0]-a[0],b[1]-a[1],int(main.read_bytes()!=candidate.read_bytes()),flush=True)
        assert a==b
