; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-each -verify-dom-info -verify-loop-info -verify-loop-lcssa -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=core2 -S %s | FileCheck %s --check-prefix=SSE
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -enable-early-exit-vectorization=false -S %s | FileCheck %s --check-prefix=SCALAR
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux-gnu -mattr=-sse,-sse2,-avx -S %s | FileCheck %s --check-prefix=SCALAR
; SCALAR-NOT: @llvm.speculative.load

; A special path consumes an extra byte and updates a separate count. Only
; the default path may be skipped. Keep the redundant pointer in sync.
define { ptr, i64 } @scan_escaped(ptr %base, i64 %offset, i64 %bound) {
; CHECK-LABEL: define { ptr, i64 } @scan_escaped(
; CHECK:       call i64 @llvm.usub.sat.i64
; CHECK:       byte.search.body:
; CHECK:       @llvm.speculative.load.v32i8
; CHECK:       byte.search.scalar.ph:
; CHECK:       phi i64
; CHECK:       phi ptr
; CHECK:       %count = phi i64
; CHECK:       switch i8
entry:
  br label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %cursor = phi ptr [ %base, %entry ], [ %updated, %latch ]
  %count = phi i64 [ 0, %entry ], [ %new.count, %latch ]
  %p = getelementptr inbounds i8, ptr %base, i64 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 34, label %exit
    i8 92, label %escape
  ]

escape:
  %extra = add nuw i64 %i, 1
  %inc = add i64 %count, 1
  br label %latch

latch:
  %last = phi i64 [ %i, %loop ], [ %extra, %escape ]
  %new.count = phi i64 [ %count, %loop ], [ %inc, %escape ]
  %next = add nuw i64 %last, 1
  %updated = getelementptr inbounds i8, ptr %base, i64 %next
  %idx = add nuw i64 %offset, %next
  %more = icmp ult i64 %idx, %bound
  br i1 %more, label %loop, label %exit

exit:
  %a = insertvalue { ptr, i64 } poison, ptr %cursor, 0
  %r = insertvalue { ptr, i64 } %a, i64 %count, 1
  ret { ptr, i64 } %r
}

; Guard the entire skipped prefix against aliasing the stored index and
; keep the vector path away from wrapping induction updates.
define i32 @stored_position(ptr %base, ptr noundef %state, i32 %start, i64 %bound) {
; SSE-LABEL: define i32 @stored_position(
; SSE:       icmp uge i64 {{.*}}, 4099
; SSE:       icmp ult i64 {{.*}}, 4294963200
; SSE:       @llvm.speculative.load.v16i8
; SSE:       call i16 @llvm.cttz.i16(i16 {{.*}}, i1 false)
; SSE:       store i32 {{.*}}, ptr %state, align 4
; CHECK-LABEL: define i32 @stored_position(
; CHECK:       store i32 %start, ptr %state
; CHECK:       ptrtoaddr ptr %state
; CHECK:       icmp uge i64 {{.*}}, 4099
; CHECK:       icmp ult i64 {{.*}}, 4294963200
; CHECK:       byte.search.body:
; CHECK:       @llvm.speculative.load.v32i8
; CHECK-NOT:   store
; CHECK:       byte.search.exit:
; CHECK:       br i1 {{.*}}, label %byte.search.scalar.ph, label %byte.search.store
; CHECK:       byte.search.store:
; CHECK:       store i32 {{.*}}, ptr %state, align 4
; CHECK:       byte.search.scalar.ph:
; CHECK:       phi i64
; CHECK:       phi i32
entry:
  store i32 %start, ptr %state, align 4
  %wide = zext i32 %start to i64
  br label %loop

loop:
  %i = phi i64 [ %wide, %entry ], [ %idx, %latch ]
  %pos = phi i32 [ %start, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %base, i64 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 0, label %exit
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = add i32 %pos, 1
  store i32 %next, ptr %state, align 4
  %idx = zext i32 %next to i64
  %more = icmp ult i64 %idx, %bound
  br i1 %more, label %loop, label %exit

exit:
  ret i32 %pos
}

define i32 @wrong_seed(ptr %base, ptr noundef %state, i32 %start, i64 %bound) {
; CHECK-LABEL: define i32 @wrong_seed(
; CHECK-NOT:   byte.search
; CHECK:       ret i32
entry:
  store i32 0, ptr %state, align 4
  %wide = zext i32 %start to i64
  br label %loop

loop:
  %i = phi i64 [ %wide, %entry ], [ %idx, %latch ]
  %pos = phi i32 [ %start, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %base, i64 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 0, label %exit
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = add i32 %pos, 1
  store i32 %next, ptr %state, align 4
  %idx = zext i32 %next to i64
  %more = icmp ult i64 %idx, %bound
  br i1 %more, label %loop, label %exit

exit:
  ret i32 %pos
}

define i32 @nonunit(ptr %base, ptr noundef %state, i32 %start, i64 %bound) {
; CHECK-LABEL: define i32 @nonunit(
; CHECK-NOT:   byte.search
; CHECK:       ret i32
entry:
  store i32 %start, ptr %state, align 4
  %wide = zext i32 %start to i64
  br label %loop

loop:
  %i = phi i64 [ %wide, %entry ], [ %idx, %latch ]
  %pos = phi i32 [ %start, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %base, i64 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 0, label %exit
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = add i32 %pos, 2
  store i32 %next, ptr %state, align 4
  %idx = zext i32 %next to i64
  %more = icmp ult i64 %idx, %bound
  br i1 %more, label %loop, label %exit

exit:
  ret i32 %pos
}

define i32 @observable_store(ptr %base, ptr noundef %state, i32 %start, i64 %bound) {
; CHECK-LABEL: define i32 @observable_store(
; CHECK-NOT:   byte.search
; CHECK:       ret i32
entry:
  store i32 %start, ptr %state, align 4
  %wide = zext i32 %start to i64
  br label %loop

loop:
  %i = phi i64 [ %wide, %entry ], [ %idx, %latch ]
  %pos = phi i32 [ %start, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %base, i64 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [
    i8 0, label %exit
    i8 34, label %exit
    i8 92, label %exit
  ]

latch:
  %next = add i32 %pos, 1
  store volatile i32 %next, ptr %state, align 4
  %idx = zext i32 %next to i64
  %more = icmp ult i64 %idx, %bound
  br i1 %more, label %loop, label %exit

exit:
  ret i32 %pos
}
