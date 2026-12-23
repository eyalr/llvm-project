from pathlib import Path
import subprocess as sp,statistics as st,random,resource,os,csv
rng=random.Random(76)
def cpu():
 r=resource.getrusage(resource.RUSAGE_CHILDREN)
 return r.ru_utime+r.ru_stime
with open('results/recheck.csv','w') as f:
 out=csv.writer(f,lineterminator='\n')
 out.writerow(['round','main','new','copy'])
 for r in range(-3,61):
    ts={}
    for v in rng.sample(['main','new','copy'],3):
        env={**os.environ,'LD_LIBRARY_PATH':'w/plain-929-'+v+'-lib'}
        t=cpu()
        x=sp.check_output(['w/speedtest','--memdb','--testset','main','--size','3','--verify'],env=env,text=True)
        ts[v]=cpu()-t
        assert x.splitlines()[-1]==Path('results/plain-sqlite.txt').read_text().splitlines()[0]
    if r>=0:out.writerow([r,ts['main'],ts['new'],ts['copy']])
xs=list(csv.DictReader(open('results/recheck.csv')))
for variant in ['new','copy']:
 v=[float(x['main'])/float(x[variant]) for x in xs]
 b=sorted(st.median(rng.choices(v,k=len(v))) for _ in range(5000))
 print(variant,st.median(v),b[124],b[4874])
