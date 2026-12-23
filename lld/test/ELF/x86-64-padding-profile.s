# REQUIRES: x86
# RUN: llvm-mc -filetype=obj -triple=x86_64 %s -o %t.o
# RUN: echo '.text.hot 34 100 16 75' > %t.p
# RUN: echo '.text.busy 35 500 0 0' >> %t.p
# RUN: ld.lld --section-start=.text=0x201000 %t.o -o %t.base
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-redistribute-padding -mllvm -x86-padding-profile=%t.p %t.o -o %t.out
# RUN: llvm-nm -n %t.out | FileCheck %s
# RUN: echo '.text.cold 40 1 0 0' >> %t.p
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-redistribute-padding -mllvm -x86-padding-profile=%t.p %t.o -o %t.keep
# RUN: cmp %t.base %t.keep
# RUN: echo '.text.hot 35 100 16 75' > %t.p
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-redistribute-padding -mllvm -x86-padding-profile=%t.p %t.o -o %t.stale
# RUN: cmp %t.base %t.stale
# RUN: echo '.text.hot 34 100 16 5' > %t.p
# RUN: ld.lld --section-start=.text=0x201000 -mllvm -x86-redistribute-padding -mllvm -x86-padding-profile=%t.p %t.o -o %t.low
# RUN: cmp %t.base %t.low
# RUN: echo '.text.hot 34 100 99 75' > %t.p
# RUN: not ld.lld -mllvm -x86-redistribute-padding -mllvm -x86-padding-profile=%t.p %t.o -o %t.bad 2>&1 | FileCheck %s --check-prefix=ERR
# ERR: invalid x86 padding profile record

# The two endpoints consume 48 bytes each after rounding. Keep the sampled
# neighbor and the final section fixed while removing the split at 0x201030.
# CHECK: 201020 T cold
# CHECK: 201050 T busy
# CHECK: 201080 T hot
# CHECK: 2010b0 T last

.globl _start, hot, busy, cold, last
.text
_start:
  .fill 32,1,0x90
.section .text.hot,"ax",@progbits
.p2align 4
hot:
  .fill 16,1,0x90
1:
  .fill 15,1,0x90
  jne 1b
  ret
.section .text.busy,"ax",@progbits
.p2align 4
busy:
  .fill 34,1,0x90
  ret
.section .text.cold,"ax",@progbits
.p2align 4
cold:
  .fill 39,1,0x90
  ret
.section .text.last,"ax",@progbits
.p2align 4
last:
  ret
