"""Keep the original layout for functions that grow after branch relaxation."""
import sys,subprocess as sp,shutil,os
from pathlib import Path

def symbols(obj):
    result = {}
    for line in sp.check_output(['nm','-S',obj], text=True).splitlines():
        parts = line.split()
        if len(parts)==4 and parts[2] in ('t','T'):
            _, n, _, name = parts
            assert name not in result
            result[name] = int(n,16)
    return result

llc, src, dst = sys.argv[1:]
extra = ['-max-bytes-for-alignment=7'] if src=='cap' else []
Path(dst).mkdir(exist_ok=True)
for mod in os.getenv('MODULES', 'kernels cJSON hash lz4 sqlite').split():
    obj = mod+'.o'
    baseline, target = Path(src,obj), Path(dst,obj)
    sizes = symbols(baseline)
    proposal = Path(dst,mod+'.trial.o')
    def build(out, names):
        sp.run([llc,'-O3','-relocation-model=pic','-function-sections','-filetype=obj',
                '-verify-machineinstrs','-budget-traces',*extra,
                *['-budget-trace-function='+n for n in sorted(names)],
                mod+'.bc','-o',out],check=True)
    build(proposal, [])
    trial = symbols(proposal)
    assert sizes.keys()==trial.keys()
    eligible = {n for n in sizes if trial[n]<=sizes[n]}
    if len(eligible)==len(sizes):
        shutil.copyfile(proposal,target)
    elif eligible:
        build(target,eligible)
    else:
        shutil.copyfile(baseline,target)
    final = symbols(target)
    if final.keys()!=sizes.keys() or any(final[n]>sizes[n] for n in sizes):
        print('module fallback',mod,flush=True)
        shutil.copyfile(baseline,target)
        final = sizes
    print(src,mod,'grew',len(sizes)-len(eligible),'shrunk',sum(final[n]<v for n,v in sizes.items()),
          'saved',sum(sizes.values())-sum(final.values()),flush=True)
    for n,v in sizes.items():
        if v!=trial[n]:
            print(mod,n,v,trial[n],final[n])
