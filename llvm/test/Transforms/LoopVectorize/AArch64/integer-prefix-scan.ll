; RUN: opt -passes='loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>' -verify-loop-lcssa -mtriple=aarch64 -mattr=+neon -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=aarch64 -mattr=+sve -S %s | FileCheck %s

; A two-lane exclusive scan can reuse the initial shift for the output.
define i64 @exclusive64(ptr noalias %a, ptr noalias %b, i64 %n, i64 %start) {
; CHECK-LABEL: define i64 @exclusive64(
; CHECK:       prefix.scan.body:
; CHECK:       [[CARRY:%.*]] = phi <2 x i64>
; CHECK:       [[DATA:%.*]] = load <2 x i64>
; CHECK:       [[FIRST:%.*]] = shufflevector <2 x i64> zeroinitializer, <2 x i64> [[DATA]], <2 x i32> <i32 1, i32 2>
; CHECK:       [[SUM:%.*]] = add <2 x i64> [[DATA]], [[FIRST]]
; CHECK:       [[OUT:%.*]] = add <2 x i64> [[FIRST]], [[CARRY]]
; CHECK:       store <2 x i64> [[OUT]]
; CHECK:       prefix.scan.scalar.ph:
; CHECK:       ret i64
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ %start, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  %q = getelementptr inbounds i64, ptr %b, i64 %i
  store i64 %sum, ptr %q
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %next
}

; Loading after a store to the same element uses the stored value.
define i64 @store_then_reload(ptr %a, i64 %n, i64 %start) {
; CHECK-LABEL: define i64 @store_then_reload(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i64
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ %start, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  store i64 %sum, ptr %p
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %next
}
