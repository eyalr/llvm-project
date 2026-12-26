from pathlib import Path
import subprocess as sp,re
exec(Path('delta.py').read_text().split('for m in (')[0])
def instructions(blob):
 path='w/raw.bin'
 Path(path).write_bytes(blob)
 output=sp.check_output(['objdump','-D','-b','binary','-m','i386:x86-64','--no-show-raw-insn',path],text=True)
 rows=[]
 for l in output.splitlines():
  match=re.match(r'^\s*([0-9a-f]+):\s+(.*)',l)
  if not match:continue
  pc=int(match[1],16);s=match[2].split('#')[0].strip()
  if 'nop' in s or s=='xchg   %ax,%ax':continue
  rows.append((pc,s))
 pcs={pc:i for i,(pc,_) in enumerate(rows)}
 for pc,s in rows:
  if re.fullmatch(r'(?:j\w+|call)\s+0x[0-9a-f]+',s):
   op,d=s.split();s=op+' '+str(pcs[int(d,16)])
  yield s
for m in ('kernels','cJSON','lz4','hash','sqlite'):
 orig=code('w/main/'+m+'.o');new=code('w/candidate/'+m+'.o')
 assert orig.keys()==new.keys()
 for k,a in orig.items():
  b=new[k]
  if a==b:continue
  x,y=list(instructions(a)),list(instructions(b))
  print(m,k,len(a),len(b),len(x),len(y))
  if x!=y:
   print([(i,j,l) for i,(j,l) in enumerate(zip(x,y)) if j!=l][:3])
   raise ValueError(k)
  print('Non-padding instructions and decoded local jump targets match')
for row in open('results/candidate-size'):
 seed,tx,sz,t2,s2=map(int,row.split())
 assert t2<=tx and s2<=sz
 for v in ('main','new'):
  name='w/candidate-%s-%s.so'%(seed,v)
  for l in sp.check_output(['nm',name],text=True).splitlines():
   if l.split()[-1] in ('sqlite3VdbeExec','parse_value','LZ4_compress_fast_extState'):
    print(seed,v,l)
