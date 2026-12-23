import collections,csv,re,subprocess as sp,struct
from pathlib import Path
def sections(p):
    data=p.read_bytes()
    start=struct.unpack_from('<Q',data,40)[0]
    n,names=struct.unpack_from('<HH',data,60)
    hdr=[struct.unpack_from('<IIQQQQIIQQ',data,start+i*64) for i in range(n)]
    for h in hdr:
        pos=hdr[names][4]+h[0]
        name=data[pos:data.index(0,pos)].decode()
        if name=='.text':return h[3],data[h[4]:h[4]+h[5]]
def symbols(p):
    return {n:int(a,16) for a,n in re.findall(r'^([a-f0-9]+) [tT] (\S+)$',sp.check_output(['nm','-n',p],text=True),re.M)}
def signed(b):return b-256 if b>127 else b
hits=collections.Counter()
totals=collections.Counter()
counts=collections.Counter()
functions=set()
with open('results/moves.csv','w') as f:
    out=csv.writer(f,lineterminator='\n')
    out.writerow('suite seed name offset length padding samples'.split())
    for base in sorted(Path('w').glob('*-main.so')):
        suite,seed,_=base.name.split('-')
        folder=base.with_name(suite+'-'+seed)
        candidate=base.with_name(folder.name+'-new.so')
        addr,code=sections(base)
        addr2,code2=sections(candidate)
        assert addr==addr2 and len(code)==len(code2) and base.stat().st_size==candidate.stat().st_size
        sym=symbols(base)
        assert sym==symbols(candidate)
        pcs=collections.defaultdict(collections.Counter)
        if suite=='plain':
            for line in folder.with_suffix('.samples').read_text().splitlines():
                task,pc,c=line.split()
                pcs[int(pc,16)][task]+=int(c)
                totals[task]+=int(c)
        for p in sorted(folder.glob('*.moves')):
            for line in p.read_text().splitlines():
                name,o,n,d=line.split()
                name=re.sub(r'^\.text\.(?:(?:hot|unlikely|startup|exit|split)\.)?','',name)
                o,n,d=map(int,[o,n,d])
                start=sym[name]+o
                assert start%64==48 and (start-d)%64+n<=64
                i=start-addr
                for b,ix in [(code,i),(code2,i-d)]:
                    assert b[ix+n-2]>>4==7 and signed(b[ix+n-1])==-n,(name,o,n,d)
                samples=collections.Counter()
                for pc in range(start,start+n):samples.update(pcs[pc])
                hits.update(samples)
                counts[suite]+=1
                functions.add((suite,name,o))
                out.writerow([suite,seed,name,o,n,d,sum(samples.values())])
print(counts,len(functions),'distinct suite/name/offset keys')
for task in sorted(totals):print(task,hits[task],totals[task],round(100*hits[task]/totals[task],3))
print('all',sum(hits.values()),sum(totals.values()))
