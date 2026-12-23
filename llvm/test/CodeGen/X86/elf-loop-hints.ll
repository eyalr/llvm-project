; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -function-sections -filetype=obj %s -o %t
; RUN: llvm-readelf -S %t | FileCheck %s --check-prefix=OFF
; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -function-sections -x86-emit-loop-hints -filetype=obj %s -o %t.new
; RUN: llvm-readelf -x .llvm.loop.hints.v1 %t.new | FileCheck %s
; OFF-NOT: .llvm.loop.hints.v1
; CHECK: Hex dump of section '.llvm.loop.hints.v1'
; CHECK: 03000000 25101501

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
