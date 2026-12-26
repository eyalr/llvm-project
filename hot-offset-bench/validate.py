from direct import *
import json
policy=json.loads(Path('results/profile.json').read_text())
seeds=[0,9113,9323,9461,9533,9697,9833,9967,10079,11003,11311,11579,11863,12037,12263,12503,12829]
vs=['main','chosen','allzero','copy']
stage=sys.argv[1]
if stage=='link':
 with open('results/links.csv','w') as f:
  w=csv.writer(f,lineterminator='\n');w.writerow(['seed','variant','text','bytes',*targets])
  for seed in seeds:
   base=None
   for v,policy1 in zip(vs[:3],[None,policy,dict.fromkeys(targets,0)]):
    p=f'w/{seed}-{v}.so'
    row=build(p,seed,policy1)
    if base is None:base=row
    assert row[:2]==base[:2]
    for t,b,c in zip(targets,base[2:],row[2:]):
     if b!=c and t in (policy1 or {}):assert c%64==policy1[t]
    w.writerow([seed,v,*row]);f.flush()
   shutil.copy(f'w/{seed}-main.so',f'w/{seed}-copy.so')
   sp.run(cmd('w/off.so',seed,{}),check=True)
   assert Path('w/off.so').read_bytes()==Path(f'w/{seed}-main.so').read_bytes()
else:
 driver(stage,Path(stage+'.c').read_text(),37)
 with open('results/'+stage+'.csv','w') as f:
  w=csv.writer(f,lineterminator='\n');w.writerow(['seed','rotation','work',*vs[1:]])
  for seed in seeds:
   paths=[f'w/{seed}-{v}.so' for v in vs]
   order=list(range(4));random.Random(seed+732).shuffle(order)
   for r in range(4):
    order=order[1:]+order[:1]
    for work,ratios in run(stage,paths,order,sys.argv[2],37):
     w.writerow([seed,r,work,*ratios])
    f.flush()
