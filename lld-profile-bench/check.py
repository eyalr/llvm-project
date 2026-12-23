import os,sys,subprocess as sp,re
rows=[l.split() for l in open('hybrid.profile')]
hot={k[6:]:int(o) for k,s,n,o,h in rows if int(s)<=1024 and int(h)>=16 and 10*int(h)>=int(n)}
def read(f):
 text=sp.check_output(['size','-A',f],text=True)
 t=next(int(l.split()[1]) for l in text.splitlines() if l.startswith('.text '))
 nm=sp.check_output(['nm','-n',f],text=True)
 a={n:int(v,16) for v,n in re.findall(r'^([a-f0-9]+) [tT] (.+)$',nm,re.M)}
 split={k for k,o in hot.items() if (a[k]+o)%64==48}
 return (os.stat(f).st_size,t),a,split
(b,base,x),(g,guide,y),(u,ung,z)=map(read,sys.argv[2:])
assert b==g==u and base.keys()==guide.keys()==ung.keys()
changed=lambda a:{k for k,v in base.items() if a[k]!=v}
protected={k[6:] for k,s,n,o,h in rows}-hot.keys()
assert not changed(guide)&protected
assert y<=x
print(sys.argv[1],*b,len(changed(guide)),len(changed(ung)),len(x),len(y),len(z),','.join(sorted(x-y)))
