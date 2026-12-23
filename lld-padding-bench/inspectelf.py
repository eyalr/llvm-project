import sys,os,subprocess as sp,re
def read(f):
 text=sp.check_output(['size','-A',f],text=True)
 t=next(int(l.split()[1]) for l in text.splitlines() if l.startswith('.text '))
 nm=sp.check_output(['nm','-n',f],text=True)
 a={n:int(v,16) for v,n in re.findall(r'^([a-f0-9]+) [tT] (.+)$',nm,re.M)}
 d=sp.check_output(['objdump','-d','-j','.text',f],text=True)
 loops=[]
 for m in re.finditer(r'^\s*([a-f0-9]+):\s+7[0-9a-f] [0-9a-f]{2}\s+j\w+\s+([0-9a-f]+) ',d,re.M):
  e,b=[int(x,16) for x in m.groups()]
  if 17<=e+2-b<=32 and b%16==0: loops.append(b)
 return os.stat(f).st_size,t,a,len(loops),sum(b%64==48 for b in loops)
a,b=map(read,sys.argv[1:])
assert a[:2]==b[:2] and a[2].keys()==b[2].keys() and a[3]==b[3],(a[:2],b[:2],a[3:],b[3:])
print(*a[:2],len(a[2]),sum(v!=b[2][k] for k,v in a[2].items()),*a[3:],b[-1])
