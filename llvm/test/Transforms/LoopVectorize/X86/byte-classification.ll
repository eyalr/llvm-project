; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-interleave=1 -enable-epilogue-vectorization=false -verify-each -vplan-verify-each -S %s | FileCheck %s

; Clang can emit a packed aggregate with a zeroinitializer for a sparse byte
; table, indexed with a flat i8 GEP.
@space = internal constant <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\00\00\00\00\00\00\00\00\00\01\01\01\01\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [223 x i8] zeroinitializer }>, align 1
@flags = internal constant <{ [123 x i8], [133 x i8] }> <{ [123 x i8] c"\00\00\00\00\00\00\00\00\00\03\03\03\03\03\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\03\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\10\10\10\10\10\10\10\10\10\10\00\00\00\00\00\00\00\0A\0A\0A\0A\0A\0A\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\00\00\00\00\00\00\0A\0A\0A\0A\0A\0A\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08", [133 x i8] zeroinitializer }>, align 1
@lower = internal constant [256 x i8] c"\00\01\02\03\04\05\06\07\08\09\0A\0B\0C\0D\0E\0F\10\11\12\13\14\15\16\17\18\19\1A\1B\1C\1D\1E\1F !\22#$%&'()*+,-./0123456789:;<=>?@abcdefghijklmnopqrstuvwxyz[\5C]^_`abcdefghijklmnopqrstuvwxyz{|}~\7F\80\81\82\83\84\85\86\87\88\89\8A\8B\8C\8D\8E\8F\90\91\92\93\94\95\96\97\98\99\9A\9B\9C\9D\9E\9F\A0\A1\A2\A3\A4\A5\A6\A7\A8\A9\AA\AB\AC\AD\AE\AF\B0\B1\B2\B3\B4\B5\B6\B7\B8\B9\BA\BB\BC\BD\BE\BF\C0\C1\C2\C3\C4\C5\C6\C7\C8\C9\CA\CB\CC\CD\CE\CF\D0\D1\D2\D3\D4\D5\D6\D7\D8\D9\DA\DB\DC\DD\DE\DF\E0\E1\E2\E3\E4\E5\E6\E7\E8\E9\EA\EB\EC\ED\EE\EF\F0\F1\F2\F3\F4\F5\F6\F7\F8\F9\FA\FB\FC\FD\FE\FF", align 1
@overridable = weak constant <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\00\00\00\00\00\00\00\00\00\01\01\01\01\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [223 x i8] zeroinitializer }>, align 1

@nul_class = internal constant <{ i8, [255 x i8] }> <{ i8 1, [255 x i8] zeroinitializer }>, align 1
@shared_class = dso_local constant <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\00\00\00\00\00\00\00\00\00\01\01\01\01\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [223 x i8] zeroinitializer }>, align 1
declare ptr @get_buffer(i64)
@mutable_class = dso_local global <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\00\00\00\00\00\00\00\00\00\01\01\01\01\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [223 x i8] zeroinitializer }>, align 1
@dynamic_class = dso_local externally_initialized constant <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\00\00\00\00\00\00\00\00\00\01\01\01\01\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [223 x i8] zeroinitializer }>, align 1

