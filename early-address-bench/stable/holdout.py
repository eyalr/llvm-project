from pathlib import Path
import subprocess as sp,sys,csv,statistics as st,itertools,random
k,cpu,ld=sys.argv[1:]
rng=random.Random(822)
n=1<<int(k)
source=Path('hold.c').read_text().replace('262144',str(n)).replace('x >> 14','x >> '+str(32-int(k))).replace('r + 132','r + 30179').replace('r < 21','r < 17')
assert '30179' in source
stem='w/extra'+k
Path(stem+'.c').write_text(source)
sp.run(['clang','-O2',stem+'.c','-ldl','-o',stem],check=True)
with open('results/extra'+k+'.csv','w') as f:
 w=csv.writer(f,lineterminator='\n')
 w.writerow(['layout','order','op','main_over_new','nop_over_new'])
 for seed in [3019,3121,3251,3329,3461,3533]:
  paths={v:stem+v+'.so' for v in ['main','candidate','nop']}
  for v in ['main','candidate']:
   sp.run(['clang','-fuse-ld=lld','--ld-path='+ld,'-shared','-Wl,-Bsymbolic,-z,defs,--shuffle-sections=.text.*='+str(seed),*['w/'+v+'/'+m+'.o' for m in ['kernels','lz4','cJSON','hash','sqlite']],'-lm','-o',paths[v]],check=True)
  h=bytes.fromhex
  ref=Path(paths['main']).read_bytes()
  new=Path(paths['candidate']).read_bytes()
  orig=h('470fb6244841c1e408470fb64c48014509e14121d1')
  replacement=h('470fb70c48410fc941c1e910904121d1430f180c0b')
  assert ref.count(orig)==1 and new.count(replacement)==1 and len(ref)==len(new)
  assert sum(a!=b for a,b in zip(ref.replace(orig,replacement),new))<=20
  Path(paths['nop']).write_bytes(new.replace(replacement,replacement[:-5]+h('0f1f440000')))
  for order in [('candidate','main','nop'),('main','nop','candidate'),('nop','candidate','main')]:
   rows=sp.check_output(['taskset','-c',cpu,stem,*[paths[v] for v in order]],text=True)
   for i in range(3):
    vals=[dict(zip(order,map(int,l.split()[2:]))) for l in rows.splitlines() if l.startswith(str(i)+' ')]
    assert len(vals)==17
    w.writerow([seed,'-'.join(order),i,*[st.median(t[v]/t['candidate'] for t in vals) for v in ['main','nop']]])
   f.flush()
