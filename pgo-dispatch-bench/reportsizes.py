import os,subprocess as sp
def size(f):
 text=sp.check_output(['size','-A',f],text=True)
 return int(next(l.split()[1] for l in text.splitlines() if l.startswith('.text '))),os.stat(f).st_size
for v in ['hot','ext','split','near','large','cold','pack','mix','main64','hot64']:
 for n in [0,11,22,33,44,55,66,77,101,203,307,409,511,613,916,932,948,964]:
  if not os.path.isfile(f'{v}/{n}.so'):continue
  b,s=size(f'main/{n}.so');t,u=size(f'{v}/{n}.so')
  print(v,n,b,t-b,s,u-s)
