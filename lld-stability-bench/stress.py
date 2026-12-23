from pathlib import Path
import sys, subprocess as sp, random, re
base, patch=sys.argv[1:]
rng=random.Random(8213)
align={}
size={}
with open('w/stress.s','w') as f:
    for i in range(2000):
        n=f'f{i:04}'
        k=rng.choice([0,1,2,3,4,4,4,4,4,5,6])
        align[n]=1<<k
        size[n]=rng.randrange(1,512)
        print(f'.section .text.{n},"ax",@progbits\n.p2align {k}\n.globl {n}\n{n}: .fill {size[n]},1,0x90',file=f)
sp.run(['llvm-mc','-triple=x86_64','-filetype=obj','w/stress.s','-o','w/stress.o'],check=True)
def link(seed,ld,*args):
    p=Path('w/stress.elf')
    sp.run([ld,'-e','f0000','w/stress.o','--shuffle-sections=.text.*='+str(seed),*args,'-o',p],check=True)
    out=sp.check_output(['nm','-n',p],text=True)
    addresses={n:int(a,16) for a,n in re.findall(r'^([0-9a-f]+) T (f\d+)$',out,re.M)}
    assert addresses.keys()==align.keys()
    assert all(a%align[n]==0 for n,a in addresses.items())
    text=int(next(l.split()[1] for l in sp.check_output(['size','-A',p],text=True).splitlines() if l.startswith('.text ')))
    return (text,p.stat().st_size),addresses,p.read_bytes()
_,old,_=link(701,base)
with open('w/prior','w') as f:
    for n,a in old.items():
        print('.text.'+n,size[n],a%64,rng.randrange(1,257),file=f)
count=0
for seed in range(1,33):
    b,x,blob=link(seed,base)
    assert link(seed,patch)[2]==blob
    a,y,_=link(seed,patch,'-mllvm','-x86-stable-layout=w/prior')
    assert a==b
    c,z,_=link(seed,patch,"-mllvm","-x86-stable-layout=w/prior","-mllvm","-x86-stable-layout-strict")
    assert c==b and all(z[n]%64 in (x[n]%64,old[n]%64) for n in x)
    for n,v in x.items():
        if v%64==old[n]%64:
            assert y[n]%64==v%64
        elif y[n]%64==old[n]%64:
            count+=1
assert count>0
print('PASS 32 layouts, 2000 sections per layout, restored',count)