define void @classify_whitespace(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @classify_whitespace(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @space
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @space
; CHECK:         store <[[VF]] x i8>
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@space
; CHECK:         load i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @space, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @classify_flag_bit(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @classify_flag_bit(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @flags
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @flags
; CHECK:         store <[[VF]] x i8>
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@flags
; CHECK:         load i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @flags, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %masked = and i8 %lookup, 8
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %masked, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; The range check and XOR must use the same choice for an undef input byte.
define void @ascii_lowercase(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @ascii_lowercase(
; CHECK:       vector.body:
; CHECK:         [[BYTE:%.*]] = load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @lower
; CHECK:         [[FROZEN:%.*]] = freeze <[[VF]] x i8> [[BYTE]]
; CHECK:         [[OFFSET:%.*]] = sub <[[VF]] x i8> [[FROZEN]], splat (i8 65)
; CHECK:         [[UPPER:%.*]] = icmp ult <[[VF]] x i8> [[OFFSET]], splat (i8 26)
; CHECK:         [[TOGGLE:%.*]] = select <[[VF]] x i1> [[UPPER]], <[[VF]] x i8> splat (i8 32), <[[VF]] x i8> zeroinitializer
; CHECK-NOT:     @lower
; CHECK:         [[VALUE:%.*]] = xor <[[VF]] x i8> [[FROZEN]], [[TOGGLE]]
; CHECK:         store <[[VF]] x i8> [[VALUE]], ptr
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@lower
; CHECK:         load i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds [256 x i8], ptr @lower, i64 0, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; Both stores must see the same result for an undef byte even when the
; classifier contains just one comparison.
define void @classify_twice(ptr noalias readonly %src, ptr noalias writeonly %dst,
                            ptr noalias writeonly %dst2, i64 %n) {
; CHECK-LABEL: define void @classify_twice(
; CHECK:       vector.body:
; CHECK:         [[BYTE:%.*]] = load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @nul_class
; CHECK:         [[FROZEN:%.*]] = freeze <[[VF]] x i8> [[BYTE]]
; CHECK:         [[NUL:%.*]] = icmp eq <[[VF]] x i8> [[FROZEN]], zeroinitializer
; CHECK:         [[VALUE:%.*]] = select <[[VF]] x i1> [[NUL]], <[[VF]] x i8> splat (i8 1), <[[VF]] x i8> zeroinitializer
; CHECK:         store <[[VF]] x i8> [[VALUE]], ptr
; CHECK:         store <[[VF]] x i8> [[VALUE]], ptr
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @nul_class, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %dst2.ptr = getelementptr inbounds i8, ptr %dst2, i64 %i
  store i8 %lookup, ptr %dst2.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @interposable_table(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @interposable_table(
; CHECK-NOT:     icmp {{[a-z]+}} <{{[0-9]+}} x i8>
; CHECK:         getelementptr inbounds {{.*}}@overridable
; CHECK:         load i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @overridable, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define void @volatile_lookup(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @volatile_lookup(
; CHECK-NOT:     vector.body:
; CHECK:         load volatile i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @space, i64 %index
  %lookup = load volatile i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
define void @signed_index(ptr noalias readonly %src, ptr noalias writeonly %dst, i64 %n) {
; CHECK-LABEL: define void @signed_index(
; CHECK-NOT:     icmp {{[a-z]+}} <{{[0-9]+}} x i8>
; CHECK:         getelementptr inbounds {{.*}}@space
; CHECK:         load i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %table.ptr = getelementptr inbounds i8, ptr @space, i8 %byte
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

; The destination may alias the source even when the table is immutable.

define ptr @classify_call_buffer(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define ptr @classify_call_buffer(
; CHECK:       vector.memcheck:
; CHECK-NOT:     @shared_class
; CHECK:         br i1 {{.*}}, label %scalar.ph, label %vector.ph
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @shared_class
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @shared_class
; CHECK:         store <[[VF]] x i8>
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@shared_class
; CHECK:         load i8
entry:
  %dst = call ptr @get_buffer(i64 %n)
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @shared_class, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret ptr %dst
}

define ptr @non_inbounds_lookup(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define ptr @non_inbounds_lookup(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr {{.*}}@shared_class
; CHECK:         load i8
entry:
  %dst = call ptr @get_buffer(i64 %n)
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr i8, ptr @shared_class, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret ptr %dst
}

define ptr @mutable_lookup(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define ptr @mutable_lookup(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr {{.*}}@mutable_class
; CHECK:         load i8
entry:
  %dst = call ptr @get_buffer(i64 %n)
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @mutable_class, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret ptr %dst
}

define ptr @externally_initialized_lookup(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define ptr @externally_initialized_lookup(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr {{.*}}@dynamic_class
; CHECK:         load i8
entry:
  %dst = call ptr @get_buffer(i64 %n)
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @dynamic_class, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret ptr %dst
}
