# REQUIRES: x86
# RUN: llvm-mc -filetype=obj -triple=x86_64 %s -o %t.o
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-use-loop-hints=false %t.o -o %t
# RUN: llvm-nm -n %t | FileCheck %s --check-prefix=BASE
# RUN: ld.lld --section-start=.text=0x201000 %t.o -o %t.new
# RUN: llvm-nm -n %t.new | FileCheck %s --check-prefix=MOVE
# RUN: ld.lld --section-start=.text=0x201020 -mllvm -x86-use-loop-hints=false %t.o -o %t.good
# RUN: ld.lld --section-start=.text=0x201020 %t.o -o %t.keep
# RUN: cmp %t.good %t.keep
# RUN: echo first > %t.order
# RUN: ld.lld --symbol-ordering-file=%t.order -mllvm -x86-use-loop-hints=false %t.o -o %t.ordered
# RUN: ld.lld --symbol-ordering-file=%t.order %t.o -o %t.skip
# RUN: cmp %t.ordered %t.skip
# RUN: echo 'SECTIONS { .text : { *(.text .text.*) } }' > %t.lds
# RUN: ld.lld -T %t.lds -mllvm -x86-use-loop-hints=false %t.o -o %t.script
# RUN: ld.lld -T %t.lds %t.o -o %t.noop
# RUN: cmp %t.script %t.noop
# RUN: ld.lld -r -mllvm -x86-use-loop-hints=false %t.o -o %t.rel
# RUN: ld.lld -r %t.o -o %t.rel2
# RUN: cmp %t.rel %t.rel2

# BASE: 201020 T first
# BASE: 201050 T peer
# BASE: 201080 T anchor
# MOVE: 201020 T peer
# MOVE: 201050 T first
# MOVE: 201080 T anchor

.globl _start,first,peer,anchor
.text
_start:
  .fill 32,1,0x90
.section .text.first,"ax",@progbits
.p2align 4
first:
  .fill 16,1,0x90
1:
  .fill 15,1,0x90
  jne 1b
  ret
.section .text.peer,"ax",@progbits
.p2align 4
peer:
  .fill 44,1,0x90
  ret
.section .text.anchor,"ax",@progbits
.p2align 4
anchor:
  ret

# Section 3 is .text.first. An invalid section index must be ignored.
.section .llvm.loop.hints.v1,"e",@progbits
.long 3
.byte 33,16,17,1
.long 0xffffffff
.byte 44,16,17,1
