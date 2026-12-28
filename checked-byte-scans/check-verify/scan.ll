; A specialized memcpy path establishes n == 32. The other path checks
; nonzero explicitly. Both paths enter the same preheader with n in [1, 4096].
@stop = internal constant <{ i8, [255 x i8] }> <{ i8 1, [255 x i8] zeroinitializer }>

declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1 immarg)
declare i64 @llvm.umin.i64(i64, i64)
declare void @llvm.memset.p0.i64(ptr, i8, i64, i1 immarg)

define i64 @specialized_stack_copy(ptr %src, i32 noundef %n) {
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
define i64 @scan_bounded(ptr readonly dereferenceable(256) %src, i64 noundef %n) {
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
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @scan_unbounded(ptr readonly %src, i64 noundef %n) {
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %hit = icmp ne i8 %class, 0
  br i1 %hit, label %exit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %n, %latch ]
  ret i64 %result
}

; The driver supplies hit < n <= 255. Poison after a hit must stay unobservable.
define i64 @poison_after_hit(i64 noundef %n, i64 noundef %hit) {
entry:
  %buf = alloca [256 x i8], align 16
  call void @llvm.memset.p0.i64(ptr %buf, i8 65, i64 256, i1 false)
  %stop.addr = getelementptr inbounds i8, ptr %buf, i64 %hit
  store i8 0, ptr %stop.addr, align 1
  %next = add nuw i64 %hit, 1
  %poison.addr = getelementptr inbounds i8, ptr %buf, i64 %next
  store i8 poison, ptr %poison.addr, align 1
  %result = call i64 @scan_bounded(ptr %buf, i64 %n)
  ret i64 %result
}

!0 = !{!"branch_weights", i32 1, i32 10000}
!1 = !{!"branch_weights", i32 280, i32 100}
