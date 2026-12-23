; RUN: opt -passes='loop-vectorize,instcombine,simplifycfg,instcombine' -mcpu=znver4 -S %s | FileCheck %s --check-prefix=WHOLE
; RUN: opt -passes=loop-vectorize,instcombine -enable-epilogue-vectorization=false -mcpu=haswell -S %s | FileCheck %s --check-prefix=NOEPI
; RUN: opt -passes='loop-vectorize,instcombine' -mcpu=haswell -S %s | FileCheck %s --check-prefix=AVX2
; RUN: opt -passes='loop-vectorize,instcombine' -mcpu=haswell -mattr=-popcnt -S %s | FileCheck %s --check-prefix=SOFT
; RUN: opt -passes='loop-vectorize,instcombine' -mcpu=znver4 -S %s | FileCheck %s --check-prefix=ZEN

; AVX2-LABEL: define i64 @count(
; AVX2-COUNT-2: load <32 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i32(
; AVX2: ret i64
; SOFT-LABEL: define i64 @count(
; SOFT-NOT: @llvm.ctpop
; SOFT: call i64 @llvm.vector.reduce.add
; SOFT-NOT: @llvm.ctpop
; SOFT: ret i64
; ZEN-LABEL: define i64 @count(
; ZEN: load <64 x i8>
; ZEN-NOT: load <64 x i8>
; ZEN: call {{.*}}@llvm.ctpop.i64(
; ZEN-NOT: load <64 x i8>
; ZEN: ret i64

target triple = "x86_64-unknown-linux-gnu"

define i64 @count(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %s = phi i64 [ 0, %entry ], [ %add, %loop ]
  %ptr = getelementptr i8, ptr %p, i64 %i
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, 10
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, 4096
  br i1 %done, label %exit, label %loop, !llvm.loop !2
exit:
  %sum = phi i64 [ %add, %loop ]
  ret i64 %sum
}

; AVX2-LABEL: define i64 @short_profile(
; AVX2: load <4 x i8>
; AVX2-NOT: @llvm.ctpop
; AVX2: ret i64
define i64 @short_profile(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %s = phi i64 [ 0, %entry ], [ %add, %loop ]
  %ptr = getelementptr i8, ptr %p, i64 %i
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, 10
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop, !llvm.loop !0
exit:
  %sum = phi i64 [ %add, %loop ]
  ret i64 %sum
}

; AVX2-LABEL: define i64 @unknown(
; AVX2: icmp ult i64 %n, 4
; AVX2: load <32 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i32(
; AVX2: load <4 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i4(
; AVX2: ret i64
; SOFT-LABEL: define i64 @unknown(
; SOFT-NOT: @llvm.ctpop
; SOFT: ret i64
; ZEN-LABEL: define i64 @unknown(
; ZEN: load <64 x i8>
; ZEN: call {{.*}}@llvm.ctpop.i64(
; ZEN: load <8 x i8>
; ZEN: ret i64
define i64 @unknown(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %s = phi i64 [ 0, %entry ], [ %add, %loop ]
  %ptr = getelementptr i8, ptr %p, i64 %i
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, 10
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop
exit:
  %sum = phi i64 [ %add, %loop ]
  ret i64 %sum
}

; AVX2-LABEL: define i64 @medium(
; AVX2: load <32 x i8>
; AVX2-NOT: load <32 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i32(
; AVX2: ret i64
define i64 @medium(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %s = phi i64 [ 0, %entry ], [ %add, %loop ]
  %ptr = getelementptr i8, ptr %p, i64 %i
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, 10
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, 64
  br i1 %done, label %exit, label %loop, !llvm.loop !4
exit:
  %sum = phi i64 [ %add, %loop ]
  ret i64 %sum
}

; ZEN-LABEL: define i64 @partial(
; ZEN-NOT: @llvm.ctpop
; ZEN: ret i64
define i64 @partial(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %s = phi i64 [ 0, %entry ], [ %add, %loop ]
  %ptr = getelementptr i8, ptr %p, i64 %i
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, 10
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, 95
  br i1 %done, label %exit, label %loop
exit:
  %sum = phi i64 [ %add, %loop ]
  ret i64 %sum
}

; AVX2-LABEL: define i32 @count32(
; AVX2: load <32 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i32(
; AVX2: ret i32
define i32 @count32(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %s = phi i32 [ 0, %entry ], [ %add, %loop ]
  %ptr = getelementptr i8, ptr %p, i64 %i
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp ugt i8 %v, 10
  %inc = zext i1 %cmp to i32
  %add = add i32 %s, %inc
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, 4096
  br i1 %done, label %exit, label %loop, !llvm.loop !2
exit:
  %sum = phi i32 [ %add, %loop ]
  ret i32 %sum
}

!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.estimated_trip_count", i32 29}

!2 = distinct !{!2, !3}
!3 = !{!"llvm.loop.estimated_trip_count", i32 4096}
!4 = distinct !{!4, !5}
!5 = !{!"llvm.loop.estimated_trip_count", i32 64}

; A pointer induction with a runtime needle, as in std::count.
; ZEN-LABEL: define i64 @pointer_count(
; ZEN: icmp ult i64 %n, 64
; ZEN: icmp ugt i64 %n, 2047
; ZEN: icmp ne i64
; ZEN: count.prefix:
; ZEN: @llvm.ctpop.i32(
; ZEN: %prefix.len = phi i64
; ZEN: @llvm.umin.i64({{.*}}, i64 127)
; ZEN: count.bytes:
; ZEN-COUNT-2: load <32 x i8>
; ZEN: count.flush:
; ZEN: add <32 x i8>
; ZEN: @llvm.vector.reduce.add.v32i64
; ZEN: [[TAIL:%.*]] = call <64 x i8> @llvm.masked.load.v64i8.p0({{.*}}, <64 x i1> [[MASK:%[^,]+]],
; ZEN: [[MATCH:%.*]] = icmp eq <64 x i8> [[TAIL]],
; ZEN: select <64 x i1> [[MASK]], <64 x i1> [[MATCH]], <64 x i1> zeroinitializer
; ZEN: @llvm.ctpop.i64(
; ZEN-NOT: load i8,
; ZEN-NOT: @llvm.masked.load
; ZEN: ret i64
; AVX2-LABEL: define i64 @pointer_count(
; AVX2: load <32 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i32(
; AVX2: load <4 x i8>
; AVX2: call {{.*}}@llvm.ctpop.i4(
; AVX2: ret i64
; NOEPI-LABEL: define i64 @pointer_count(
; NOEPI-NOT: @llvm.ctpop
; NOEPI: ret i64
define i64 @pointer_count(ptr %p, i64 %n, i8 %needle) {
entry:
  %end = getelementptr inbounds i8, ptr %p, i64 %n
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %ph
ph:
  br label %loop
loop:
  %ptr = phi ptr [ %p, %ph ], [ %next, %loop ]
  %s = phi i64 [ 0, %ph ], [ %add, %loop ]
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, %needle
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = getelementptr inbounds i8, ptr %ptr, i64 1
  %done = icmp eq ptr %next, %end
  br i1 %done, label %out, label %loop
out:
  %sum = phi i64 [ %add, %loop ]
  br label %exit
exit:
  %r = phi i64 [ %sum, %out ], [ 0, %entry ]
  ret i64 %r
}

; If the trip count is a multiple of 64, the vectorizer can delete the
; scalar loop during execution of the main plan.
; WHOLE-LABEL: define i64 @whole_vectors(
; WHOLE: @llvm.ctpop.i64(
; WHOLE-NOT: @llvm.masked.load
; WHOLE: ret i64
define i64 @whole_vectors(ptr %p, i64 %len, i8 %needle) {
entry:
  %n = and i64 %len, -64
  %end = getelementptr inbounds i8, ptr %p, i64 %n
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %ph
ph:
  br label %loop
loop:
  %ptr = phi ptr [ %p, %ph ], [ %next, %loop ]
  %s = phi i64 [ 0, %ph ], [ %add, %loop ]
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, %needle
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = getelementptr inbounds i8, ptr %ptr, i64 1
  %done = icmp eq ptr %next, %end
  br i1 %done, label %out, label %loop
out:
  %sum = phi i64 [ %add, %loop ]
  br label %exit
exit:
  %r = phi i64 [ %sum, %out ], [ 0, %entry ]
  ret i64 %r
}

; The outer loop supplies a fresh count per chunk. The original trip count
; may no longer be available as a VPValue after plan simplification.
declare i64 @read_chunk(ptr)
; ZEN-LABEL: define i64 @count_chunks(
; ZEN: byte.count.tail:
; ZEN: [[LEN:%[^ ]+]] = sub i64
; ZEN: and i64 [[LEN]], 255
; ZEN: bitcast i64 {{.*}} to <64 x i1>
; ZEN: @llvm.masked.load.v64i8
; ZEN: @llvm.ctpop.i64
; ZEN: ret i64
define i64 @count_chunks(ptr %p) {
entry:
  %first = call i64 @read_chunk(ptr %p)
  %empty = icmp eq i64 %first, 0
  br i1 %empty, label %done, label %outer
outer:
  %n = phi i64 [ %first, %entry ], [ %more, %latch ]
  %total = phi i64 [ 0, %entry ], [ %new, %latch ]
  %end = getelementptr inbounds i8, ptr %p, i64 %n
  br label %loop
loop:
  %s = phi i64 [ 0, %outer ], [ %add, %loop ]
  %ptr = phi ptr [ %p, %outer ], [ %next, %loop ]
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, 10
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = getelementptr inbounds i8, ptr %ptr, i64 1
  %last = icmp eq ptr %next, %end
  br i1 %last, label %latch, label %loop
latch:
  %sum = phi i64 [ %add, %loop ]
  %new = add i64 %sum, %total
  %more = call i64 @read_chunk(ptr %p)
  %stop = icmp eq i64 %more, 0
  br i1 %stop, label %done, label %outer
done:
  %r = phi i64 [ 0, %entry ], [ %new, %latch ]
  ret i64 %r
}

; A proven aligned pointer needs no run-time test or prefix load.
; ZEN-LABEL: define i64 @aligned_count(
; ZEN-NOT: count.prefix
; ZEN-NOT: @llvm.ctpop.i32
; ZEN: count.bytes:
; ZEN: ret i64
define i64 @aligned_count(ptr align 32 %p, i64 %n, i8 %needle) {
entry:
  %end = getelementptr inbounds i8, ptr %p, i64 %n
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %ph
ph:
  br label %loop
loop:
  %ptr = phi ptr [ %p, %ph ], [ %next, %loop ]
  %s = phi i64 [ 0, %ph ], [ %add, %loop ]
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, %needle
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = getelementptr inbounds i8, ptr %ptr, i64 1
  %done = icmp eq ptr %next, %end
  br i1 %done, label %out, label %loop
out:
  %sum = phi i64 [ %add, %loop ]
  br label %exit
exit:
  %r = phi i64 [ %sum, %out ], [ 0, %entry ]
  ret i64 %r
}

; A runtime length below the crossover still uses byte counters.
; ZEN-LABEL: define i64 @medium_count(
; ZEN-NOT: count.prefix
; ZEN-NOT: @llvm.ctpop.i32
; ZEN: count.bytes:
; ZEN: ret i64
define i64 @medium_count(ptr %p, i64 %len, i8 %needle) {
entry:
  %n = and i64 %len, 2047
  %end = getelementptr inbounds i8, ptr %p, i64 %n
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %ph
ph:
  br label %loop
loop:
  %ptr = phi ptr [ %p, %ph ], [ %next, %loop ]
  %s = phi i64 [ 0, %ph ], [ %add, %loop ]
  %v = load i8, ptr %ptr, align 1
  %cmp = icmp eq i8 %v, %needle
  %inc = zext i1 %cmp to i64
  %add = add i64 %s, %inc
  %next = getelementptr inbounds i8, ptr %ptr, i64 1
  %done = icmp eq ptr %next, %end
  br i1 %done, label %out, label %loop
out:
  %sum = phi i64 [ %add, %loop ]
  br label %exit
exit:
  %r = phi i64 [ %sum, %out ], [ 0, %entry ]
  ret i64 %r
}
; ZEN: !{!"llvm.loop.align", i32 32}
