# REQUIRES: x86
# RUN: llvm-mc -filetype=obj -triple=x86_64 %s -o %t.o
# RUN: ld.lld -Ttext=0x200000 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
# RUN: ld.lld -Ttext=0x200000 --hot-section-offset=.text.hot.target:32 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=MOVED
# RUN: ld.lld -Ttext=0x200000 --hot-section-offset=.text.hot.target:48 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
# RUN: not ld.lld -Ttext=0x200000 --hot-section-offset=.text.hot.target:7 %t.o -o %t 2>&1 | FileCheck %s --check-prefix=ERR
# ERR: invalid --hot-section-offset: .text.hot.target:7

# BASE: 0000000000200000 T target
# BASE: 0000000000200010 T neighbor
# BASE: 0000000000200030 T end_marker
# MOVED: 0000000000200000 T neighbor
# MOVED: 0000000000200020 T target
# MOVED: 0000000000200030 T end_marker

.section .text.hot.target,"ax"
.p2align 4
.globl target, _start
_start:
target:
  jmp end_marker
.section .text.hot.neighbor,"ax"
.p2align 4
.globl neighbor
neighbor:
  .fill 17,1,0x90
.section .text.hot.end,"ax"
.p2align 4
.globl end_marker
end_marker:
  ret

# Explicit symbol ordering overrides the tuning request.
# RUN: echo target > %t.order
# RUN: ld.lld -Ttext=0x200000 --symbol-ordering-file=%t.order --hot-section-offset=.text.hot.target:32 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
# RUN: echo "SECTIONS { .text 0x200000 : { *(.text*) } }" > %t.script
# RUN: ld.lld -T %t.script --hot-section-offset=.text.hot.target:32 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
