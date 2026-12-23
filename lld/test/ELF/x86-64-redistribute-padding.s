# REQUIRES: x86
# RUN: llvm-mc -filetype=obj -triple=x86_64 %s -o %t.o
# RUN: ld.lld --section-start=.text=0x201000 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-redistribute-padding %t.o -o %t.move
# RUN: llvm-nm -n %t.move | FileCheck %s --check-prefix=MOVE
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-redistribute-padding -mllvm -x86-exchange-neighbors %t.o -o %t.both
# RUN: llvm-nm -n %t.both | FileCheck %s --check-prefix=BOTH
# RUN: echo first > %t.order
# RUN: ld.lld --symbol-ordering-file=%t.order %t.o -o %t.ordered
# RUN: ld.lld --symbol-ordering-file=%t.order -mllvm -x86-redistribute-padding -mllvm -x86-exchange-neighbors %t.o -o %t.keep
# RUN: cmp %t.ordered %t.keep
# RUN: echo 'SECTIONS { .text : { *(.text .text.*) } }' > %t.lds
# RUN: ld.lld -T %t.lds %t.o -o %t.script
# RUN: ld.lld -T %t.lds -mllvm -x86-redistribute-padding -mllvm -x86-exchange-neighbors %t.o -o %t.skip
# RUN: cmp %t.script %t.skip
# RUN: ld.lld -r %t.o -o %t.rel
# RUN: ld.lld -r -mllvm -x86-redistribute-padding -mllvm -x86-exchange-neighbors %t.o -o %t.noop
# RUN: cmp %t.rel %t.noop

# BASE: 201020 T first
# BASE: 201080 T anchor
# BASE: 2010a0 T second
# BASE: 2010d0 T neighbor
# BASE: 2010e0 T last
# MOVE: 201030 T first
# MOVE: 201080 T anchor
# MOVE: 2010a0 T second
# MOVE: 2010d0 T neighbor
# MOVE: 2010e0 T last
# BOTH: 201030 T first
# BOTH: 201080 T anchor
# BOTH: 2010a0 T neighbor
# BOTH: 2010b0 T second
# BOTH: 2010e0 T last

.globl _start, first, anchor, second, neighbor, last
.text
_start:
  .fill 32,1,0x90

.macro loopfn sym
.section .text.\sym,"ax",@progbits
.p2align 4
\sym:
  .fill 16,1,0x90
1:
  .fill 15,1,0x90
  jne 1b
  ret
.endm

loopfn first
.section .text.anchor,"ax",@progbits
.p2align 6
anchor:
  .fill 31,1,0x90
  ret
loopfn second
.section .text.neighbor,"ax",@progbits
.p2align 4
neighbor:
  ret
.section .text.last,"ax",@progbits
.p2align 4
last:
  ret
