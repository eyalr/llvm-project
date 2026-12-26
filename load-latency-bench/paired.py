from pathlib import Path
import subprocess as sp,sys,random,statistics as st,csv
k,cpu=sys.argv[1:]
src=Path("hold.c").read_text().split("int main(")[0].replace("262144",str(1<<int(k))).replace("x >> 14","x >> "+str(32-int(k)))
stem='w/pair'+k
Path(stem+'.c').write_text(src+Path('paired.inc').read_text())
sp.run(['clang','-O2',stem+'.c','-ldl','-o',stem],check=True)
rng=random.Random(456)
with open('results/paired'+k+'.csv','w') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['seed','variant','op','round','hint','nop','control'])
 for seed in [0,811,929,1021,1217,1321,1487,1559]:
  for variant in rng.sample(['new','old'],2):
   path=Path('w/candidate-%s-%s.so'%(seed,variant))
   signature='430f180c0b' if variant=='new' else '430f180c23'
   buf=path.read_bytes();hint=bytes.fromhex(signature)
   assert buf.count(hint)==1
   section=next(l.split() for l in sp.check_output(['objdump','-h',str(path)],text=True).splitlines() if l.split()[1:2]==['.text'])
   off=buf.index(hint)-int(section[5],16)+int(section[3],16)
   rows=sp.check_output(['taskset','-c',cpu,stem,str(path),str(off),str(hint[-1])],text=True).splitlines()
   assert len(rows)==72
   for l in rows:w.writerow([seed,variant,*l.split()])
   f.flush()
