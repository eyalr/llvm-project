; RUN: echo ".text.matches 32" > %t.map
; RUN: echo ".text.matches 16" > %t.clear
; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -function-sections -filetype=obj %s -o %t
; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -function-sections -filetype=obj -x86-loop-layout=%t.map %s -o %t.new
; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -function-sections -filetype=obj -x86-loop-layout=%t.clear %s -o %t.same
; RUN: cmp %t %t.same
; RUN: llvm-objdump -d %t | FileCheck %s --check-prefix=BASE
; RUN: llvm-objdump -d %t.new | FileCheck %s --check-prefix=MOVE
; RUN: not llc -mtriple=x86_64-linux -mcpu=znver4 -function-sections -filetype=obj -x86-loop-layout=%t.missing %s -o %t.bad 2>&1 | FileCheck %s --check-prefix=ERR
; ERR: cannot open loop layout
; BASE: 9: 0f 1f 80 00 00 00 00
; BASE: 10: 31 f6
; BASE: 23: 75 eb
; BASE: 25: c3
; MOVE: 9: 31 f6
; MOVE: 1c: 75 eb
; MOVE: 1e: 0f 1f 80 00 00 00 00
; MOVE: 25: c3

define i64 @matches(ptr %p, ptr %unused, i64 %n) {
entry:
  %zero = icmp eq i64 %n, 0
  br i1 %zero, label %exit, label %loop
exit:
  %res = phi i64 [ 0, %entry ], [ %sum, %loop ]
  ret i64 %res
loop:
  %i = phi i64 [ %inc, %loop ], [ 0, %entry ]
  %s = phi i64 [ %sum, %loop ], [ 0, %entry ]
  %ptr = getelementptr inbounds i8, ptr %p, i64 %i
  %b = load i8, ptr %ptr
  %eq = icmp eq i8 %b, 10
  %z = zext i1 %eq to i64
  %sum = add i64 %s, %z
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
}
