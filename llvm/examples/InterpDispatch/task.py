import time,sys
train=len(sys.argv)>1
def arith(n):
 s=0
 for i in range(n): s=(s+i*3)&65535
 return s
def tables(n):
 t={i:i+2 for i in range(256)}
 s=0
 for i in range(n): s+=t[i&255]
 return s
def inc(x): return x+1
def calls(n):
 x=0
 for i in range(n):x=inc(x)
 return x
def branch(n):
 s=0
 for i in range(n):
  if i&1:s+=i
  else:s-=i
 return s
def arrays(n):
 t=list(range(127))
 s=0
 for i in range(n):s+=t[i%127]
 return s
def strings(n):
 s=0
 for i in range(n//8):s+=len(str(i))
 return s
for fn in ([arith,tables,calls] if train else [arith,tables,calls,branch,arrays,strings]):
 t=time.process_time()
 z=fn(65000 if train else 400000)
 print(fn.__name__,time.process_time()-t,z)
