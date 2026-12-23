"""Compare JSON round trips and decompression results across the linked images."""
import ctypes as C
import json
from pathlib import Path
import random

rng = random.Random(3021)
def check(path):
    lib=C.CDLL(str(path.absolute()))
    lib.cJSON_Parse.restype=C.c_void_p
    lib.cJSON_PrintUnformatted.restype=C.c_void_p
    lib.cJSON_PrintUnformatted.argtypes=[C.c_void_p]
    lib.cJSON_Delete.argtypes=[C.c_void_p]
    lib.cJSON_free.argtypes=[C.c_void_p]
    for value in objects:
        parsed=lib.cJSON_Parse(json.dumps(value).encode())
        assert parsed
        out=lib.cJSON_PrintUnformatted(parsed)
        assert out and json.loads(C.string_at(out))==value
        lib.cJSON_free(out)
        lib.cJSON_Delete(parsed)
    for b in buffers:
        dst=C.create_string_buffer(len(b)*2+64)
        n=lib.LZ4_compress_default(b,dst,len(b),len(dst))
        assert n>0
        dec=C.create_string_buffer(len(b))
        assert lib.LZ4_decompress_safe(dst,dec,n,len(dec))==len(b)
        assert dec.raw==b

objects=[{'id':k, 'name':'abc\\\n"','data':[True,False,None,{'v':rng.randrange(100000)}]} for k in range(64)]
buffers=[rng.randbytes(n) for n in (1,15,16,31,64,127,4096,65536)]+[b'abxyz'*10000]
for name in ['main','fit','cap','both','control/main','control/fit','control/phase','frozen']:
    for path in sorted(Path(name).glob('*.so')):
        check(path)
    print(name,len(list(Path(name).glob('*.so'))))
