import collections,re,subprocess
# Pin any function that ran in instrumented training, even if no PC sample hit it.
ir=collections.Counter()
for name,k,values in re.findall(r'^([^\n]+)\n# Func Hash:\n\d+\n# Num Counters:\n(\d+)\n# Counter Values:\n((?:\d+\n)+)',open('counts.txt').read(),re.M):
 v=list(map(int,values.split()))
 assert len(v)==int(k)
 ir[name.split(';')[-1]]+=max(v)
assert len(ir)>1000
nm=subprocess.check_output(['nm','-S','-n','train.so'],text=True)
sizes={n:int(s,16) for s,n in re.findall(r'^[a-f0-9]+ ([a-f0-9]+) [tT] (.+)$',nm,re.M)}
out={l.split()[0][6:]:l.strip() for l in open('train.profile')}
print(len(ir),sum(x>0 for x in ir.values()),len(out))
for n,sz in sizes.items():
 if ir[n] and n not in out and sz:
  out[n]=f'.text.{n} {sz} {ir[n]} 0 0'
print(len(out))
with open('hybrid.profile','w') as f:
 for n in sorted(out):print(out[n],file=f)
