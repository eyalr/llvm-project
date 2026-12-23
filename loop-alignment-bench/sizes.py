from pathlib import Path
import subprocess as sp
def size(p):
 return int(next(l.split()[1] for l in sp.check_output(['size','-A',p],text=True).splitlines() if l.startswith('.text ')))
print('file main_text delta_text main_file delta_file')
for v in ['main','mains']:
 for f in sorted(Path('out',v).iterdir()):
  if f.suffix!='.so' and (v=='mains' or f.suffix!='.o'):continue
  b=Path(str(f).replace('main','final'))
  print(f,size(f),size(b)-size(f),f.stat().st_size,b.stat().st_size-f.stat().st_size)
