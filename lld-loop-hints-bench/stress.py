from pathlib import Path
import sys, subprocess as sp, random, re
base, patch=sys.argv[1:]
rng=random.Random(8213)
loops=set()
records=[]
align={}
size={}
with open('w/stress.s','w') as f:
    for i in range(2000):
        n=f'f{i:04}'
        k=rng.choice([0,1,2,3,4,4,4,4,4,5,6])
        align[n]=1<<k
        size[n]=rng.randrange(1,512)
        print(f'.section .text.{n},"ax",@progbits\n.p2align {k}\n.globl {n}\n{n}:',file=f)
        if k==4 and i%2 and size[n]>=49:
            loops.add(n)
            length=rng.randrange(17,33)
            if size[n]<=256:
                records.append((i+3,size[n]-1,length))
            print(f'.fill 16,1,0x90\n1: .fill {length-2},1,0x90\njne 1b\n.fill {size[n]-16-length},1,0x90',file=f)
        else:
            print(f'.fill {size[n]},1,0x90',file=f)
    print('.section .llvm.loop.hints.v1,"e",@progbits',file=f)
    for idx,sz,length in records:
        print(f'.long {idx}\n.byte {sz},16,{length},1',file=f)
sp.run(['llvm-mc' ,'-triple=x86_64','-filetype=obj','w/stress.s','-o','w/stress.o'],check=True)
def link(seed,ld,*args):
    p=Path('w/stress.elf')
    sp.run([ld,'-e','f0000','w/stress.o','--shuffle-sections=.text.*='+str(seed),*args,'-o',p],check=True)
    out=sp.check_output(['nm','-n',p],text=True)
    addresses={n:int(a,16) for a,n in re.findall(r'^([0-9a-f]+) T (f\d+)$',out,re.M)}
    assert addresses.keys()==align.keys()
    assert all(a%align[n]==0 for n,a in addresses.items())
    text=int(next(l.split()[1] for l in sp.check_output(['size','-A',p],text=True).splitlines() if l.startswith('.text ')))
    return (text,p.stat().st_size),addresses,p.read_bytes()
count=0
for seed in range(1,33):
    b,x,blob=link(seed,base)
    assert link(seed,patch,'-mllvm','-x86-use-loop-hints=false')[2]==blob
    a,y,_=link(seed,patch)
    assert a==b
    assert sorted(x.values())==sorted(y.values())
    before={n for n in loops if x[n]%64==32}
    after={n for n in loops if y[n]%64==32}
    assert after<=before
    count+=len(before-after)
assert count>0
print("PASS 32 layouts, 2000 sections each, crossings removed",count)
