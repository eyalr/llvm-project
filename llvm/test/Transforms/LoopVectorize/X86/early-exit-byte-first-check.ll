; RUN: opt -passes='default<O3>' -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -verify-loop-lcssa -vplan-verify-each -S %s | FileCheck %s --check-prefix=O3
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -verify-dom-info -verify-loop-info -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=32 -force-vector-interleave=2 -verify-each -S %s | FileCheck %s --check-prefix=UF2

@stop = internal constant <{ [93 x i8], [163 x i8] }> <{ [93 x i8] c"\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\00\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [163 x i8] zeroinitializer }>

declare i64 @llvm.umin.i64(i64, i64)

; The early-exit live-outs include both a cloned header value and an induction
; start. Short inputs still enter the scalar loop.
define { i64, i8 } @first_byte_live_outs(ptr readonly dereferenceable(256) %src, i64 %n, i64 %start) {
; O3-LABEL: define { i64, i8 } @first_byte_live_outs(
; O3:       vector.first.check:
; O3:         getelementptr inbounds nuw i8, ptr @stop
; O3:         load <{{[0-9]+}} x i8>
; CHECK-LABEL: define { i64, i8 } @first_byte_live_outs(
; CHECK:       br i1 {{%.*}}, label %scalar.ph, label %vector.first.check
; CHECK:       vector.first.check:
; CHECK:         [[FIRST:%.*]] = load i8, ptr {{%.*}}, align 1{{$}}
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         [[TEST:%.*]] = icmp eq i8 {{%.*}}, 0
; CHECK-NEXT:    br i1 [[TEST]], label %vector.ph, label %stopped{{$}}
; CHECK:       vector.ph:
; CHECK:       vector.body:
; CHECK:         load <{{[0-9]+}} x i8>
; CHECK:       vector.early.exit:
; CHECK:       loop:
; CHECK:         load i8
; CHECK:       stopped:
; CHECK-DAG:     phi i64 {{.*}}[ %start, %vector.first.check ]
; CHECK-DAG:     phi i8 {{.*}}[ [[FIRST]], %vector.first.check ]
; UF2-LABEL: define { i64, i8 } @first_byte_live_outs(
; UF2-NOT:       vector.first.check
; UF2-NOT:       vector.body:
; UF2:         ret { i64, i8 }
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %done, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %result.i = phi i64 [ %start, %entry ], [ %result.next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1, !invariant.load !1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %keep = icmp eq i8 %class, 0
  br i1 %keep, label %latch, label %stopped, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %result.next = add i64 %result.i, 1
  %last = icmp eq i64 %next, %limit
  br i1 %last, label %done, label %loop

stopped:
  %stop.i = phi i64 [ %result.i, %loop ]
  %stop.byte = phi i8 [ %byte, %loop ]
  %first = insertvalue { i64, i8 } poison, i64 %stop.i, 0
  %result = insertvalue { i64, i8 } %first, i8 %stop.byte, 1
  ret { i64, i8 } %result

done:
  ret { i64, i8 } zeroinitializer
}

; The vector scan can handle a freeze, but the scalar precheck cannot duplicate
; the nondeterministic instruction.
define i64 @skip_freeze(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @skip_freeze(
; CHECK-NOT:     vector.first.check
; CHECK:       vector.body:
; CHECK:         load <{{[0-9]+}} x i8>
; CHECK-NOT:     vector.first.check
; CHECK:       ret i64
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %frozen = freeze i8 %byte
  %index = zext i8 %frozen to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !2

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The first-byte check is omitted when training never took the early exit.
define i64 @skip_unobserved_exit(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @skip_unobserved_exit(
; CHECK-NOT:     vector.first.check
; CHECK:       vector.body:
; CHECK:         load <{{[0-9]+}} x i8>
; CHECK-NOT:     vector.first.check
; CHECK:       ret i64
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !3

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

!0 = !{!"branch_weights", i32 10000, i32 1}
!1 = !{}
!2 = !{!"branch_weights", i32 1, i32 10000}
!3 = !{!"branch_weights", i32 0, i32 10000}
