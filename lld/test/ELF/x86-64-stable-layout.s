# REQUIRES: x86
# RUN: llvm-mc -filetype=obj -triple=x86_64 %s -o %t.o
# RUN: echo '.text.first 7 16 1' > %t.map
# RUN: echo '.text.child 1 24 1' >> %t.map
# RUN: echo '.text.second 1 0 1' >> %t.map
# RUN: ld.lld --section-start=.text=0x201000 %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-stable-layout=%t.map %t.o -o %t.move
# RUN: llvm-nm -n %t.move | FileCheck %s --check-prefix=MOVE
# RUN: echo '.text.first 7 16 1' > %t.third
# RUN: echo '.text.child 1 40 1' >> %t.third
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-stable-layout=%t.third %t.o -o %t.allow
# RUN: llvm-nm -n %t.allow | FileCheck %s --check-prefix=MOVE
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-stable-layout=%t.third -mllvm -x86-stable-layout-strict %t.o -o %t.strict
# RUN: cmp %t %t.strict
# RUN: echo first > %t.order
# RUN: ld.lld --symbol-ordering-file=%t.order %t.o -o %t.ordered
# RUN: ld.lld --symbol-ordering-file=%t.order -mllvm -x86-stable-layout=%t.map %t.o -o %t.keep
# RUN: cmp %t.ordered %t.keep
# RUN: echo 'SECTIONS { .text : { *(.text .text.*) } }' > %t.lds
# RUN: ld.lld -T %t.lds %t.o -o %t.script
# RUN: ld.lld -T %t.lds -mllvm -x86-stable-layout=%t.map %t.o -o %t.skip
# RUN: cmp %t.script %t.skip
# RUN: ld.lld -r %t.o -o %t.rel
# RUN: ld.lld -r -mllvm -x86-stable-layout=%t.map %t.o -o %t.noop
# RUN: cmp %t.rel %t.noop
# RUN: echo '.text.first 7 64 1' > %t.bad
# RUN: not ld.lld -mllvm -x86-stable-layout=%t.bad %t.o -o %t.err 2>&1 | FileCheck %s --check-prefix=ERR
# ERR: invalid x86 stable layout record
# BASE: 201000 T first
# BASE: 201008 T child
# BASE: 201010 T second
# BASE: 201020 T anchor
# MOVE: 201000 T second
# MOVE: 201010 T first
# MOVE: 201018 T child
# MOVE: 201020 T anchor

.globl _start, first, child, second, anchor
.text
_start:
.section .text.first,"ax",@progbits
.p2align 4
first:
  .fill 7,1,0x90
.section .text.child,"ax",@progbits
.p2align 3
child:
  ret
.section .text.second,"ax",@progbits
.p2align 4
second:
  ret
.section .text.anchor,"ax",@progbits
.p2align 4
anchor:
  ret
