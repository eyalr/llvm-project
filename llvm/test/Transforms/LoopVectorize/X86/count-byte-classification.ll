; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=nehalem -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=SSE
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -epilogue-vectorization-force-VF=8 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=EPILOGUE8
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=POPCNT
; RUN: opt -passes='default<O3>' -mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64-v3 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=O3
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -mattr=-popcnt -S %s | FileCheck %s --check-prefix=NOPOPCNT
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -force-vector-interleave=4 -S %s | FileCheck %s --check-prefix=IC4
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -force-target-max-vector-interleave=4 -S %s | FileCheck %s --check-prefix=IC4
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -force-vector-width=4 -S %s | FileCheck %s --check-prefix=WIDTH4
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -enable-epilogue-vectorization=false -S %s | FileCheck %s --check-prefix=NOEPILOGUE
; RUN: opt -passes=loop-vectorize,instcombine -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -vectorizer-maximize-bandwidth=false -S %s | FileCheck %s --check-prefix=NOBANDWIDTH
; RUN: opt -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' \
; RUN:   -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each \
; RUN:   -verify-dom-info -verify-loop-info -verify-scev-strict -vplan-verify-each \
; RUN:   -S %s | FileCheck %s --check-prefix=TINY
; RUN: opt -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' \
; RUN:   -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-scev-strict \
; RUN:   -enable-epilogue-vectorization=false -S %s | FileCheck %s --check-prefix=NO-LAST16
; RUN: opt -passes='default<O3>' -mtriple=x86_64-unknown-linux-gnu \
; RUN:   -mcpu=x86-64-v3 -verify-each -vplan-verify-each -S %s \
; RUN:   | FileCheck %s --check-prefix=TINY-O3
; RUN: opt -passes='default<O3>' -disable-loop-unrolling -mtriple=x86_64-unknown-linux-gnu \
; RUN:   -mcpu=x86-64-v3 -verify-each -vplan-verify-each -S %s \
; RUN:   | FileCheck %s --check-prefix=TINY-NO-UNROLL

@sane_ctype = dso_local local_unnamed_addr constant <{ [128 x i8], [128 x i8] }> <{ [128 x i8] c"@@@@@@@@@AA@@A@@@@@@@@@@@@@@@@@@\01   \10   \10\10\08\10  \10 \02\02\02\02\02\02\02\02\02\02     \08 \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\08\08\80\10  \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\10\10\80 @", [128 x i8] zeroinitializer }>, align 16
@crosses_bit = internal constant <{ [24 x i8], [14 x i8], [18 x i8], [14 x i8], [186 x i8] }> <{ [24 x i8] zeroinitializer, [14 x i8] c"\02\02\02\02\02\02\02\02\02\02\02\02\02\02", [18 x i8] zeroinitializer, [14 x i8] c"\04\04\04\04\04\04\04\04\04\04\04\04\04\04", [186 x i8] zeroinitializer }>, align 1
@many_ranges = internal constant <{ [8 x i8], [248 x i8] }> <{ [8 x i8] c"\00\02\00\04\00\02\00\04", [248 x i8] zeroinitializer }>, align 1
@interior_digit_row = internal constant <{ [49 x i8], [9 x i8], [7 x i8], [26 x i8], [6 x i8], [26 x i8], [133 x i8] }> <{ [49 x i8] zeroinitializer, [9 x i8] c"\02\02\02\02\02\02\02\02\02", [7 x i8] zeroinitializer, [26 x i8] c"\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04", [6 x i8] zeroinitializer, [26 x i8] c"\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04", [133 x i8] zeroinitializer }>, align 1

