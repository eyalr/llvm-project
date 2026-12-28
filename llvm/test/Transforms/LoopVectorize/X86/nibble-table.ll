; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=16 -force-vector-interleave=1 -enable-epilogue-vectorization=false -verify-each -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' \
; RUN:   -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=16 \
; RUN:   -force-vector-interleave=1 -enable-epilogue-vectorization=false \
; RUN:   -verify-each -verify-dom-info -verify-loop-info -verify-scev -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes='default<O3>' -mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64-v3 \
; RUN:   -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=O3

@local_digits = private unnamed_addr constant [16 x i8] c"0123456789ABCDEF", align 16
@wrapping = internal constant [16 x i8] c"\F8\F9\FA\FB\FC\FD\FE\FF\00\01\02\03\04\05\06\07"
@two_ranges = internal constant [16 x i8] c"\FA\FB\FC\FD\FE\1A\1B\1C\1D\1E\1F\20\21\22\23\24"
@short_table = internal constant [15 x i8] c"0123456789ABCDE"
@irregular = internal constant [16 x i8] c"01233ABC9XYZabcd"
@undefined = internal constant [16 x i8] [i8 48, i8 49, i8 50, i8 51, i8 52, i8 53, i8 54, i8 undef, i8 56, i8 57, i8 65, i8 66, i8 67, i8 68, i8 69, i8 70]
@interposable = constant [16 x i8] c"0123456789ABCDEF"
@mutable = internal global [16 x i8] c"0123456789ABCDEF"

define void @encode_nibbles(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; O3-LABEL: define void @encode_nibbles(
; O3:       vector.body:
; O3-NOT:     load i8
; O3:         load <32 x i8>
; O3-NOT:     load i8
; O3:         store <64 x i8>
; O3:       vec.epilog.vector.body:
; O3-NOT:     load i8
; O3:         load <16 x i8>
; O3-NOT:     load i8
; O3:         store <32 x i8>
; O3:       loop:
; O3:         load i8
; CHECK-LABEL: define void @encode_nibbles(
; CHECK:       vector.body:
; CHECK-NOT:     @local_digits
; CHECK:         [[LOAD:%.*]] = load <16 x i8>
; CHECK:         [[FROZEN:%.*]] = freeze <16 x i8> [[LOAD]]
; CHECK:         [[HIGH:%.*]] = lshr <16 x i8> [[FROZEN]], splat (i8 4)
; CHECK:         [[ABOVE:%.*]] = icmp sgt <16 x i8> [[HIGH]], splat (i8 9)
; CHECK:         [[BIAS:%.*]] = select <16 x i1> [[ABOVE]], <16 x i8> splat (i8 55), <16 x i8> splat (i8 48)
; CHECK:         add <16 x i8> [[HIGH]], [[BIAS]]
; CHECK-NOT:     @local_digits
; CHECK:         [[LOW:%.*]] = and <16 x i8> {{%.*}}, splat (i8 15)
; CHECK:         icmp sgt <16 x i8> [[LOW]], splat (i8 9)
; CHECK-NOT:     @local_digits
; CHECK:         store <32 x i8>
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @local_digits
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %wide = zext i8 %byte to i32
  %high = lshr i32 %wide, 4
  %high.index = zext nneg i32 %high to i64
  %high.ptr = getelementptr inbounds i8, ptr @local_digits, i64 %high.index
  %high.digit = load i8, ptr %high.ptr, align 1
  %low = and i32 %wide, 15
  %low.index = zext nneg i32 %low to i64
  %low.ptr = getelementptr inbounds [16 x i8], ptr @local_digits, i64 0, i64 %low.index
  %low.digit = load i8, ptr %low.ptr, align 1
  %off = shl nuw i64 %i, 1
  %out.high = getelementptr inbounds i8, ptr %dst, i64 %off
  %out.low = getelementptr inbounds i8, ptr %out.high, i64 1
  store i8 %high.digit, ptr %out.high, align 1
  store i8 %low.digit, ptr %out.low, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @affine_wrap(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @affine_wrap(
; CHECK:       vector.body:
; CHECK-NOT:     @wrapping
; CHECK:         [[LOW:%.*]] = and <16 x i8> {{%.*}}, splat (i8 15)
; CHECK:         add <16 x i8> [[LOW]], splat (i8 -8)
; CHECK-NOT:     @wrapping
; CHECK:         store <16 x i8>
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @wrapping, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @affine_split_high(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @affine_split_high(
; CHECK:       vector.body:
; CHECK-NOT:     @two_ranges
; CHECK:         [[HIGH:%.*]] = lshr <16 x i8> {{%.*}}, splat (i8 4)
; CHECK:         [[UPPER:%.*]] = icmp sgt <16 x i8> [[HIGH]], splat (i8 4)
; CHECK:         [[BIAS:%.*]] = select <16 x i1> [[UPPER]], <16 x i8> splat (i8 21), <16 x i8> splat (i8 -6)
; CHECK:         add <16 x i8> [[HIGH]], [[BIAS]]
; CHECK-NOT:     @two_ranges
; CHECK:         store <16 x i8>
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %high = lshr i8 %byte, 4
  %index = zext i8 %high to i64
  %entry.ptr = getelementptr inbounds i8, ptr @two_ranges, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @irregular_table(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @irregular_table(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@irregular
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @irregular, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @undefined_entry(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @undefined_entry(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@undefined
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @undefined, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @interposable_table(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @interposable_table(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@interposable
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @interposable, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @mutable_table(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @mutable_table(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@mutable
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @mutable, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @unbounded_index(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @unbounded_index(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@local_digits
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %entry.ptr = getelementptr inbounds i8, ptr @local_digits, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @short_alphabet(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @short_alphabet(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@short_table
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @short_table, i64 %index
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @offset_index(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @offset_index(
; CHECK-NOT:   freeze <
; CHECK:       getelementptr {{.*}}@local_digits
; CHECK-NOT:   freeze <
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds [1 x i8], ptr @local_digits, i64 %index, i64 1
  %entry.byte = load i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @volatile_lookup(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @volatile_lookup(
; CHECK-NOT:   vector.body:
; CHECK:       load volatile i8
; CHECK:       ret void
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %low = and i8 %byte, 15
  %index = zext i8 %low to i64
  %entry.ptr = getelementptr inbounds i8, ptr @local_digits, i64 %index
  %entry.byte = load volatile i8, ptr %entry.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %entry.byte, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
