from pathlib import Path
import csv,subprocess as sp,statistics as st,sys,collections
cpu=sys.argv[1]
def read(*a):return sp.check_output(a,text=True)
Path('w/matched.c').write_text(Path('hold.c').read_text().replace('r < 21','r < 15').replace('r + 132','r + 903'))
sp.run(['clang','-O2','w/matched.c','-ldl','-o','w/matched'],check=True)
ratios=collections.defaultdict(list)
with open('results/matched.csv','w') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['seed','order','op','hint_vs_nops','nop_vs_copy'])
 for seed in [2111,2347,2687,2837]:
  p='w/candidate-'+str(seed)+'-'
  a=p+'new.so'
  lines=[l for l in read('objdump','-d','--disassemble=sqlite3BtreeTableMoveto',a).splitlines() if 'prefetcht0' in l]
  assert len(lines)==1
  ip=int(lines[0].split(':')[0],16)
  fields=next(l.split() for l in read('objdump','-h',a).splitlines() if l.split()[1:2]==['.text'])
  pos=ip-int(fields[3],16)+int(fields[5],16)
  data=bytearray(Path(a).read_bytes())
  assert data[pos:pos+5]==bytes.fromhex('430f180c23')
  data[pos:pos+5]=bytes.fromhex('0f1f440000')
  for n in ['nop','copy']:Path(p+n+'.so').write_bytes(data)
  for order in [('copy','new','nop'),('nop','copy','new'),('new','nop','copy')]:
   samples=collections.defaultdict(list)
   for l in read('taskset','-c',cpu,'w/matched',*[p+n+'.so' for n in order]).splitlines():
    op,r,*ts=map(int,l.split());times=dict(zip(order,ts))
    samples[op].append(((times['nop']*times['copy'])**.5/times['new'],times['nop']/times['copy']))
   assert len(samples)==3
   for op,values in samples.items():
    assert len(values)==15
    row=list(map(st.median,zip(*values)));w.writerow([seed,'-'.join(order),op,*row]);ratios[op].append(row)
   f.flush()
for i,x in ratios.items():print(i,*map(st.geometric_mean,zip(*x)))
