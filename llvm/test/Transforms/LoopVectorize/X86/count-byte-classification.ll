; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=4 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=WIDTH4
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=nehalem -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=SSE
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -epilogue-vectorization-force-VF=8 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=EPILOGUE8

@sane_ctype = dso_local local_unnamed_addr constant <{ [128 x i8], [128 x i8] }> <{ [128 x i8] c"@@@@@@@@@AA@@A@@@@@@@@@@@@@@@@@@\01   \10   \10\10\08\10  \10 \02\02\02\02\02\02\02\02\02\02     \08 \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\08\08\80\10  \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\10\10\80 @", [128 x i8] zeroinitializer }>, align 16
@many_ranges = internal constant <{ [8 x i8], [248 x i8] }> <{ [8 x i8] c"\00\02\00\04\00\02\00\04", [248 x i8] zeroinitializer }>, align 1

; The byte comparisons fit in one vector even when the accumulator needs two.
define i64 @count_alnum(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_alnum(
; CHECK:       vector.body:
; CHECK-NOT:     @sane_ctype
; CHECK-COUNT-2: load <8 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:         icmp ult <8 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:       middle.block:
; CHECK:       vec.epilog.vector.body:
; CHECK:         phi <4 x i64>
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@sane_ctype
; WIDTH4-LABEL: define i64 @count_alnum(
; WIDTH4:       vector.body:
; WIDTH4:         phi <4 x i64>
; WIDTH4-NOT:     <8 x
; WIDTH4:       ret i64
; SSE-LABEL: define i64 @count_alnum(
; SSE-NOT:     <8 x
; SSE:         ret i64
; EPILOGUE8-LABEL: define i64 @count_alnum(
; EPILOGUE8:       vec.epilog.vector.body:
; EPILOGUE8:         phi <8 x i64>
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %masked = and i8 %flags, 6
  %class = icmp ne i8 %masked, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

; The extra candidate must actually replace the lookup.
define i64 @count_many_ranges(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_many_ranges(
; CHECK-NOT:     <8 x
; CHECK:         getelementptr inbounds {{.*}}@many_ranges
; CHECK-NOT:     <8 x
; CHECK:         ret i64
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @many_ranges, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %masked = and i8 %flags, 6
  %class = icmp ne i8 %masked, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

define i64 @count_optsize(ptr readonly %src, i64 %n) optsize {
; CHECK-LABEL: define i64 @count_optsize(
; CHECK-NOT:     <8 x
; CHECK:         ret i64
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %masked = and i8 %flags, 6
  %class = icmp ne i8 %masked, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}
