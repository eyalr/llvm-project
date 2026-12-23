from pathlib import Path
import subprocess as sp,sys,os
path=os.path.abspath(sys.argv[1])
for seed in (0,11,22,33,101,203,307,409):
    flags=['-Wl,--shuffle-sections=.text.*='+str(seed)] if seed else []
    root=Path('second' if seed<100 else 'confirm','w',str(seed))
    for edit in ['api','callback','table','bounds','check','compact']:
        objects=['inputs/'+m+'.o' for m in ('kernels','lz4','cJSON','hash','sqlite')]
        ix={'bounds':2,'check':0,'compact':1}.get(edit)
        if ix is None:objects.insert(0,'w/'+edit+'.o')
        else:objects[ix]='w/'+edit+'.o'
        for mode in ('off','normal','strict'):
            args=[] if mode=='off' else ['-Wl,-mllvm,-x86-stable-layout='+str(root/'layout')]
            if mode=='strict':args+=['-Wl,-mllvm,-x86-stable-layout-strict']
            sp.run(['clang','-fuse-ld=lld','--ld-path='+path,'-shared','-Wl,-Bsymbolic,-z,defs',*flags,*args,*objects,'-lm','-o','w/recheck.so'],check=True)
            folder=Path('strict/w',str(seed)) if mode=='strict' else root
            expected=folder/(edit+('.so' if mode=='off' else '-stable.so'))
            assert expected.read_bytes()==Path('w/recheck.so').read_bytes(),(expected,mode)
    print(seed,'ok',flush=True)
