import csv,random,statistics as st,subprocess as sp,collections
rng=random.Random(13373)
def split(seed,variant,name):
    out=sp.check_output(['nm','w/lua-%s-%s'%(seed,variant)],text=True)
    addr=next(int(l.split()[0],16) for l in out.splitlines() if l.endswith(' str_'+name))
    return (addr+(64 if name=='reverse' else 80))%64==48
groups=collections.defaultdict(list)
for r in csv.DictReader(open('results/corpus.csv')):
    n=r['workload']
    fn='lower' if n=='search' else n
    before,after=[split(r['seed'],v,fn) for v in ('main','hint')]
    assert not after or before
    group='fixed' if before and not after else 'same'
    speed=float(r['main_over_hint'])
    control=float(r['main_over_copy'])
    for g in [group,'all']:
        groups[n,g].append((speed,control))
for (n,g),xs in sorted(groups.items()):
    a,b=zip(*xs)
    samples=sorted(st.geometric_mean(rng.choices(a,k=len(a))) for _ in range(5000))
    print(n,g,len(a),'speed, 95% layout interval, copy',*[round(x,5) for x in (st.geometric_mean(a),samples[124],samples[4874],st.geometric_mean(b))])
