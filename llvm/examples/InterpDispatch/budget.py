"""Filter linked candidates. Never infer a speedup from passing this check."""
import sys

baseline = {}
for line in open(sys.argv[1]):
    lang, version, text, file, symbol = line.split()
    size = int(text), int(file), int(symbol, 16)
    if version == 'main':
        baseline[lang] = size
        continue
    delta = [x-y for x, y in zip(size, baseline[lang])]
    print(lang, version, 'eligible' if max(delta) <= 0 else 'reject', *delta)
