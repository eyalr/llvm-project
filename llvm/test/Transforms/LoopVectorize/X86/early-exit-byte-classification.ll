; RUN: opt -passes='default<O3>' -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=O3
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-interleave=1 -verify-each -vplan-verify-each -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=32 -force-vector-interleave=1 -verify-each -vplan-verify-each -S %s | FileCheck %s --check-prefix=VF32

@stop = internal constant <{ [93 x i8], [163 x i8] }> <{ [93 x i8] c"\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\00\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [163 x i8] zeroinitializer }>
@dynamic = internal externally_initialized constant <{ [93 x i8], [163 x i8] }> <{ [93 x i8] c"\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\00\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [163 x i8] zeroinitializer }>
@mutable = internal global <{ [93 x i8], [163 x i8] }> <{ [93 x i8] c"\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\00\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [163 x i8] zeroinitializer }>
@short = internal constant <{ [93 x i8], [35 x i8] }> <{ [93 x i8] c"\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\00\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [35 x i8] zeroinitializer }>
@flags = internal constant <{ [123 x i8], [133 x i8] }> <{ [123 x i8] c"\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\02\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\08\00\00\00\00\00\00\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09\09", [133 x i8] zeroinitializer }>
@hard = internal constant [256 x i8] c"\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01\00\01"

@json_ok = internal constant [256 x i8] c"\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01\01\00\01\01\01\01\00\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01"

@git_space_flags = internal constant <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\04\04\04\04\04\04\04\04\04\05\05\04\04\05\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\04\01", [223 x i8] zeroinitializer }>

declare i64 @llvm.umin.i64(i64, i64)

define i64 @find_json_stop(ptr readonly dereferenceable(256) %src, i64 %n) {
; O3-LABEL: define i64 @find_json_stop(
; O3:           vector.early.exit:
; CHECK-LABEL: define i64 @find_json_stop(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @stop
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @stop
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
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
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @find_json_stop_fixed(ptr readonly dereferenceable(256) %src) {
; CHECK-LABEL: define i64 @find_json_stop_fixed(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @stop
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @stop
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
entry:
  br label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, 256
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 256, %latch ]
  ret i64 %result
}

; Zero bytes would match the table but do not reach the scalar lookup.
define i64 @find_nonzero_json_stop(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @find_nonzero_json_stop(
; CHECK:       vector.body:
; CHECK:         [[BYTES:%.*]] = load <[[VF:[0-9]+]] x i8>
; CHECK:         [[ACTIVE:%.*]] = icmp ne <[[VF]] x i8> [[BYTES]], zeroinitializer
; CHECK-NOT:     @stop
; CHECK:         [[MASKED:%.*]] = select <[[VF]] x i1> [[ACTIVE]], <[[VF]] x i1> {{%.*}}, <[[VF]] x i1> zeroinitializer
; CHECK:         [[FROZEN:%.*]] = freeze <[[VF]] x i1> [[MASKED]]
; CHECK:         @llvm.vector.reduce.or.v[[VF]]i1(<[[VF]] x i1> [[FROZEN]])
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1(<[[VF]] x i1> [[FROZEN]]
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %skip = icmp eq i8 %byte, 0
  br i1 %skip, label %latch, label %lookup

lookup:
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %lookup ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The apostrophe exception joins two accepted ranges, allowing the
; early-exit condition to use the complement of three byte ranges.
define i64 @find_jsonb_stop(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @find_jsonb_stop(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @json_ok
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @json_ok
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @json_ok
; CHECK:         load i8
; CHECK:         icmp eq i8 {{.*}}, 39
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @json_ok, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %listed = icmp ne i8 %class, 0
  %apostrophe = icmp eq i8 %byte, 39
  %ok = or i1 %apostrophe, %listed
  br i1 %ok, label %latch, label %exit, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @four_ranges_without_exception(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @four_ranges_without_exception(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @json_ok
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @json_ok, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %listed = icmp ne i8 %class, 0
  br i1 %listed, label %latch, label %exit, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; An inverted predicate still accepts most bytes.
define i64 @inverted_continue(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @inverted_continue(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @stop
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @stop
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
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
  %continue = icmp eq i8 %class, 0
  br i1 %continue, label %latch, label %exit, !prof !2

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; Profiling can distinguish likely early exits from long scans.
define i64 @hot_exit(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @hot_exit(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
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
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @hot_exit_inverted(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @hot_exit_inverted(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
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
  %continue = icmp eq i8 %class, 0
  br i1 %continue, label %latch, label %exit, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; A Git-like whitespace loop normally benefits from scalar early exit.
define i64 @skip_sparse_space(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @skip_sparse_space(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @git_space_flags
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @git_space_flags, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %whitespace = and i8 %class, 1
  %stop = icmp eq i8 %whitespace, 0
  br i1 %stop, label %exit, label %latch

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; A hot continuation can override the sparse byte class.
define i64 @skip_sparse_space_hot_continue(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @skip_sparse_space_hot_continue(
; CHECK:       vector.body:
; CHECK:         load <[[VF:[0-9]+]] x i8>
; CHECK-NOT:     @git_space_flags
; CHECK:         icmp {{[a-z]+}} <[[VF]] x i8>
; CHECK-NOT:     @git_space_flags
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v[[VF]]i1
; CHECK:       loop:
; CHECK:         getelementptr inbounds i8, ptr @git_space_flags
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @git_space_flags, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %whitespace = and i8 %class, 1
  %stop = icmp eq i8 %whitespace, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; A dense table alone does not predict that the first hit is far away.
define i64 @unprofiled_dense(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @unprofiled_dense(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @stop
; O3-LABEL: define i64 @unprofiled_dense(
; O3-NOT:       load <{{[0-9]+}} x i8>
; O3:           ret i64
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
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; Four-to-one continuation evidence does not justify a 32-lane group.
define i64 @weak_continuation(ptr readonly dereferenceable(256) %src, i64 %n) {
; VF32-LABEL: define i64 @weak_continuation(
; VF32-NOT:     vector.body:
; VF32:         getelementptr inbounds i8, ptr @stop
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
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !3

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The trip count alone cannot justify reading ahead of the first hit.
define i64 @unknown_extent(ptr readonly %src, i64 %n) {
; CHECK-LABEL: define i64 @unknown_extent(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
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
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The counted upper bound exceeds the guaranteed readable extent.
define i64 @too_short_extent(ptr readonly dereferenceable(64) %src, i64 %n) {
; CHECK-LABEL: define i64 @too_short_extent(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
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
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The byte table must actually lower at the selected vector width.
define i64 @complex_membership(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @complex_membership(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @hard
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @hard, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

; The output needs the raw table byte in addition to the masked match.
define i64 @keep_raw_lookup(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @keep_raw_lookup(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @flags
; CHECK:         load i8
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
  %class = load i8, ptr %table.ptr, align 1
  %masked = and i8 %class, 8
  %stop = icmp ne i8 %masked, 0
  br i1 %stop, label %hit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

hit:
  %lookup = zext i8 %class to i64
  %with.flags = add i64 %lookup, %i
  br label %exit

exit:
  %result = phi i64 [ %with.flags, %hit ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @externally_initialized(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @externally_initialized(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @dynamic
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @dynamic, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @mutable_table(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @mutable_table(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @mutable
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @mutable, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @short_table(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @short_table(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @short
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %byte.low = and i8 %byte, 127
  %index = zext i8 %byte.low to i64
  %table.ptr = getelementptr inbounds i8, ptr @short, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @volatile_input(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @volatile_input(
; CHECK-NOT:     vector.body:
; CHECK:         load volatile i8
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load i8
entry:
  %limit = call i64 @llvm.umin.i64(i64 %n, i64 256)
  %empty = icmp eq i64 %limit, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load volatile i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @stop, i64 %index
  %class = load i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

define i64 @volatile_lookup(ptr readonly dereferenceable(256) %src, i64 %n) {
; CHECK-LABEL: define i64 @volatile_lookup(
; CHECK-NOT:     vector.body:
; CHECK:         getelementptr inbounds i8, ptr @stop
; CHECK:         load volatile i8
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
  %class = load volatile i8, ptr %table.ptr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %exit, label %latch, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %limit
  br i1 %done, label %exit, label %loop

exit:
  %result = phi i64 [ %i, %loop ], [ 0, %entry ], [ %limit, %latch ]
  ret i64 %result
}

!0 = !{!"branch_weights", i32 2000, i32 1}
!1 = !{!"branch_weights", i32 1, i32 2000}
!2 = !{!"branch_weights", !"expected", i32 2000, i32 1}
!3 = !{!"branch_weights", i32 1, i32 4}
