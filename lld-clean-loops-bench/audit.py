"""Independent audit of actual Jcc backedges in relocatable function sections."""
from pathlib import Path
import subprocess as sp,re,collections
from functools import lru_cache
@lru_cache(None)
def loops(obj):
    out=sp.check_output(['objdump','-wd',obj],text=True)
    found=set()
    name=None
    for l in out.splitlines():
        m=re.match(r'^[0-9a-f]+ <(.*)>:',l)
        if m:name=m[1]
        m=re.match(r'^\s*([0-9a-f]+):\s+7[0-9a-f] ([0-9a-f]{2})\s+j\w+\s+([0-9a-f]+) ',l)
        if m:
            end=int(m[1],16)+2
            start=int(m[3],16)
            if start%16==0 and 17<=end-start<=32:
                found.add((name,start))
    return found
def symbols(p):
    text=sp.check_output(['nm','-S',p],text=True)
    return {n:int(a,16) for a,s,n in re.findall(r'^([a-f0-9]+) ([a-f0-9]+) [tT] (\S+)$',text,re.M)}
def split(path,items):
    t=symbols(path)
    return {(n,o) for n,o in items if n in t and (t[n]+o)%64==48}
print('seed edit kernels_before kernels_after others_before others_after new')
for f in sorted(Path('w').glob('*/*-new.so')):
    edit=f.name[:-7]
    objects=['inputs/'+m+'.o' for m in ('kernels','lz4','cJSON','hash','sqlite')]
    ix={'bounds':2,'check':0,'compact':1}.get(edit)
    if ix is not None:objects[ix]='w/'+edit+'.o'
    elif edit!='prior':objects.append('w/'+edit+'.o')
    ks=loops(objects[0])
    allitems=set().union(*map(loops,objects))
    b=split(f.parent/(edit+'.so'),allitems)
    a=split(f,allitems)
    print(f.parent.name,edit,len(b&ks),len(a&ks),len(b-ks),len(a-ks),len(a-b))
