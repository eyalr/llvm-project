import csv,collections
from pathlib import Path
counts={}
with open('results/latency.csv','w') as f:
 out=csv.writer(f,lineterminator='\n')
 out.writerow(['site','op','first_minus_repeat_ticks','count'])
 for site in ['index','cell']:
  hist=collections.Counter()
  for row in csv.reader(open(site+'.csv')):
   op,x,y=map(int,row)
   hist[op,x-y]+=1
  for (op,t),n in sorted(hist.items()):out.writerow([site,op,t,n])
  counts[site]=(sum(hist.values()),sum(n for (op,t),n in hist.items() if t>=64))
n,slow=counts['cell']
Path('latency.rsp').write_text(f'-x86-load-latency=sqlite3BtreeTableMoveto:109:{n}:{slow}\n')
