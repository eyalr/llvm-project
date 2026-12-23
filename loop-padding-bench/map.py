import subprocess as sp,re,sys
def symbols(p):
    out=sp.check_output(['nm','-n',p],text=True)
    return {n:int(v,16) for v,n in re.findall(r'^([a-f0-9]+) [tT] (\S+)$',out,re.M)}
s=symbols(sys.argv[1])
for obj in sys.argv[2:]:
    out=sp.check_output(['readelf','-SW',obj],text=True)
    for name in re.findall(r'\]\s+(\.text\.\S+)\s+PROGBITS',out):
        f=re.sub(r'^\.text\.(?:(?:hot|unlikely|startup|exit|split)\.)?','',name)
        if f in s:print(name,s[f]%64)