; Both vector loops reuse one bias table and retain a 64-bit scalar total.
; One population count covers all sixteen bytes in the main iteration.
define i64 @count_alnum(ptr readonly %src, i64 %n) {
; Without noundef the trip count argument may be poison.
; TINY-LABEL: define i64 @count_alnum(
; TINY-NOT:     scalar.tiny
; TINY:         ret i64
; CHECK-LABEL: define i64 @count_alnum(
; CHECK:         icmp ult i64 %n, 4
; CHECK:         icmp ult i64 %n, 16
; CHECK:       vector.body:
; CHECK:         [[TOTAL:%vec.phi[^ ]*]] = phi i64
; CHECK-NOT:     @sane_ctype
; CHECK:         [[MAIN_BYTES:%.*]] = load <16 x i8>
; CHECK-NEXT:    [[MAIN_FROZEN:%.*]] = freeze <16 x i8> [[MAIN_BYTES]]
; CHECK-NEXT:    [[MAIN_HIGH:%.*]] = lshr <16 x i8> [[MAIN_FROZEN]], splat (i8 4)
; CHECK-NEXT:    [[MAIN_BIAS:%.*]] = call <16 x i8> @llvm.vector.shuffle.v16i8.v16i8(<16 x i8> [[TABLE:<i8 0, [^>]+>]], <16 x i8> [[MAIN_HIGH]])
; CHECK-NEXT:    [[MAIN_ADDED:%.*]] = add <16 x i8> [[MAIN_FROZEN]], [[MAIN_BIAS]]
; CHECK-NEXT:    [[MAIN_SIGN:%.*]] = icmp slt <16 x i8> [[MAIN_ADDED]], zeroinitializer
; CHECK-NEXT:    [[MAIN_MASK:%.*]] = bitcast <16 x i1> [[MAIN_SIGN]] to i16
; CHECK-NEXT:    [[MAIN_COUNT:%.*]] = call i16 @llvm.ctpop.i16(i16 [[MAIN_MASK]])
; CHECK-NEXT:    [[MAIN_COUNT64:%.*]] = zext i16 [[MAIN_COUNT]] to i64
; CHECK-NEXT:    add i64 [[TOTAL]], [[MAIN_COUNT64]]
; CHECK-NOT:     load <16 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:       middle.block:
; CHECK:       vec.epilog.vector.body:
; CHECK:         phi i64 [ %bc.merge.rdx,
; CHECK-NOT:     @sane_ctype
; CHECK:         [[BYTES:%.*]] = load <4 x i8>
; CHECK-NEXT:    [[FROZEN:%.*]] = freeze <4 x i8> [[BYTES]]
; CHECK-NEXT:    [[PAD:%.*]] = shufflevector <4 x i8> [[FROZEN]], <4 x i8> zeroinitializer,
; CHECK-NEXT:    [[HIGH:%.*]] = lshr <16 x i8> [[PAD]], splat (i8 4)
; CHECK-NEXT:    [[BIAS:%.*]] = call <16 x i8> @llvm.vector.shuffle.v16i8.v16i8(<16 x i8> [[TABLE]], <16 x i8> [[HIGH]])
; CHECK-NEXT:    [[ADDED:%.*]] = add <16 x i8> [[PAD]], [[BIAS]]
; CHECK-NEXT:    [[SIGN:%.*]] = icmp slt <16 x i8> [[ADDED]], zeroinitializer
; CHECK-NEXT:    [[MASK:%.*]] = bitcast <16 x i1> [[SIGN]] to i16
; CHECK-NEXT:    call i16 @llvm.ctpop.i16(i16 [[MASK]])
; CHECK-NOT:     @sane_ctype
; CHECK:       loop:
; CHECK:         getelementptr inbounds {{.*}}@sane_ctype
; WIDTH4-LABEL: define i64 @count_alnum(
; WIDTH4:       vector.body:
; WIDTH4:         phi <4 x i64>
; WIDTH4-NOT:     {{<(8|16) x}}
; WIDTH4:       ret i64
; SSE-LABEL: define i64 @count_alnum(
; SSE-NOT:     {{<(8|16) x}}
; SSE:         ret i64
; EPILOGUE8-LABEL: define i64 @count_alnum(
; EPILOGUE8:       vec.epilog.vector.body:
; EPILOGUE8:         load <8 x i8>
; EPILOGUE8:         @llvm.vector.reduce.add.v8i64
; POPCNT-LABEL: define i64 @count_alnum(
; POPCNT:       vector.body:
; POPCNT:         @llvm.ctpop.i16
; POPCNT:       vec.epilog.vector.body:
; POPCNT:         @llvm.vector.shuffle.v16i8.v16i8
; POPCNT:         @llvm.ctpop.i16
; O3-LABEL: define i64 @count_alnum(
; O3:         icmp ult i64 %n, 4
; O3:         icmp ult i64 %n, 16
; O3:         load <16 x i8>
; O3:         @llvm.vector.shuffle.v16i8.v16i8
; O3:         @llvm.ctpop.i16
; O3:         load <4 x i8>
; O3:         @llvm.vector.shuffle.v16i8.v16i8
; O3:         @llvm.ctpop.i16
; O3:         getelementptr inbounds {{.*}}@sane_ctype
; O3:         ret i64
; NOPOPCNT-LABEL: define i64 @count_alnum(
; NOPOPCNT:       vector.body:
; NOPOPCNT-NOT:     <16 x
; NOPOPCNT:         load <8 x i8>
; NOPOPCNT:         icmp ult <8 x i8>
; NOPOPCNT-NOT:     @llvm.ctpop
; NOPOPCNT:         @llvm.vector.reduce.add.v8i64
; NOPOPCNT:       vec.epilog.vector.body:
; NOPOPCNT:         phi <4 x i64>
; NOPOPCNT:         getelementptr inbounds {{.*}}@sane_ctype
; NOPOPCNT-NOT:     @llvm.ctpop
; NOPOPCNT:         @llvm.vector.reduce.add.v4i64
; IC4-LABEL: define i64 @count_alnum(
; IC4:         icmp ult i64 %n, 32
; IC4:       vector.body:
; IC4-COUNT-4: load <8 x i8>
; IC4-COUNT-4: @llvm.ctpop.i8
; IC4:       middle.block:
; NOEPILOGUE-LABEL: define i64 @count_alnum(
; NOEPILOGUE:       vector.body:
; NOEPILOGUE:         @llvm.ctpop.i16
; NOEPILOGUE-NOT:     vec.epilog.vector.body
; NOEPILOGUE:       ret i64
; NOBANDWIDTH-LABEL: define i64 @count_alnum(
; NOBANDWIDTH-NOT:     {{<(8|16) x}}
; NOBANDWIDTH-NOT:     @llvm.ctpop
; NOBANDWIDTH:         ret i64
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
; CHECK-NOT:     {{<(8|16) x}}
; CHECK:         getelementptr inbounds {{.*}}@many_ranges
; CHECK-NOT:     {{<(8|16) x}}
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
; CHECK-NOT:     {{<(8|16) x}}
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

; The starts differ by 32, but the intervals cross a bit boundary. Clearing
; bit 5 would introduce false matches, so keep the two comparisons.
define i64 @count_crosses_bit(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_crosses_bit(
; CHECK:       vector.body:
; CHECK:         load <16 x i8>
; CHECK:         @llvm.vector.shuffle.v16i8.v16i8
; CHECK:         @llvm.ctpop.i16
; CHECK:       vec.epilog.vector.body:
; CHECK:         load <4 x i8>
; CHECK-NOT:     @llvm.vector.shuffle
; CHECK:         @llvm.vector.reduce.add.v4i64
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @crosses_bit, i64 %index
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

; The digit row for ASCII '1'–'9' is neither a prefix nor a suffix.
define i64 @count_interior_digit_row(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_interior_digit_row(
; CHECK:       vector.body:
; CHECK:         load <16 x i8>
; CHECK-NOT:     @llvm.vector.shuffle
; CHECK:         @llvm.vector.reduce.add.v16i64
; CHECK:       vec.epilog.vector.body:
; CHECK:         load <4 x i8>
; CHECK-NOT:     @llvm.vector.shuffle
; CHECK:         @llvm.vector.reduce.add.v4i64
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @interior_digit_row, i64 %index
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

; An inverted predicate accepts zero, so a zero-padded byte count is invalid.
; The caller-supplied start remains in the 64-bit total.
define i64 @count_seeded_negated(ptr readonly %src, i64 %n, i64 %seed) {
; CHECK-LABEL: define i64 @count_seeded_negated(
; CHECK:       vector.body:
; CHECK:         phi i64 [ %seed, %vector.ph ]
; CHECK:         @llvm.vector.shuffle.v16i8.v16i8(<16 x i8> <i8 -16,
; CHECK:         @llvm.ctpop.i16
; CHECK:       vec.epilog.vector.body:
; CHECK-NOT:     @llvm.vector.shuffle
; CHECK:         @llvm.vector.reduce.add.v4i64
; POPCNT-LABEL: define i64 @count_seeded_negated(
; POPCNT:       vector.body:
; POPCNT:         @llvm.ctpop.i16
; POPCNT:       vec.epilog.vector.body:
; POPCNT:         @llvm.ctpop.i4
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ %seed, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %index
  %flags = load i8, ptr %table.ptr, align 1
  %masked = and i8 %flags, 6
  %class = icmp eq i8 %masked, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %seed, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

; A count without the recognized table keeps its existing vector accumulator.
define i64 @count_without_lookup(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_without_lookup(
; CHECK:       vector.body:
; CHECK:         phi <4 x i64>
; CHECK-NOT:     {{<(8|16) x i8>}}
; CHECK:         @llvm.vector.reduce.add.v4i64
; CHECK:         ret i64
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %count = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %class = icmp ne i8 %byte, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

define i64 @count_disabled(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_disabled(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds {{.*}}@sane_ctype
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
  br i1 %done, label %exit, label %loop, !llvm.loop !0

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

; Each tiny step reads only the corresponding reached byte. The clones drop
; alias scopes and the original scalar cleanup retains them.
define i64 @count_tiny_alnum(ptr readonly %src, i64 noundef %n) {
; TINY-LABEL: define i64 @count_tiny_alnum(
; TINY:         [[SMALL:%.*]] = icmp ult i64 %n, 4
; TINY-NEXT:    br i1 [[SMALL]], label %scalar.tiny, label %iter.check
; TINY:       scalar.tiny:
; TINY-NEXT:    br i1 %empty, label %exit, label %[[FIRST:scalar.tiny.step]]
; TINY:       [[FIRST]]:
; TINY:         getelementptr inbounds {{.*}}ptr %src, i64 0
; TINY:         load i8, ptr %{{[^,]+}}, align 1{{$}}
; TINY:         load i8, ptr %{{[^,]+}}, align 1{{$}}
; TINY:         [[ONE:%.*]] = icmp eq i64 %n, 1
; TINY-NEXT:    br i1 [[ONE]], label %[[DONE:[^,]+]], label %[[SECOND:scalar.tiny.step[0-9]+]]
; TINY:       [[SECOND]]:
; TINY:         getelementptr inbounds {{.*}}ptr %src, i64 1
; TINY:         load i8, ptr %{{[^,]+}}, align 1{{$}}
; TINY:         load i8, ptr %{{[^,]+}}, align 1{{$}}
; TINY:         [[TWO:%.*]] = icmp eq i64 %n, 2
; TINY-NEXT:    br i1 [[TWO]], label %[[DONE]], label %[[THIRD:scalar.tiny.step[0-9]+]]
; TINY:       [[THIRD]]:
; TINY:         getelementptr inbounds {{.*}}ptr %src, i64 2
; TINY:         load i8, ptr %{{[^,]+}}, align 1{{$}}
; TINY:         load i8, ptr %{{[^,]+}}, align 1{{$}}
; TINY:         br label %[[DONE]]
; TINY:       vector.main.loop.iter.check:
; TINY:         [[MAIN_BYPASS:%.*]] = icmp ult i64 %n, 16
; TINY-NEXT:    br i1 [[MAIN_BYPASS]], label %vec.epilog.ph, label %vector.ph
; TINY:       vector.ph:
; TINY:         [[REM:%.*]] = and i64 %n, 15
; TINY-NEXT:    [[MAIN_END:%.*]] = sub i64 %n, [[REM]]
; TINY:       vector.body:
; TINY:         load <16 x i8>
; TINY:         [[MAIN_COUNT:%.*]] = add i64 %{{[^,]+}}, %{{[^,]+}}
; TINY:       middle.block:
; TINY-NEXT:    [[EXACT:%.*]] = icmp eq i64 %n, [[MAIN_END]]
; TINY-NEXT:    br i1 [[EXACT]], label %[[DONE]], label %vec.epilog.iter.check
; TINY:       vec.epilog.iter.check:
; TINY:         [[LAST:%.*]] = sub i64 %n, 16
; TINY-NEXT:    [[LAST_PTR:%.*]] = getelementptr i8, ptr %src, i64 [[LAST]]
; TINY-NEXT:    load <16 x i8>, ptr [[LAST_PTR]], align 1
; TINY:         [[REM32:%.*]] = trunc i64 [[REM]] to i32
; TINY-NEXT:    [[SHIFT:%.*]] = sub i32 16, [[REM32]]
; TINY-NEXT:    [[SELECTED:%.*]] = lshr i32 %{{[^,]+}}, [[SHIFT]]
; TINY-NEXT:    [[LAST_COUNT:%.*]] = call i32 @llvm.ctpop.i32(i32 [[SELECTED]])
; TINY-NEXT:    [[LAST_COUNT64:%.*]] = zext i32 [[LAST_COUNT]] to i64
; TINY-NEXT:    add i64 [[MAIN_COUNT]], [[LAST_COUNT64]]
; TINY-NEXT:    br label %[[DONE]]
; TINY:       vec.epilog.ph:
; TINY:         [[WIDE_BIT:%.*]] = and i64 %n, 8
; TINY:         [[SMALL_TAIL:%.*]] = icmp eq i64 [[WIDE_BIT]], 0
; TINY-NEXT:    br i1 [[SMALL_TAIL]], label %vec.tail.load4, label %vec.tail.load8
; TINY:       vec.tail.load4:
; TINY-COUNT-2: load <4 x i8>
; TINY:         br label %vec.tail.finish
; TINY:       vec.tail.load8:
; TINY-COUNT-2: load <8 x i8>
; TINY:         br label %vec.tail.finish
; TINY:       vec.tail.finish:
; TINY:         call <16 x i8> @llvm.vector.shuffle
; TINY:         and i32 {{%.*}}, 15
; TINY:         shl i32 1
; TINY:         call i32 @llvm.ctpop.i32
; TINY-NOT:   vec.epilog.vector.body:
; TINY-NOT:   vec.epilog.scalar.ph:
; TINY:       [[DONE]]:
; NO-LAST16-LABEL: define i64 @count_tiny_alnum(
; NO-LAST16:       vector.body:
; NO-LAST16:         load <16 x i8>
; NO-LAST16-NOT:     load <16 x i8>
; NO-LAST16-NOT:   vec.epilog.iter.check:
; NO-LAST16-NOT:   vec.tail.load4:
; NO-LAST16:       }
; TINY-O3-LABEL: define i64 @count_tiny_alnum(
; TINY-O3:       icmp ult i64 %n, 4
; TINY-O3:       icmp eq i64 %n, 1
; TINY-O3:       icmp eq i64 %n, 2
; TINY-O3:       @llvm.ctpop.i16
; TINY-O3:       vec.epilog.iter.check:
; TINY-O3:         load <16 x i8>
; TINY-O3:         lshr i32
; TINY-O3:         @llvm.ctpop.i32
; TINY-O3:       vec.tail.finish:
; TINY-O3:         @llvm.ctpop.i32
; TINY-O3-NOT:   !llvm.loop
; TINY-O3:       }
; TINY-NO-UNROLL-LABEL: define i64 @count_tiny_alnum(
; TINY-NO-UNROLL:       scalar.tiny:
; TINY-NO-UNROLL:       @llvm.ctpop.i16
; TINY-NO-UNROLL:       vec.epilog.iter.check:
; TINY-NO-UNROLL:         load <16 x i8>
; TINY-NO-UNROLL:         @llvm.ctpop.i32
; TINY-NO-UNROLL-NOT:   vec.epilog.scalar.ph:
; TINY-NO-UNROLL-NOT:   !llvm.loop
; TINY-NO-UNROLL:       }
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %loop ]
  %count = phi i64 [ 0, %preheader ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1, !alias.scope !904, !noalias !905
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %index
  %flags = load i8, ptr %table.ptr, align 1, !alias.scope !905, !noalias !904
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

; The zero guard's profile does not describe the new dispatch.
define i64 @count_tiny_profiled(ptr readonly %src, i64 noundef %n) {
; TINY-LABEL: define i64 @count_tiny_profiled(
; TINY-NOT:     scalar.tiny
; TINY-NOT:     tail.length
; TINY-NOT:   vec.tail.load4:
; TINY:       vec.epilog.vector.body:
; TINY-NOT:   vec.tail.load4:
; TINY:         ret i64
; TINY:       }
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %preheader, !prof !900

preheader:
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %loop ]
  %count = phi i64 [ 0, %preheader ], [ %count.next, %loop ]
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

; The new dispatch cannot bypass the computation in the preheader.
define i64 @count_tiny_nonempty_preheader(ptr readonly %src, i64 noundef %n) {
; TINY-LABEL: define i64 @count_tiny_nonempty_preheader(
; TINY-NOT:     scalar.tiny
; TINY-NOT:   vec.tail.load4:
; TINY:       vec.epilog.vector.body:
; TINY-NOT:   vec.tail.load4:
; TINY:         ret i64
; TINY:       }
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %adjusted = getelementptr i8, ptr %src, i64 1
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %loop ]
  %count = phi i64 [ 0, %preheader ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %adjusted, i64 %i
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

; Keep the explicit unroll directive on the scalar remainder.
define i64 @count_tiny_unroll_disabled(ptr readonly %src, i64 noundef %n) {
; TINY-LABEL: define i64 @count_tiny_unroll_disabled(
; TINY-NOT:   tail.length
; TINY:       loop:
; TINY-NOT:   tail.step
; TINY:         br i1 %done, label %{{[^,]+}}, label %loop, !llvm.loop ![[DISABLED:[0-9]+]]
; TINY:       }
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %loop ]
  %count = phi i64 [ 0, %preheader ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1, !alias.scope !904, !noalias !905
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %index
  %flags = load i8, ptr %table.ptr, align 1, !alias.scope !905, !noalias !904
  %masked = and i8 %flags, 6
  %class = icmp ne i8 %masked, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop, !llvm.loop !906

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

; Do not replace a runtime-unroll disable present on the original loop.
define i64 @count_tiny_runtime_unroll_disabled(ptr readonly %src, i64 noundef %n) {
; TINY-LABEL: define i64 @count_tiny_runtime_unroll_disabled(
; TINY:       scalar.tiny:
; TINY-NOT:   tail.length
; TINY-NOT:   vec.tail.load4:
; TINY:       vec.epilog.vector.body:
; TINY-NOT:   vec.tail.load4:
; TINY:       loop:
; TINY-NOT:   tail.step
; TINY:         br i1 %done, label %{{[^,]+}}, label %loop, !llvm.loop ![[RUNTIME_DISABLED:[0-9]+]]
; TINY:       }
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %loop ]
  %count = phi i64 [ 0, %preheader ], [ %count.next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1, !alias.scope !904, !noalias !905
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @sane_ctype, i64 %index
  %flags = load i8, ptr %table.ptr, align 1, !alias.scope !905, !noalias !904
  %masked = and i8 %flags, 6
  %class = icmp ne i8 %masked, 0
  %increment = zext i1 %class to i64
  %count.next = add i64 %count, %increment
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop, !llvm.loop !908

exit:
  %result = phi i64 [ 0, %entry ], [ %count.next, %loop ]
  ret i64 %result
}

!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.vectorize.disable"}

!900 = !{!"branch_weights", i32 1, i32 100}
!901 = distinct !{!901, !"tiny count test"}
!902 = distinct !{!902, !901, !"input"}
!903 = distinct !{!903, !901, !"classification table"}
!904 = !{!902}
!905 = !{!903}

!906 = distinct !{!906, !907}
!907 = !{!"llvm.loop.unroll.disable"}
!908 = distinct !{!908, !909}
!909 = !{!"llvm.loop.unroll.runtime.disable"}

; TINY-DAG: ![[DISABLED]] = distinct !{![[DISABLED]], ![[DISABLE:[0-9]+]]{{.*}}}
; TINY-DAG: ![[DISABLE]] = !{!"llvm.loop.unroll.disable"}
; TINY-DAG: ![[RUNTIME_DISABLED]] = distinct !{![[RUNTIME_DISABLED]], ![[RUNTIME_DISABLE:[0-9]+]]{{.*}}}
; TINY-DAG: ![[RUNTIME_DISABLE]] = !{!"llvm.loop.unroll.runtime.disable"}
