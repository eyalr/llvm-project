import sys,subprocess as sp,re,collections,bisect
for v in sys.argv[1:]:
 nm=sp.check_output(['nm','-S','-n',v+'/0.so'],text=True)
 syms=[(int(x,16),int(y,16),n) for x,y,n in re.findall(r'^([a-f0-9]+) ([a-f0-9]+) [tT] (.+)$',nm,re.M)]
 starts=[x for x,y,n in syms]
 def cover(c,p):
  s=0
  for i,(_,n) in enumerate(c.most_common()):
   s+=n
   if s>=p*sum(c.values()):return i+1
 for name in ['LZ4_compress_fast_extState','LZ4_decompress_safe','sqlite3VdbeExec']:
  lines=collections.Counter();pages=collections.Counter()
  for l in open(v+'/samples'):
   k,a,n=l.split();a=int(a,16)
   x,y,f=syms[bisect.bisect_right(starts,a)-1]
   if x<=a<x+y and f==name:
    lines[a//64]+=int(n);pages[a//4096]+=int(n)
  print(v,name,sum(lines.values()),cover(lines,.9),cover(pages,.9),cover(pages,.99))
