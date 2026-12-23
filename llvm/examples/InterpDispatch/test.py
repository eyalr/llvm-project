"""Exercise the direct edge, a misprediction and a live-out across the join."""
import os
import subprocess as sp
import tempfile
from pathlib import Path

cases = range(64)
incoming = ', '.join(f'[ %next{i}, %b{i} ]' for i in cases)
targets = '\n'.join(f'i8 {i}, label %b{i}' for i in cases)
blocks = '\n'.join(f'b{i}:\n %next{i} = add i32 %sum, {i+1}\n br label %join' for i in cases)
indices = ', '.join(f'[ %idx, %b{i} ]' for i in cases)
ir = f"""
@data = constant [5 x i8] [i8 0, i8 1, i8 0, i8 2, i8 99]
define i32 @main() {{
entry:
 br label %header
join:
 %out = phi i32 {incoming}
 %prior = phi i32 {indices}
 %inc = add i32 %prior, 1
 br label %header
header:
 %idx = phi i32 [0, %entry], [%inc, %join]
 %sum = phi i32 [0, %entry], [%out, %join]
 %addr = getelementptr i8, ptr @data, i32 %idx
 %op = load i8, ptr %addr
 switch i8 %op, label %done [
 {targets}
 ]
{blocks}
done:
 ret i32 %sum
}}
"""
with tempfile.TemporaryDirectory() as temp:
    d = Path(temp)
    (d/'profile').write_text('1 1 1000\n2 0 1000\n')
    for limit in (0, 1, 2):
        env = dict(os.environ, DISPATCH_FN='main', DISPATCH_PROFILE=str(d/'profile'),
                   DISPATCH_LIMIT=str(limit), DISPATCH_SKIP='0')
        env.pop('DISPATCH_TRAIN', None)
        result = sp.run(['opt', '-load-pass-plugin', './fixed.so',
                         '-passes=interp-dispatch,verify', '-S'], input=ir,
                        env=env, check=True, text=True, stdout=sp.PIPE)
        assert result.stdout.count('icmp eq i8') == limit
        sp.run(['clang', '-x', 'ir', '-', '-o', d/'run'], input=result.stdout,
               text=True, check=True)
        assert sp.run([d/'run']).returncode == 7

    # A direct use of the old header index in the latch would increment
    # twice on misses. This unsupported shape must remain untouched.
    unsafe = ir.replace('add i32 %prior, 1', 'add i32 %idx, 1')
    result = sp.run(['opt', '-load-pass-plugin', './fixed.so',
                     '-passes=interp-dispatch,verify', '-S'], input=unsafe,
                    env=env, check=True, text=True, stdout=sp.PIPE)
    assert 'dispatch.guard' not in result.stdout

    # The step counter is incremented inside the header. Its previous value
    # arrives directly from the latch, as in SQLite. Five dispatches occur.
    counter = ir.replace(' %addr =', ''' %count = phi i32 [0, %entry], [%steps, %join]
 %steps = add i32 %count, 1
 %addr =''').replace('ret i32 %sum', 'ret i32 %steps')
    result = sp.run(['opt', '-load-pass-plugin', './fixed.so',
                     '-passes=interp-dispatch,verify', '-S'], input=counter,
                    env=env, check=True, text=True, stdout=sp.PIPE)
    assert result.stdout.count('icmp eq i8') == 2
    sp.run(['clang', '-x', 'ir', '-', '-o', d/'run'], input=result.stdout,
           text=True, check=True)
    assert sp.run([d/'run']).returncode == 5
