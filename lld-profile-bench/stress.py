import random, subprocess as sp, os, re
random.seed(517)
align={}
with open('stress.s','w') as s:
 for i in range(2000):
  name='fn%04d'%i
  p=random.choice([0,3,4,4,4,4,4,5,6,7])
  align[name]=1<<p
  print(f'.section .text.{name},"ax",@progbits\n.p2align {p}\n.globl {name}\n{name}:',file=s)
  if i%2:
   print('.fill 16,1,0x90\n1: .fill %d,1,0x90\n jne 1b'%(random.randrange(15,31)),file=s)
  print('.fill %d,1,0x90\nret'%random.randrange(0,90),file=s)
sp.check_call(['llvm-mc','-triple=x86_64','-filetype=obj','stress.s','-o','stress.o'])
def run(ld,seed,flags):
 sp.check_call(['./'+ld+'/ld.lld','-e','fn0000','stress.o','--shuffle-sections=.text.*='+str(seed),*flags,'-o','stress.elf'])
 syms=sp.check_output(['nm','-n','stress.elf'],text=True)
 a={n:int(v,16) for v,n in re.findall(r'^([0-9a-f]+) T (fn\d+)$',syms,re.M)}
 assert len(a)==len(align) and all(v%align[n]==0 for n,v in a.items())
 text=int(next(l.split()[1] for l in sp.check_output(['size','-A','stress.elf'],text=True).splitlines() if l.startswith('.text ')))
 return (text,os.stat('stress.elf').st_size),a
m=['-mllvm','-x86-redistribute-padding']
sizes={n:int(s,16) for n,s in re.findall(r'^\s*\d+ .text.(fn\d+)\s+([a-f0-9]+)',sp.check_output(['objdump','-h','stress.o'],text=True),re.M)}
assert len(sizes)==2000
protected=set()
with open('random.profile','w') as f:
 for n in align:
  i=int(n[2:])
  if i%3==0:
   print('.text.'+n,sizes[n],500,0,0,file=f)
   protected.add(n)
  elif i%2 and i%5==0 and align[n]==16:
   print('.text.'+n,sizes[n],500,16,400,file=f)
m+=['-mllvm','-x86-padding-profile=random.profile']
moved=0
for seed in range(1,33):
 b,order=run('base',seed,[])
 x,xo=run('finalld',seed,m)
 assert b==x and all(xo[n]==order[n] for n in protected)
 moved+=sum(xo[n]!=order[n] for n in order)
assert moved
print('PASS 32 layouts, 2000 sections each, changed addresses',moved)
