from pathlib import Path
import subprocess as sp
def read(*a):
 return sp.check_output(a,text=True)
def text(p):
 line=next(l for l in read('objdump','-h',p).splitlines() if l.split()[1:2]==['.text'])
 _,_,size,addr,_,offset,*_=line.split()
 offset=int(offset,16)
 return int(addr,16),Path(p).read_bytes()[offset:offset+int(size,16)]
for m in ['cJSON','lz4','hash','kernels']:
 assert Path('w/main/'+m+'.o').read_bytes()==Path('w/candidate/'+m+'.o').read_bytes()
print('layout differing_text_bytes function_start function_bytes')
for row in Path('results/size').read_text().splitlines():
 seed,t,s,t2,s2=row.split()
 assert (t,s)==(t2,s2)
 p='w/candidate-'+seed+'-'
 a,b=[p+v+'.so' for v in ['main','new']]
 x,u=text(a);y,v=text(b)
 assert x==y and len(u)==len(v)==int(t)
 addr,size,*_=next(l.split() for l in read('nm','-S',a).splitlines() if l.endswith(' sqlite3BtreeTableMoveto'))
 start=int(addr,16)-x
 end=start+int(size,16)
 assert u[:start]==v[:start] and u[end:]==v[end:] and u!=v
 print(seed,sum(i!=j for i,j in zip(u[start:end],v[start:end])),addr,int(size,16))
