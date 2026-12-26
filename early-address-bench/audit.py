from pathlib import Path
import subprocess as sp
def function(obj):
 return sp.check_output(['objdump','-d','-Mintel','--disassemble=sqlite3BtreeTableMoveto',str(obj)],text=True).split('<sqlite3BtreeTableMoveto>:',1)[1].split('Disassembly of section')[0]
for module in ['hash','cJSON','kernels','lz4']:
 path=module+'.o'
 assert (Path('w/main')/path).read_bytes()==(Path('w/candidate')/path).read_bytes()
 print(module, 'byte identical')
for row in Path('results/size').read_text().splitlines():
 seed,a,b,c,d=map(int,row.split())
 m,n=[Path('w/candidate-%d-%s.so'%(seed,t)).read_bytes() for t in ('main','new')]
 print(seed,'text delta',c-a,'file delta',d-b,'differing positions',sum(x!=y for x,y in zip(m,n)))
for version in ['main','candidate']:
 p=Path('w',version,'sqlite.o')
 print(version)
 f=function(p)
 for line in f.splitlines():
  if ':' in line and 0xb0<=int(line.split(':',1)[0],16)<0xe0:print(line)
