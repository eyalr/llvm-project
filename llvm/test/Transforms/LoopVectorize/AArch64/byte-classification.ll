; RUN: opt -passes=loop-vectorize -mtriple=aarch64-unknown-linux-gnu -mcpu=neoverse-n1 -force-vector-interleave=1 -enable-epilogue-vectorization=false -verify-each -vplan-verify-each -S %s | FileCheck %s

@classes = private constant <{ [17 x i8], [239 x i8] }> <{ [17 x i8] c"\00\00\00\00\00\00\00\00\00\07\07\07\07\07\00\00\07", [239 x i8] zeroinitializer }>

; A byte mask is cheaper than a vector select on this target.
define void @classify(ptr noalias readonly %src, ptr noalias writeonly %dst,
                      i64 %n) {
; CHECK-LABEL: define void @classify(
; CHECK:       vector.body:
; CHECK:         [[BYTES:%.*]] = load <16 x i8>
; CHECK:         [[BYTE:%.*]] = freeze <16 x i8> [[BYTES]]
; CHECK:         [[OFFSET:%.*]] = sub <16 x i8> [[BYTE]], splat (i8 9)
; CHECK:         [[RANGE:%.*]] = icmp ult <16 x i8> [[OFFSET]], splat (i8 5)
; CHECK:         [[SINGLE:%.*]] = icmp eq <16 x i8> [[BYTE]], splat (i8 16)
; CHECK:         [[CLASS:%.*]] = or <16 x i1> [[RANGE]], [[SINGLE]]
; CHECK:         [[MASK:%.*]] = sext <16 x i1> [[CLASS]] to <16 x i8>
; CHECK:         [[RESULT:%.*]] = and <16 x i8> [[MASK]], splat (i8 7)
; CHECK:         store <16 x i8> [[RESULT]]
; CHECK:       loop:
; CHECK:         getelementptr {{.*}}i8, ptr @classes
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %c = load i8, ptr %src.ptr, align 1
  %index = zext i8 %c to i64
  %table.ptr = getelementptr inbounds i8, ptr @classes, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %class, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
