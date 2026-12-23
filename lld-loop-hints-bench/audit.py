from pathlib import Path
import subprocess as sp,struct,re
def syms(p):
    text=sp.check_output(['nm','-n',p],text=True)
    return {n:int(a,16) for a,n in re.findall(r'^([a-f0-9]+) [tT] (\S+)$',text,re.M)}
def records(p):
    b=p.read_bytes()
    start=struct.unpack_from('<Q',b,40)[0]
    n,names=struct.unpack_from('<HH',b,60)
    hdr=[struct.unpack_from('<IIQQQQIIQQ',b,start+i*64) for i in range(n)]
    def name(i):
        pos=hdr[names][4]+hdr[i][0]
        return b[pos:b.index(0,pos)].decode()
    for i,h in enumerate(hdr):
        if name(i)!='.llvm.loop.hints.v1':continue
        assert h[2]==0x80000000
        for idx,sz,offset,length,active in struct.iter_unpack('<IBBBB',b[h[4]:h[4]+h[5]]):
            target=hdr[idx]
            assert target[5]==sz+1 and target[8]==16 and offset%16==0 and 17<=length<=32
            op,disp=b[target[4]+offset+length-2:target[4]+offset+length]
            assert op>>4==7 and 256-disp==length
            yield name(idx).split('.')[-1],offset,active
for orig,hint,pattern in [('main','hint2','main-{}-{}.so'),('plain','pplain2','plain-{}-{}.so'),('lua-main','lua-hint','lua-{}-{}')]:
    def total(folder):return sum(p.stat().st_size for p in Path('w',folder).glob('*.o'))
    print(orig,'object bytes',total(orig),total(hint),'delta',total(hint)-total(orig))
    allh=[]
    for p in sorted(Path('w',hint).glob('*.o')):
        hints=list(records(p))
        if hints:print(p.name,len(hints),hints)
        allh.extend(hints)
    print(len(allh),'verified records')
    for seed in [0,811,929,1021,1217,1321,1487,1559]:
        a,b=[syms(Path('w',pattern.format(seed,v))) for v in ('main','hint' if orig=='lua-main' else 'new')]
        def split(d):return {(n,o) for n,o,_ in allh if n in d and (d[n]+o)%64==48}
        print(seed,'tracked, before, after, new',sum(n in a for n,o,_ in allh),len(split(a)),len(split(b)),len(split(b)-split(a)))
