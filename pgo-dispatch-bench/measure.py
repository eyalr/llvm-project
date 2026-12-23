import os,sys,subprocess as sp,glob
def size(f):
 t=sp.check_output(['size','-A',f],text=True)
 return (int(next(l.split()[1] for l in t.splitlines() if l.startswith('.text '))),os.stat(f).st_size)
print('variant layouts text_min_delta text_max_delta file_min_delta file_max_delta')
for v in sys.argv[1:]:
 rows=[]
 for f in sorted(glob.glob(v+'/*.so')):
  orig='main/'+os.path.basename(f)
  rows.append(tuple(a-b for a,b in zip(size(f),size(orig))))
 print(v,len(rows),*(y for x in zip(*rows) for y in (min(x),max(x))))
def names(v):
 t=sp.check_output(['nm','-S',v+'/sqlite.o'],text=True)
 return {l.split()[3]:int(l.split()[1],16) for l in t.splitlines() if len(l.split())==4 and l.split()[2] in ['t','T']}
a=names('main');b=names('hot')
print('SQLite text symbols with changed lengths')
for n in sorted(a.keys() & b.keys()):
 if a[n]!=b[n]:print(n,a[n],b[n],b[n]-a[n])
