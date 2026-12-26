from direct import *
rng=random.Random(107)
for r,n in enumerate([24576,49152]):
 src=Path('driver.c').read_text().replace('65536',str(n)).replace('12000',str([7937,15991][r])).replace('k < 80','k < '+str([43,119][r]))
 driver('train'+str(r),src,29)
with open('results/train.csv','w') as f:
 w=csv.writer(f,lineterminator='\n')
 w.writerow(['seed','trial','variant','work','speed','target','requested','before','after'])
 for seed in [5923,6121,6361,6547,6763,6917,7177,7411,7757,7951,8069,8263]:
  paths=['w/tr'+str(i)+'.so' for i in range(6)]
  base=build(paths[0],seed)
  choices=[]
  for t in targets:
   a=[0,16,32,48];rng.shuffle(a);choices.append(a)
  records=[]
  for i in range(4):
   req=[v[i] for v in choices]
   meta=build(paths[i+1],seed,dict(zip(targets,req)))
   assert meta[:2]==base[:2]
   records.append((req,meta))
  shutil.copy(paths[0],paths[5]);records.append(([-1]*3,base))
  for r in range(2):
   order=list(range(6));rng.shuffle(order)
   for work,ratios in run('train'+str(r),paths,order,2,29):
    j={'compress':1,'decompress':1,'json':2}.get(work,0)
    for i,ratio in enumerate(ratios):
     req,meta=records[i]
     w.writerow([seed,r,i+1,work,ratio,targets[j],req[j],base[j+2],meta[j+2]])
   f.flush()
