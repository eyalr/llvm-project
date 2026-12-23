"""Round bootstrap. Keep the six observations from a process together."""
from random import Random
from statistics import median, geometric_mean
from pathlib import Path

rng = Random(1138)
for lang, variants in [('py', ['copy','capmain','capk4']), ('lua',['copy','f3','k4']),
                        ('sql',['copy','f0','k4'])]:
    rows = {}
    for line in Path('results',lang+'.confirm').read_text().splitlines():
        r, name, *t = line.split()
        rows.setdefault(int(r),[]).append(list(map(float,t)))
    for a,b in [(0,1),(0,2),(0,3)] + ([(2,3)] if lang == 'py' else []):
        pairs = [[t[a]/t[b] for t in g] for g in rows.values()]
        def score(sample):
            return geometric_mean(map(median,zip(*sample)))
        dist = sorted(score(rng.choices(pairs,k=len(pairs))) for _ in range(4000))
        print(lang, (['main']+variants)[a],variants[b-1],
              *(round(x,4) for x in (score(pairs),dist[99],dist[3899])))
