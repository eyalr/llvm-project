from pathlib import Path
import subprocess as sp,hashlib,csv
def read(*args):
 return sp.check_output(args,text=True)
def section(p):
 line=next(l for l in read('objdump','-h',p).splitlines() if l.split()[1:2]==['.text'])
 _,_,size,addr,_,offset,*_=line.split()
 offset=int(offset,16)
 return int(addr,16),Path(p).read_bytes()[offset:offset+int(size,16)]
print('module variant size hash')
for m in ['cJSON','lz4','hash','kernels','sqlite']:
 base=Path('w/main/'+m+'.o').read_bytes()
 for v in ['main','old','candidate']:
  p='w/'+v+'/'+m+'.o'
  obj=Path(p).read_bytes()
  print(m,v,len(obj),hashlib.sha256(obj).hexdigest())
  if v=='old' or m!='sqlite':assert obj==base
print('layout differing_text_bytes functions')
for row in Path('results/size').read_text().splitlines():
 seed,t,s,t2,s2=row.split()
 assert (t,s)==(t2,s2)
 p='w/candidate-'+seed+'-'
 a,b=[p+v+'.so' for v in ['main','new']]
 assert Path(a).read_bytes()==Path(p+'old.so').read_bytes()
 x,u=section(a);y,v=section(b)
 assert x==y and len(u)==len(v)==int(t)
 diffs=[i+x for i,(h,k) in enumerate(zip(u,v)) if h!=k]
 names=set()
 for line in read('nm','-S',a).splitlines():
  parts=line.split()
  if len(parts)!=4 or parts[2] not in ['t','T']:continue
  addr,n,ty,name=parts
  start=int(addr,16)
  if any(start<=d<start+int(n,16) for d in diffs):names.add(name)
 print(seed,len(diffs),sorted(names))
