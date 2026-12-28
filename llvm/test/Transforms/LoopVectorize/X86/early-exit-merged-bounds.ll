; RUN: opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -force-vector-interleave=1 -verify-each -vplan-verify-each -S %s | FileCheck %s

; A specialized memcpy path establishes n == 32. The other path checks
; nonzero explicitly. Both paths enter the same preheader with n in [1, 4096].
@stop = internal constant <{ i8, [255 x i8] }> <{ i8 1, [255 x i8] zeroinitializer }>

declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1 immarg)
declare i64 @llvm.umin.i64(i64, i64)
declare void @specialized()
declare void @fallback()

define i64 @specialized_stack_copy(ptr %src, i32 noundef %n) {
; CHECK-LABEL: define i64 @specialized_stack_copy(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @stop
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @zero_enters(ptr %src, i32 noundef %n) {
; CHECK-LABEL: define i64 @zero_enters(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 0
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 1, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @one_edge_exceeds_extent(ptr %src, i32 noundef %n) {
; CHECK-LABEL: define i64 @one_edge_exceeds_extent(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 8192
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  %clamped = call i64 @llvm.umin.i64(i64 %copy.len, i64 4096)
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %clamped, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @unknown_source_extent(ptr noundef %buf, i32 noundef %n) {
; CHECK-LABEL: define i64 @unknown_source_extent(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @specialized()
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @fallback()
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @unprofiled(ptr %src, i32 noundef %n) {
; CHECK-LABEL: define i64 @unprofiled(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @non_table_scan(ptr %src, i32 noundef %n) {
; CHECK-LABEL: define i64 @non_table_scan(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %hit = icmp eq i8 %byte, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @unstable_count(ptr %src, i32 %n) {
; CHECK-LABEL: define i64 @unstable_count(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @overaligned(ptr %src, i32 noundef %n) {
; CHECK-LABEL: define i64 @overaligned(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 2
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @sanitize_address(ptr %src, i32 noundef %n) sanitize_address {
; CHECK-LABEL: define i64 @sanitize_address(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}

define i64 @sanitize_memory(ptr %src, i32 noundef %n) sanitize_memory {
; CHECK-LABEL: define i64 @sanitize_memory(
; CHECK-NOT:   vector.body:
; CHECK:       loop:
; CHECK:         load i8
; CHECK-NOT:   vector.early.exit:
; CHECK:       ret i64
entry:
  %buf = alloca [4096 x i8], align 16
  %too.long = icmp ugt i32 %n, 4096
  br i1 %too.long, label %exit, label %dispatch

dispatch:
  %is.special = icmp eq i32 %n, 32
  br i1 %is.special, label %specialized, label %general, !prof !1

specialized:
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 32, i1 false)
  br label %preheader

general:
  %copy.len = zext i32 %n to i64
  call void @llvm.memcpy.p0.p0.i64(ptr %buf, ptr %src, i64 %copy.len, i1 false)
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %preheader

preheader:
  %count = zext i32 %n to i64
  br label %loop

loop:
  %i = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %buf, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw nsw i64 %i, 1
  %done = icmp eq i64 %next, %count
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ -1, %entry ], [ 0, %general ], [ %count, %latch ], [ %i, %loop ]
  ret i64 %result
}


!0 = !{!"branch_weights", i32 1, i32 2000}
!1 = !{!"branch_weights", i32 280, i32 100}
