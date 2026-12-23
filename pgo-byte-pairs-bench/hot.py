from collections import defaultdict,Counter
import re,subprocess as sp
code={}
for line in sp.check_output(['objdump','-wd','--no-show-raw-insn','w/pgo.so'],text=True).splitlines():
 if (m:=re.match('^(\\w+) <(.*)>:',line)):name=m[2]
 elif (m:=re.match(r'^\s*([0-9a-f]+):\s+(.*)',line)):code[int(m[1],16)]=name+' '+m[2]
hits=defaultdict(Counter)
for line in open('w/pgo.samples'):
 n,a,k=line.split();hits[n][int(a,16)]+=int(k)
for n,h in hits.items():
 print(n,[(hex(a),round(100*k/h.total(),1),code.get(a)) for a,k in h.most_common(3)])
