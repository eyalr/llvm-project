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

@sane_ctype = dso_local local_unnamed_addr constant <{ [128 x i8], [128 x i8] }> <{ [128 x i8] c"@@@@@@@@@AA@@A@@@@@@@@@@@@@@@@@@\01   \10   \10\10\08\10  \10 \02\02\02\02\02\02\02\02\02\02     \08 \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\08\08\80\10  \04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\10\10\80 @", [128 x i8] zeroinitializer }>, align 16
@crosses_bit = internal constant <{ [24 x i8], [14 x i8], [18 x i8], [14 x i8], [186 x i8] }> <{ [24 x i8] zeroinitializer, [14 x i8] c"\02\02\02\02\02\02\02\02\02\02\02\02\02\02", [18 x i8] zeroinitializer, [14 x i8] c"\04\04\04\04\04\04\04\04\04\04\04\04\04\04", [186 x i8] zeroinitializer }>, align 1
@many_ranges = internal constant <{ [8 x i8], [248 x i8] }> <{ [8 x i8] c"\00\02\00\04\00\02\00\04", [248 x i8] zeroinitializer }>, align 1

; One population count covers all sixteen bytes in the main iteration.
; Both vector loops retain a 64-bit scalar total.
define i64 @count_alnum(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @count_alnum(
; CHECK:         icmp ult i64 %n, 4
; CHECK:         icmp ult i64 %n, 16
; CHECK:       vector.body:
; CHECK:         %vec.phi = phi i64
; CHECK-NOT:     @sane_ctype
; CHECK:         load <16 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:         icmp slt <16 x i8> {{.*}}, splat (i8 -118)
; CHECK:         and <16 x i8> {{.*}}, splat (i8 -33)
; CHECK:         icmp slt <16 x i8> {{.*}}, splat (i8 -102)
; CHECK:         @llvm.vector.reduce.add.v16i64
; CHECK-NOT:     load <16 x i8>
; CHECK-NOT:     @sane_ctype
; CHECK:       middle.block:
; CHECK:       vec.epilog.vector.body:
; CHECK:         phi i64 [ %bc.merge.rdx,
; CHECK-NOT:     @sane_ctype
; CHECK:         load <4 x i8>
; CHECK:         icmp slt <4 x i8> {{.*}}, splat (i8 -118)
; CHECK:         and <4 x i8> {{.*}}, splat (i8 -33)
; CHECK:         icmp slt <4 x i8> {{.*}}, splat (i8 -102)
; CHECK:         @llvm.vector.reduce.add.v4i64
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
; POPCNT:         @llvm.ctpop.i4
; O3-LABEL: define i64 @count_alnum(
; O3:         icmp ult i64 %n, 4
; O3:         icmp ult i64 %n, 16
; O3:         load <16 x i8>
; O3:         icmp slt <16 x i8> {{.*}}, splat (i8 -118)
; O3:         and <16 x i8> {{.*}}, splat (i8 -33)
; O3:         icmp slt <16 x i8> {{.*}}, splat (i8 -102)
; O3:         @llvm.ctpop.i16
; O3:         load <4 x i8>
; O3:         @llvm.ctpop.i4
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
; CHECK-NOT:     and <16 x i8>
; CHECK:         icmp slt <16 x i8> {{.*}}, splat (i8 -114)
; CHECK-NOT:     and <16 x i8>
; CHECK:         icmp slt <16 x i8> {{.*}}, splat (i8 -114)
; CHECK-NOT:     and <16 x i8>
; CHECK:       middle.block:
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

; An inverted predicate contributes the complement and the caller-supplied
; start is preserved in the 64-bit total.
define i64 @count_seeded_negated(ptr readonly %src, i64 %n, i64 %seed) {
; CHECK-LABEL: define i64 @count_seeded_negated(
; CHECK:       vector.body:
; CHECK:         phi i64 [ %seed, %vector.ph ]
; CHECK:         xor <16 x i1>
; CHECK:         @llvm.vector.reduce.add.v16i64
; CHECK:       vec.epilog.vector.body:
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

!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.vectorize.disable"}
