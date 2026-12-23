import subprocess as sp,random,sys,math,statistics as st,collections,os
lang=sys.argv[1]; rounds=int(sys.argv[2]); versions=sys.argv[3:]
rng=random.Random(372)
expected=None
data=collections.defaultdict(list)
for r in range(-1,rounds):
 row={}
 for v in rng.sample(versions,len(versions)):
  cmd=['bash','exec',lang,v,'train']
  a=sp.run(cmd,capture_output=True,text=True,timeout=30)
  if a.returncode: raise RuntimeError((v,a.returncode,a.stderr[:400]))
  lines=[l.split() for l in a.stdout.splitlines()]
  z=[(n,x) for n,t,x in lines]
  if expected is None:expected=z
  assert z==expected and len(z)>=3,(v,z,expected)
  row[v]=[float(t) for n,t,x in lines]
 if r>=0:
  for i,(n,x) in enumerate(expected):
   times=[row[v][i] for v in versions]
   print(r,n,*times,flush=True)
