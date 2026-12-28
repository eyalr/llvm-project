; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -verify-dom-info -verify-loop-info -verify-loop-lcssa -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=core2 -S %s | FileCheck %s --check-prefix=SCALAR
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -enable-early-exit-vectorization=false -S %s | FileCheck %s --check-prefix=SCALAR
; RUN: opt -passes=loop-vectorize -mtriple=aarch64-unknown-linux-gnu -S %s | FileCheck %s --check-prefix=SCALAR
; SCALAR-NOT: @llvm.speculative.load
; RUN: opt -passes='default<O3>' -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -S %s | FileCheck %s --check-prefix=OPT

; The bound may extend past the allocation. The prefix ends at the first
; delimiter, and no physical vector load can straddle a page boundary.
define ptr @find_pair(ptr noundef %start, ptr %end) {
; CHECK-LABEL: define ptr @find_pair(
; CHECK:       freeze i64
; CHECK:       and i64 {{.*}}, 4095
; CHECK:       icmp ugt i64 {{.*}}, 32
; CHECK:       icmp uge i64 {{.*}}, 32
; CHECK:       br i1 {{.*}}, label %byte.search.ph, label %byte.search.scalar.ph
; CHECK:       call i64 @llvm.umin.i64
; CHECK:       byte.search.body:
; CHECK:       [[BYTES:%.*]] = call <32 x i8> (ptr, i1, ...) @llvm.speculative.load.v32i8.p0(ptr [[PTR:%.*]], i1 false, ptr @[[ORACLE:[a-z.0-9]+]], ptr [[PTR]])
; CHECK:       icmp eq <32 x i8> [[BYTES]], splat (i8 34)
; CHECK:       icmp eq <32 x i8> [[BYTES]], splat (i8 92)
; CHECK:       [[STOP:%.*]] = freeze <32 x i1>
; CHECK-NEXT:  bitcast <32 x i1> [[STOP]] to i32
; CHECK:       byte.search.exit:
; CHECK:       call i32 @llvm.cttz.i32(i32 {{.*}}, i1 false)
; CHECK:       byte.search.scalar.ph:
; CHECK:       phi ptr
; CHECK:       switch i8
; OPT-LABEL: define ptr @find_pair(
; OPT:         @llvm.speculative.load.v32i8
entry:
  %empty = icmp eq ptr %start, %end
  br i1 %empty, label %exit, label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

exit:
  %r = phi ptr [ %p, %loop ], [ %p, %loop ], [ %end, %latch ], [ %start, %entry ]
  ret ptr %r
}

; A separate scalar path handles tabs and distinguishes errors from line ends.
define ptr @find_control(ptr %start, ptr %end) {
; CHECK-LABEL: define ptr @find_control(
; CHECK:       byte.search.body:
; CHECK:       icmp ult <32 x i8> {{.*}}, splat (i8 32)
; CHECK:       icmp eq <32 x i8> {{.*}}, splat (i8 127)
; CHECK:       byte.search.scalar.ph:
; CHECK:       switch i8
entry:
  br label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load i8, ptr %p
  switch i8 %c, label %class [
    i8 10, label %exit
    i8 13, label %exit
    i8 9, label %latch
  ]

class:
  %visible = icmp ugt i8 %c, 31
  %valid = icmp ne i8 %c, 127
  %ok = and i1 %visible, %valid
  br i1 %ok, label %latch, label %error

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

error:
  ret ptr null

exit:
  %r = phi ptr [ %p, %loop ], [ %p, %loop ], [ %end, %latch ]
  ret ptr %r
}

define ptr @volatile_input(ptr noundef %start, ptr %end) {
; CHECK-LABEL: define ptr @volatile_input(
; CHECK-NOT:   byte.search
; CHECK:       ret ptr
entry:
  %empty = icmp eq ptr %start, %end
  br i1 %empty, label %exit, label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load volatile i8, ptr %p
  switch i8 %c, label %latch [
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

exit:
  %r = phi ptr [ %p, %loop ], [ %p, %loop ], [ %end, %latch ], [ %start, %entry ]
  ret ptr %r
}

define ptr @stride(ptr noundef %start, ptr %end) {
; CHECK-LABEL: define ptr @stride(
; CHECK-NOT:   byte.search
; CHECK:       ret ptr
entry:
  %empty = icmp eq ptr %start, %end
  br i1 %empty, label %exit, label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 2
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

exit:
  %r = phi ptr [ %p, %loop ], [ %p, %loop ], [ %end, %latch ], [ %start, %entry ]
  ret ptr %r
}

define ptr @sanitized(ptr noundef %start, ptr %end) sanitize_address {
; CHECK-LABEL: define ptr @sanitized(
; CHECK-NOT:   byte.search
; CHECK:       ret ptr
entry:
  %empty = icmp eq ptr %start, %end
  br i1 %empty, label %exit, label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

exit:
  %r = phi ptr [ %p, %loop ], [ %p, %loop ], [ %end, %latch ], [ %start, %entry ]
  ret ptr %r
}

define ptr @no_implicit_float(ptr noundef %start, ptr %end) noimplicitfloat {
; CHECK-LABEL: define ptr @no_implicit_float(
; CHECK-NOT:   byte.search
; CHECK:       ret ptr
entry:
  %empty = icmp eq ptr %start, %end
  br i1 %empty, label %exit, label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

exit:
  %r = phi ptr [ %p, %loop ], [ %p, %loop ], [ %end, %latch ], [ %start, %entry ]
  ret ptr %r
}

; Two switch cases also occur in byte replacement. With only the latch exit,
; let the ordinary vectorizer handle the entire buffer, including stores.
define void @replace_separators(ptr %start, ptr %end) {
; CHECK-LABEL: define void @replace_separators(
; CHECK-NOT:   byte.search
; CHECK:       ret void
entry:
  br label %loop

loop:
  %p = phi ptr [ %start, %entry ], [ %next, %latch ]
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 47, label %replace
    i8 92, label %replace
  ]

replace:
  store i8 47, ptr %p
  br label %latch

latch:
  %next = getelementptr inbounds i8, ptr %p, i64 1
  %more = icmp ne ptr %next, %end
  br i1 %more, label %loop, label %exit

exit:
  ret void
}

; CHECK: define internal i64 @[[ORACLE]](ptr
; CHECK: load i8
; CHECK: icmp eq i64 {{.*}}, 32
; CHECK: icmp eq i8 {{.*}}, 34
; CHECK: icmp eq i8 {{.*}}, 92
; CHECK: ret i64
; CHECK: "oracle-function"
