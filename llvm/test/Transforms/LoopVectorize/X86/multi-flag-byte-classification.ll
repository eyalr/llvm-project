; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-interleave=1 -enable-epilogue-vectorization=false -verify-each -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=4 -force-vector-interleave=1 -enable-epilogue-vectorization=false -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=MULTI

; Letters and digits have distinct flag bits, but their union is a byte class.
@flags = internal constant <{ [123 x i8], [133 x i8] }> <{ [123 x i8] c"\00\00\00\00\00\00\00\00\00\03\03\03\03\03\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\03\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\10\10\10\10\10\10\10\10\10\10\00\00\00\00\00\00\00\0A\0A\0A\0A\0A\0A\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\00\00\00\00\00\00\0A\0A\0A\0A\0A\0A\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08", [133 x i8] zeroinitializer }>, align 1

@sane_ctype = dso_local local_unnamed_addr constant <{ [128 x i8], [128 x i8] }> <{ [128 x i8] c"@@@@@@@@@AA@@A@@@@@@@@@@@@@@@@@@\01   \10   \10\10\08\10  \10 \02\02\02\02\02\02\02\02\02\02     \08 \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\08\08\80\10  \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\10\10\80 @", [128 x i8] zeroinitializer }>, align 16

define void @is_alnum(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @is_alnum(
; CHECK:       vector.body:
; CHECK:         [[BYTE:%.*]] = load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @flags
; CHECK:         [[FROZEN:%.*]] = freeze <[[VF]] x i8> [[BYTE]]
; CHECK:         icmp ult <[[VF]] x i8>
; CHECK-NOT:     @flags
; CHECK:         store <[[VF]] x i8>
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@flags
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @flags, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %alnum.flags = and i8 %flags, 24
  %class = icmp ne i8 %alnum.flags, 0
  %out = zext i1 %class to i8
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %out, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @is_not_alnum(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @is_not_alnum(
; CHECK:       vector.body:
; CHECK:         [[BYTE:%.*]] = load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @flags
; CHECK:         [[FROZEN:%.*]] = freeze <[[VF]] x i8> [[BYTE]]
; CHECK:         icmp ult <[[VF]] x i8>
; CHECK-NOT:     @flags
; CHECK:         store <[[VF]] x i8>
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@flags
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @flags, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %alnum.flags = and i8 %flags, 24
  %class = icmp eq i8 0, %alnum.flags
  %out = zext i1 %class to i8
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %out, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; One output still needs the separate letter and digit bits.
define void @preserve_flag_bits(ptr noalias readonly %src, ptr noalias writeonly %dst,
                                ptr noalias writeonly %flag.output, i64 %n) {
; MULTI-LABEL: define void @preserve_flag_bits(
; MULTI:       vector.body:
; MULTI:         getelementptr inbounds {{.*}}@flags
; MULTI:       loop:
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @flags, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %alnum.flags = and i8 %flags, 24
  %class = icmp ne i8 %alnum.flags, 0
  %flags.ptr = getelementptr inbounds i8, ptr %flag.output, i64 %i
  store i8 %alnum.flags, ptr %flags.ptr, align 1
  %out = zext i1 %class to i8
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %out, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

declare i64 @llvm.umin.i64(i64, i64)

; The folded predicate is still the root of the profiled early exit.
define i64 @find_non_alnum(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @find_non_alnum(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @flags
; CHECK:         icmp ult <[[VF]] x i8>
; CHECK-NOT:     @flags
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @flags, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %alnum.flags = and i8 %flags, 24
  %stop = icmp eq i8 %alnum.flags, 0
  br i1 %stop, label %exit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The pointer induction and i32 reduction model Git's blame score. At VF8,
; scalarized table loads also need to be assembled into a byte vector for the
; mask and comparison.
define i32 @count_alnum(ptr readonly %start, ptr readonly %end) {
; CHECK-LABEL: define i32 @count_alnum(
; CHECK:       vector.body:
; CHECK:         [[BYTE:%.*]] = load <8 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:         [[FROZEN:%.*]] = freeze <8 x i8> [[BYTE]]
; CHECK:         icmp ult <8 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:       middle.block:
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@sane_ctype
entry:
  %nonempty = icmp ult ptr %start, %end
  br i1 %nonempty, label %loop, label %exit

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %loop ]
  %score = phi i32 [ 1, %entry ], [ %score.next, %loop ]
  %byte = load i8, ptr %p, align 1
  %offset = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %offset
  %flags = load i8, ptr %table.ptr, align 1
  %masked = and i8 %flags, 6
  %isalnum = icmp ne i8 %masked, 0
  %one.or.zero = zext i1 %isalnum to i32
  %score.next = add i32 %score, %one.or.zero
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %continue = icmp ult ptr %next, %end
  br i1 %continue, label %loop, label %exit

exit:
  %result = phi i32 [ 1, %entry ], [ %score.next, %loop ]
  ret i32 %result
}

!0 = !{!"branch_weights", i32 1, i32 10000}
