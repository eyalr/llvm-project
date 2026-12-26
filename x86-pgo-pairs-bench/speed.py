import subprocess as sp,random,statistics as st,resource,os,csv,sys
suite=sys.argv[1]
rng=random.Random(8201)
def cpu():
 r=resource.getrusage(resource.RUSAGE_CHILDREN)
 return r.ru_utime+r.ru_stime
expected=None
data={s:[] for s in (0,811,929,1021,1217,1321,1487,1559)}
with open('results/'+suite+'-sqlite.csv','w') as f:
 out=csv.writer(f,lineterminator='\n')
 out.writerow(['order','round','main_ms','new_ms'])
 for r in range(-1,17):
  for s in rng.sample(list(data),8):
   t={}
   for v in rng.sample(['main','new'],2):
    env={**os.environ,'LD_LIBRARY_PATH':f'w/{suite}-{s}-{v}-lib'}
    before=cpu()
    res=sp.check_output(['w/speedtest','--memdb','--testset','main','--size','3','--verify'],env=env,text=True)
    t[v]=1000*(cpu()-before)
    line=res.splitlines()[-1]
    if expected is None:expected=line
    assert line.startswith('Verification Hash:') and line==expected
   if r>=0:
    out.writerow([s,r,t['main'],t['new']])
    data[s].append(t['main']/t['new'])
  f.flush()
print(expected)
ratios=list(map(st.median,data.values()))
print('speed by layout',*ratios)
boot=sorted(st.geometric_mean(rng.choices(ratios,k=8)) for _ in range(5000))
print('speed and layout interval',st.geometric_mean(ratios),boot[124],boot[4874])
