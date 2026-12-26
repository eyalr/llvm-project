from direct import *
import json,itertools
profile=json.loads(Path('results/profile.json').read_text())
rng=random.Random(813)
configs={'main':None,'off':{},'chosen':profile}
orders=list(itertools.permutations(configs))
seeds=[int(r['seed']) for r in csv.DictReader(open('results/links.csv')) if r['variant']=='main']
with open('results/direct.csv','w') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['seed','round','variant','cpu_us','rss'])
 jobs=[(s,i) for s in seeds for i in range(12)];rng.shuffle(jobs)
 for seed,i in jobs:
  for v in orders[i%6]:
   p=sp.Popen(cmd('w/relink.so',seed,configs[v]))
   _,status,ru=os.wait4(p.pid,0);p.returncode=os.waitstatus_to_exitcode(status)
   assert not p.returncode
   ref='chosen' if v=='chosen' else 'main'
   assert Path('w/relink.so').read_bytes()==Path(f'w/{seed}-{ref}.so').read_bytes()
   w.writerow([seed,i,v,round(1e6*(ru.ru_utime+ru.ru_stime)),ru.ru_maxrss])
  f.flush()
