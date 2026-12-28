from pathlib import Path
import sys

cases = {
    "space": lambda c: c == 32 or 9 <= c <= 13,
    "json_space": lambda c: c in (9, 10, 13, 32),
    "json_stop": lambda c: c < 32 or c in (34, 92),
    "ident": lambda c: c == 95 or 48 <= c <= 57 or 65 <= c <= 90 or 97 <= c <= 122,
    "hex": lambda c: 48 <= c <= 57 or 65 <= c <= 70 or 97 <= c <= 102,
    "ascii": lambda c: c < 128,
    "non_ascii": lambda c: c >= 128,
    "wrap": lambda c: c >= 252 or c <= 2,
    "last": lambda c: c == 255,
    "empty": lambda c: False,
    "all": lambda c: True,
    "nonboolean": lambda c: 255 if c == 32 or 9 <= c <= 13 else 130,
    "sqlite_lower": lambda c: c ^ 32 if 65 <= c <= 90 else c,
    "masked_flags": lambda c: (((32 if 65 <= c <= 90 else 0) |
                                (32 if 97 <= c <= 122 else 0) |
                                (16 if 48 <= c <= 57 else 0) |
                                (3 if c == 32 or 9 <= c <= 13 else 0) |
                                (8 if 65 <= c <= 70 or 97 <= c <= 102 else 0))),
    "parity": lambda c: c % 2,
    "half_dense": lambda c: (c * 71 + 52) % 149 < 69,
}
if len(sys.argv) != 2:
    sys.exit(f"usage: {sys.argv[0]} OUTPUT")

with Path(sys.argv[1]).open("w") as f:
    for name, pred in cases.items():
        data = [str(int(pred(c))) for c in range(256)]
        mask = 32 if name == 'masked_flags' else 255
        f.write(f'TABLE({name}, {mask},\n')
        f.write(',\n'.join('  ' + ', '.join(data[i:i+16]) for i in range(0, 256, 16)))
        f.write(')\n')
