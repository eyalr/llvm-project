"""x86-64 ELF function sections. Return partial cache lines to the linker."""
from pathlib import Path
import subprocess as sp,tempfile,re,sys
def sections(obj):
    out=sp.check_output(['objdump','-h',obj],text=True)
    return {name:(int(size,16),int(offset,16),int(align))
            for name,size,offset,align in re.findall(
            r'^\s*\d+\s+(\.text\.\S+)\s+(\w+)\s+\w+\s+\w+\s+(\w+)\s+2\*\*(\d+)',out,re.M)}

dst=Path('phase')
dst.mkdir(exist_ok=True)
for name in ['kernels','lz4','hash','cJSON','sqlite']:
    f=Path('fit',name+'.o')
    base=sections(Path('main',f.name))
    trial=sections(f)
    assert base.keys()==trial.keys()
    data=f.read_bytes()
    cmd=['llvm-objcopy']
    padding=0
    with tempfile.TemporaryDirectory() as tmp:
        for i,(section,(size,offset,align)) in enumerate(trial.items()):
            orig,_,a=base[section]
            assert align==a and align<=6 and size<=orig
            pad=(orig-size)%64
            if pad:
                path=Path(tmp,str(i))
                path.write_bytes(data[offset:offset+size]+b'\x90'*pad)
                cmd.extend(['--update-section',f'{section}={path}'])
                padding+=pad
        sp.run(cmd+[f,dst/f.name],check=True)
    print(name,padding)

def addresses(p):
    text=sp.check_output(['nm','-S',p],text=True)
    return {line.split()[3]:int(line.split()[0],16)%64 for line in text.splitlines()
            if len(line.split())==4 and line.split()[2] in ('t','T')}
if len(sys.argv)>1:
    for p in sorted(Path('control','main').glob('*.so')):
        a=addresses(p)
        for v in ['fit','phase']:
            b=addresses(Path('control',v,p.name))
            changed=sum(a[n]!=b.get(n) for n in a)
            print(p.stem,v,len(a),changed)
            if v=='phase':
                assert changed==0
