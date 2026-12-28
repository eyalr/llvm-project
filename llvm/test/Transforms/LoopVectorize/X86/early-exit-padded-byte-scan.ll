; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -force-vector-width=32 -force-vector-interleave=1 -verify-each -verify-dom-info -verify-loop-info -vplan-verify-each -S %s | FileCheck %s

@stop = internal constant <{ i8, [255 x i8] }> <{ i8 1, [255 x i8] zeroinitializer }>
@json_ok = internal constant [256 x i8] c"\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01\01\00\01\01\01\01\00\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\00\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01\01"

define i64 @scan_indexed(ptr noundef readonly dereferenceable(256) %src, i64 noundef %n) {
; CHECK-LABEL: define i64 @scan_indexed(
; CHECK:         icmp ule i64 %n, 4
; CHECK:       vector.first.check:
; CHECK:       vector.ph:
; CHECK:         add i64 %n, 31
; CHECK:         and i64 {{%.*}}, -32
; CHECK:       vector.body:
; CHECK:         load <32 x i8>
; CHECK-NOT:     @stop
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v32i1
; CHECK:         icmp ult i64 {{%.*}}, %n
; CHECK:         br i1 {{%.*}}, label %hit, label %vector.padding.exit
entry:
  %too.long = icmp ugt i64 %n, 256
  br i1 %too.long, label %invalid, label %check

check:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %miss, label %loop

loop:
  %i = phi i64 [ 0, %check ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %hit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %miss, label %loop

hit:
  %result = phi i64 [ %i, %loop ]
  %position = add i64 %result, 1
  ret i64 %position

miss:
  ret i64 0

invalid:
  ret i64 -1
}

; A compound scalar exit keeps the two-byte bypass at the same vector width.
define i64 @scan_compound(ptr noundef readonly dereferenceable(256) %src, i64 noundef %n) {
; CHECK-LABEL: define i64 @scan_compound(
; CHECK:         icmp ule i64 %n, 2
; CHECK:       vector.first.check:
; CHECK:       vector.ph:
; CHECK:         add i64 %n, 31
; CHECK:         and i64 {{%.*}}, -32
; CHECK:       vector.body:
; CHECK:         load <32 x i8>
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v32i1
; CHECK:         icmp ult i64 {{%.*}}, %n
; CHECK:         br i1 {{%.*}}, label %hit, label %vector.padding.exit
entry:
  %too.long = icmp ugt i64 %n, 256
  br i1 %too.long, label %invalid, label %check

check:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %miss, label %loop

loop:
  %i = phi i64 [ 0, %check ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @json_ok, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %listed = icmp ne i8 %class, 0
  %explicit = icmp eq i8 %byte, 39
  %continue = or i1 %listed, %explicit
  br i1 %continue, label %latch, label %hit, !prof !1

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %miss, label %loop

hit:
  %result = phi i64 [ %i, %loop ]
  %position = add i64 %result, 1
  ret i64 %position

miss:
  ret i64 0

invalid:
  ret i64 -1
}

define i32 @scan_pointer(ptr noundef readonly dereferenceable(256) %src, i64 noundef %n) {
; CHECK-LABEL: define i32 @scan_pointer(
; CHECK:       vector.first.check:
; CHECK:       vector.ph:
; CHECK:         add i64 %n, 31
; CHECK:         and i64 {{%.*}}, -32
; CHECK:       vector.body:
; CHECK:         load <32 x i8>
; CHECK:       vector.early.exit:
; CHECK:         @llvm.experimental.cttz.elts.i64.v32i1
; CHECK:         icmp ult i64 {{%.*}}, %n
; CHECK:         br i1 {{%.*}}, label %{{.*}}, label %vector.padding.exit
; CHECK:         phi i32 {{.*}}[ 0, %vector.early.exit ]{{.*}}[ 1, %vector.padding.exit ]
entry:
  %invalid = icmp ugt i64 %n, 256
  br i1 %invalid, label %bad, label %check

check:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %result, label %loop

loop:
  %addr = phi ptr [ %src, %check ], [ %inc, %latch ]
  %left = phi i64 [ %n, %check ], [ %dec, %latch ]
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %result, label %latch, !prof !0

latch:
  %inc = getelementptr inbounds i8, ptr %addr, i64 1
  %dec = add i64 %left, -1
  %continue = icmp sgt i64 %left, 1
  br i1 %continue, label %loop, label %result

result:
  %answer = phi i32 [ 1, %check ], [ 0, %loop ], [ 1, %latch ]
  ret i32 %answer

bad:
  ret i32 -1
}

; A 250-byte span permits full vectors but not a rounded final load.
define i64 @insufficient_padding(ptr noundef readonly dereferenceable(250) %src, i64 noundef %n) {
; CHECK-LABEL: define i64 @insufficient_padding(
; CHECK:       min.iters.check = icmp ult i64 %n, 32
; CHECK-NOT:   vector.padding.exit:
; CHECK:       ret i64 -1
entry:
  %too.long = icmp ugt i64 %n, 250
  br i1 %too.long, label %invalid, label %check

check:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %miss, label %loop

loop:
  %i = phi i64 [ 0, %check ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %hit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %miss, label %loop

hit:
  %result = phi i64 [ %i, %loop ]
  %position = add i64 %result, 1
  ret i64 %position

miss:
  ret i64 0

invalid:
  ret i64 -1
}

; A live-out from the last scalar load cannot be copied to the padding exit.
define i64 @varying_exhaustion(ptr noundef readonly dereferenceable(256) %src, i64 noundef %n) {
; CHECK-LABEL: define i64 @varying_exhaustion(
; CHECK:       min.iters.check = icmp ult i64 %n, 32
; CHECK-NOT:   vector.padding.exit:
; CHECK:       ret i64 -1
entry:
  %too.long = icmp ugt i64 %n, 256
  br i1 %too.long, label %invalid, label %check

check:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %miss, label %loop

loop:
  %i = phi i64 [ 0, %check ], [ %next, %latch ]
  %addr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %addr, align 1
  %idx = zext i8 %byte to i64
  %table.addr = getelementptr inbounds i8, ptr @stop, i64 %idx
  %class = load i8, ptr %table.addr, align 1
  %stop = icmp ne i8 %class, 0
  br i1 %stop, label %hit, label %latch, !prof !0

latch:
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %miss, label %loop

hit:
  %result = phi i64 [ %i, %loop ]
  %position = add i64 %result, 1
  ret i64 %position

miss:
  %last.byte = phi i8 [ 0, %check ], [ %byte, %latch ]
  %exhausted = zext i8 %last.byte to i64
  ret i64 %exhausted

invalid:
  ret i64 -1
}

!0 = !{!"branch_weights", i32 1, i32 4096}
!1 = !{!"branch_weights", i32 4096, i32 1}
