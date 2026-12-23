from pathlib import Path
import subprocess as sp
def syms(path):
 return {n:int(size,16) for line in sp.check_output(['nm','-S',path],text=True).splitlines() if len(line.split())==4 for a,size,t,n in [line.split()] if t in ['t','T']}
a,b=[syms('w/'+k+'/sqlite.o') for k in ['main','candidate']]
print('function before after delta')
for n in a:
 if a[n]!=b[n]:print(n,a[n],b[n],b[n]-a[n])
