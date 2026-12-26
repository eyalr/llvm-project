import subprocess as sp,collections
from pathlib import Path
def code(path):
 b=Path(path).read_bytes()
 d={}
 for line in sp.check_output(['objdump','-h',path],text=True).splitlines():
  t=line.split()
  if len(t)>6 and t[1].startswith('.text.'):
   n=int(t[2],16);off=int(t[5],16)
   d[t[1][6:]]=b[off:off+n]
 return d
for m in ('cJSON','lz4','hash','kernels','sqlite'):
 orig=code('w/main/'+m+'.o')
 changes=collections.defaultdict(list)
 for cap in [1,4,8,12]:
  ds=code('w/cap'+str(cap)+'/'+m+'.o')
  for k,v in orig.items():
   if ds[k]!=v:changes[k].append((cap,len(ds[k])-len(v)))
 print(m,len(changes))
 for k,v in changes.items():print(k,len(orig[k]),v)
