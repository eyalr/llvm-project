#!/usr/bin/env python3
"""Emit independently callable fixed-vector probes with a scalar pointer ABI."""

print('target triple = "x86_64-unknown-linux-gnu"')
print('target datalayout = "e-p:64:64-n8:16:32:64"')
print('@observed = external global i64')
for width in (8, 16, 32, 64):
    for result in (8, 16, 32, 64):
        vector = f'<{width} x i1>'
        intrinsic = f'@llvm.experimental.cttz.elts.i{result}.v{width}i1'
        print(f'declare i{result} {intrinsic}({vector}, i1 immarg)')
        for guarded in (0, 1):
            print(f'define i64 @mask_{width}_{result}_{guarded}(ptr %p) {{')
            print('entry:')
            noundef = '' if guarded else ', !noundef !0'
            print(f'  %mask = load {vector}, ptr %p, align 1{noundef}')
            print(f'  %packed = bitcast {vector} %mask to i{width}')
            if guarded:
                print(f'  %test = icmp ne i{width} %packed, 0')
                print('  br i1 %test, label %hit, label %miss')
                print('miss:')
                print('  ret i64 -1')
                print('hit:')
            else:
                packed = '%packed'
                if width < 64:
                    print(f'  %wide = zext i{width} %packed to i64')
                    packed = '%wide'
                print(f'  store volatile i64 {packed}, ptr @observed, align 8')
            flag = ('false', 'true')[guarded]
            print(f'  %lane = call i{result} {intrinsic}({vector} %mask, i1 {flag})')
            if result < 64:
                print(f'  %output = zext i{result} %lane to i64')
            print(f'  ret i64 {"%output" if result < 64 else "%lane"}')
            print('}')
print('!0 = !{}')
