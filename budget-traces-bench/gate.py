"""Accept linked layouts only within both original budgets."""
import sys, shutil, subprocess as sp
from pathlib import Path
def measure(p):
    out = sp.check_output(['size','-A',p],text=True)
    return int(next(line.split()[1] for line in out.splitlines() if line.startswith('.text '))),p.stat().st_size

print('seed version text file delta_text delta_file action')
for ref in sorted(Path('main').glob('*.so')):
    baseline=measure(ref)
    for v in ['main']+sys.argv[1:]:
        p=Path(v,ref.name)
        size=measure(p)
        delta=[a-b for a,b in zip(size,baseline)]
        action='accept'
        if max(delta)>0:
            action='retain-main'
            shutil.copyfile(ref,p)
        print(ref.stem,v,*size,*delta,action)
