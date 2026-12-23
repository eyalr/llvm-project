from pathlib import Path
import subprocess as sp, re, os, sys, collections
base,patch=map(os.path.abspath,sys.argv[1:3])
mods=['kernels','lz4','cJSON','hash','sqlite']
edits=['api','callback','table','bounds','check','compact']
mode=sys.argv[3]
seeds=[0,11,22,33] if mode!='confirm' else []
if mode!='second':seeds += [101,203,307,409]
def obj(m):return 'inputs/'+m+'.o'
def symbols(p):
    out=sp.check_output(['nm','-S',p],text=True)
    return {n:(int(a,16),int(s,16)) for a,s,n in re.findall(r'^([a-f0-9]+) ([a-f0-9]+) [tT] (\S+)$',out,re.M)}
def sections():
    d={}
    for m in mods:
        text=sp.check_output(['objdump','-h',obj(m)],text=True)
        for sec,size in re.findall(r'^\s*\d+\s+(\.text\.\S+)\s+([a-f0-9]+)',text,re.M):
            name=re.sub(r'^\.text\.(?:(?:hot|unlikely|startup|exit|unknown)\.)?', '',sec)
            assert name not in d
            d[name]=(sec,int(size,16),m)
    return d
def sizes(p):
    text=sp.check_output(['size','-A',p],text=True)
    return int(next(line.split()[1] for line in text.splitlines() if line.startswith('.text '))),p.stat().st_size
def link(ld,path,objects,extra=[]):
    args=['-Wl,--shuffle-sections=.text.*='+str(seed)] if seed else []
    sp.run(['clang','-fuse-ld=lld','--ld-path='+ld,'-shared','-Wl,-Bsymbolic,-z,defs',*args,*extra,*objects,'-lm','-o',path],check=True)
d=sections()
print('seed edit text file text_delta file_delta displaced restored introduced kernels_displaced kernels_restored')
for seed in seeds:
    folder=Path('w',str(seed))
    folder.mkdir(exist_ok=True)
    prior=folder/'prior.so'
    link(base,prior,list(map(obj,mods)))
    old=symbols(prior)
    profile=folder/'layout'
    with profile.open('w') as f:
        for n,(sec,size,m) in d.items():
            if n in old and old[n][1]==size:
                print(sec,size,old[n][0]%64,1,file=f)
    flags=['-Wl,-mllvm,-x86-stable-layout='+str(profile)]
    if mode=='strict':flags.append('-Wl,-mllvm,-x86-stable-layout-strict')
    link(patch,folder/'noop.so',list(map(obj,mods)),flags)
    assert prior.read_bytes()==(folder/'noop.so').read_bytes()
    for edit in edits:
        objects=list(map(obj,mods))
        ix={'bounds':2,'check':0,'compact':1}.get(edit)
        if ix is None:objects.insert(0,'w/'+edit+'.o')
        else:objects[ix]='w/'+edit+'.o'
        main=folder/(edit+'.so')
        stable=folder/(edit+'-stable.so')
        link(base,main,objects)
        link(patch,stable,objects,flags)
        a,b=sizes(main),sizes(stable)
        assert a==b,(a,b)
        x,y=symbols(main),symbols(stable)
        assert x.keys()==y.keys()
        def moved(t):
            return {n for n,(addr,size) in t.items() if n in old and size==old[n][1] and (addr-old[n][0])%64}
        before,after=moved(x),moved(y)
        assert not after-before
        if mode=='strict':
            assert all((x[n][0]-y[n][0])%64==0 for n in after)
        ks={n for n,(_,_,m) in d.items() if m=='kernels'}
        print(seed,edit,*a,b[0]-a[0],b[1]-a[1],len(before),len(before-after),len(after-before),len(before&ks),len((before-after)&ks),flush=True)
