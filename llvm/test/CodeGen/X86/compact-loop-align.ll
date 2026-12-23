; RUN: llc -mtriple=x86_64 -mcpu=znver4 -O3 -x86-experimental-align-compact-loops < %s | FileCheck %s --check-prefix=ZEN
; RUN: llc -mtriple=x86_64 -mcpu=znver4 -function-sections -O3 -x86-experimental-align-compact-loops < %s | FileCheck %s --check-prefix=BASE
; RUN: llc -mtriple=x86_64 -mcpu=znver4 -O3 < %s | FileCheck %s --check-prefix=BASE
; RUN: llc -mtriple=x86_64 -mcpu=znver3 -O3 -x86-experimental-align-compact-loops < %s | FileCheck %s --check-prefix=BASE
; RUN: llc -mtriple=x86_64 -mcpu=znver4 -O3 -x86-experimental-align-compact-loops -align-loops=16 < %s | FileCheck %s --check-prefix=BASE
; RUN: llc -mtriple=x86_64 -mcpu=znver4 -O3 -x86-experimental-align-compact-loops -max-bytes-for-alignment=7 < %s | FileCheck %s --check-prefix=LIMIT

; ZEN-LABEL: sum:
; ZEN: .p2align 5, , 19
; BASE-LABEL: sum:
; BASE: .p2align 4{{$}}
; LIMIT-LABEL: sum:
; LIMIT: .p2align 4, , 7
define i64 @sum(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %acc = phi i64 [ 0, %entry ], [ %add, %loop ]
  %addr = getelementptr i8, ptr %p, i64 %i
  %b = load i8, ptr %addr
  %v = zext i8 %b to i64
  %add = add i64 %acc, %v
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %add
}

; ZEN-LABEL: explicit:
; ZEN: .p2align 4{{$}}
define i64 @explicit(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %acc = phi i64 [ 0, %entry ], [ %add, %loop ]
  %addr = getelementptr i8, ptr %p, i64 %i
  %b = load i8, ptr %addr
  %v = zext i8 %b to i64
  %add = add i64 %acc, %v
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop, !llvm.loop !0
exit:
  ret i64 %add
}

; ZEN-LABEL: small:
; ZEN-NOT: .p2align 5
; ZEN: retq
define i64 @small(ptr %p, i64 %n) optsize {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %acc = phi i64 [ 0, %entry ], [ %add, %loop ]
  %addr = getelementptr i8, ptr %p, i64 %i
  %b = load i8, ptr %addr
  %v = zext i8 %b to i64
  %add = add i64 %acc, %v
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %add
}

; ZEN-LABEL: no_load:
; ZEN-NOT: .p2align 5
; ZEN: retq
define i64 @no_load(ptr %p, i64 %n) {
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %acc = phi i64 [ 0, %entry ], [ %add, %loop ]
  %b = trunc i64 %i to i8
  %v = zext i8 %b to i64
  %add = add i64 %acc, %v
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %add
}

!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.align", i32 16}
