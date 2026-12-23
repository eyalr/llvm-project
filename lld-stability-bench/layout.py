"""Make a uniform map from a prior unstripped ELF and its original input objects."""
import re, subprocess as sp,sys
from collections import Counter
old,*objects=sys.argv[1:]
out=sp.check_output(['nm','-S',old],text=True)
symbols=re.findall(r'^([a-f0-9]+) ([a-f0-9]+) [tT] (\S+)$',out,re.M)
unique=Counter(n for a,s,n in symbols)
addr={n:(int(a,16)%64,int(s,16)) for a,s,n in symbols if unique[n]==1}
sections=[]
for obj in objects:
    header=sp.check_output(['objdump','-h',obj],text=True)
    sections.extend(re.findall(r'^\s*\d+\s+(\.text\.\S+)\s+([a-f0-9]+)',header,re.M))
seen=Counter(s for s,z in sections)
for sec,z in sections:
    n=re.sub(r'^\.text\.(?:(?:hot|unlikely|startup|exit|unknown)\.)?', '',sec)
    if seen[sec]==1 and n in addr and addr[n][1]==int(z,16) and int(z,16):
        print(sec,addr[n][1],addr[n][0],1)
