from pathlib import Path
import re,collections,subprocess as sp,csv,bisect
labels=collections.defaultdict(collections.Counter)
total=collections.Counter()
for s in (0,811,929,1021,1217,1321,1487,1559):
 p=f'w/plain-{s}'
 pcs=collections.defaultdict(collections.Counter)
 for line in Path(p+'.samples').read_text().splitlines():
    n,off,k=line.split()
    pcs[int(off,16)][n]+=int(k)
    total[n]+=int(k)
 addrs=sorted(pcs)
 txt=sp.check_output(['objdump','-wd',p+'-main.so'],text=True)
 for line in txt.splitlines():
    if m:=re.match('^([0-9a-f]+) <(.*)>:',line):name=m[2];fn=int(m[1],16)
    if m:=re.match(r'^\s*([a-f0-9]+):\s+((?:[0-9a-f]{2} )+)\s*j(?!mp)\w+\s+([0-9a-f]+) ',line):
        end=int(m[1],16)+len(m[2].split())
        start=int(m[3],16)
        if not 0<end-start<=256:continue
        for i in range(bisect.bisect_left(addrs,start),bisect.bisect_left(addrs,end)):
            for task,count in pcs[addrs[i]].items():
                labels[task][name,start-fn,end-start]+=count
for task in sorted(total):
 print(task,total[task],[(n,o,l,round(100*k/total[task],2)) for (n,o,l),k in labels[task].most_common(3)])
