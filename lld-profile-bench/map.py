import collections as c,re,sys,subprocess as sp,bisect
f='train.so'
nm=sp.check_output(['nm','-S','-n',f],text=True)
syms=[(int(v,16),int(s,16),n) for v,s,n in re.findall(r'^([a-f0-9]+) ([a-f0-9]+) [tT] (.+)$',nm,re.M)]
starts=[a[0] for a in syms]
d=sp.check_output(['objdump','-d','-j','.text',f],text=True)
loops=c.defaultdict(list)
for m in re.finditer(r'^\s*([a-f0-9]+):\s+7[0-9a-f] [0-9a-f]{2}\s+j\w+\s+([0-9a-f]+) ',d,re.M):
 e,b=[int(x,16) for x in m.groups()]
 if 17<=e+2-b<=32 and b%16==0:
  a,s,n=syms[bisect.bisect_right(starts,b)-1]
  loops[n].append((b-a,e+2-a))
by=c.defaultdict(c.Counter);hot=c.Counter();flat=c.Counter()
for l in open('hits'):
 k,addr,v=l.split();p=int(addr,16);v=int(v)
 a,s,n=syms[bisect.bisect_right(starts,p)-1]
 if not a<=p<a+s: continue
 flat[n]+=v
 by[k][(n,s)]+=v
 for b,e in loops[n]:
  if b<=p-a<e:hot[(n,s,b,e)]+=v
for k,z in by.items():
 if k in ['compress','decompress','json','sql_scan','sql_sort','sql_lookup','xxh3','xxh64']:print(k,sum(z.values()),z.most_common(4))
print('hot')
for (n,s,b,e),v in hot.most_common(50):print(n,s,b,e,v,flat[n])
with open('train.profile','w') as out:
 for n in sorted(flat):
  sizes=[s for a,s,name in syms if name==n]
  if len(sizes)!=1 or not sizes[0]:continue
  v,b=max([(v,b) for (name,s,b,e),v in hot.items() if name==n]+[(0,0)])
  print('.text.'+n,sizes[0],flat[n],b,v,file=out)
