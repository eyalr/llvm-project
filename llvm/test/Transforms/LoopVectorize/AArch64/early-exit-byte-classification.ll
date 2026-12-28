; RUN: opt -passes=loop-vectorize -mtriple=aarch64-unknown-linux-gnu -mcpu=neoverse-n1 -force-vector-interleave=1 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefixes=CHECK,NEON
; RUN: opt -passes=loop-vectorize -mtriple=aarch64-unknown-linux-gnu -mcpu=neoverse-v1 -force-vector-interleave=1 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefixes=CHECK,SVE

@stop = internal constant <{ [93 x i8], [163 x i8] }> <{ [93 x i8] c"\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\00\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [163 x i8] zeroinitializer }>

declare i64 @llvm.umin.i64(i64, i64)

define i64 @find_json_stop(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @find_json_stop(
; CHECK:       vector.body:
; NEON:          load <16 x i8>
; SVE:           load <vscale x 16 x i8>
; CHECK-NOT:     @stop
; NEON:          icmp ult <16 x i8>
; SVE:           icmp ult <vscale x 16 x i8>
; CHECK-NOT:     @stop
; CHECK:       vector.early.exit:
; NEON:          @llvm.experimental.cttz.elts.i64.v16i1
; SVE:           @llvm.experimental.cttz.elts.i64.nxv16i1
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @stop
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
  br i1 %stop, label %exit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

!0 = !{!"branch_weights", i32 1, i32 2000}
