; RUN: llc -mtriple=x86_64-linux -x86-prefetch-indirect-loop -stop-after=codegenprepare -print-after=codegenprepare -o /dev/null %s 2>&1 | FileCheck %s
; RUN: llc -mtriple=x86_64-linux -x86-prefetch-indirect-loop -verify-machineinstrs %s -o - | FileCheck %s --check-prefix=ASM
; RUN: llc -mtriple=x86_64-linux %s -o - | FileCheck %s --check-prefix=OFF
; RUN: sed '/^!llvm.module.flags/d' %s | llc -mtriple=x86_64-linux -x86-prefetch-indirect-loop -o - | FileCheck %s --check-prefix=OFF
; OFF-LABEL: hot:
; OFF-NOT: prefetcht0
; OFF: retq
; ASM-LABEL: hot:
; ASM: prefetcht0
; ASM-NOT: prefetcht0
; ASM: retq

; CHECK-LABEL: define i8 @hot(
; CHECK: @llvm.prefetch
; CHECK: ret i8

define i8 @hot(ptr %base, ptr %indices, i1 %flag, i64 %mask, i64 %n) !prof !40 {
entry:
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %next, %join ]
  %a = getelementptr i8, ptr %indices, i64 %i
  %b = load i8, ptr %a
  %lo = zext i8 %b to i64
  %off = or i64 %i, %lo
  %idx = and i64 %off, %mask
  %p = getelementptr i8, ptr %base, i64 %idx
  br i1 %flag, label %yes, label %no
yes:
  %v = load i8, ptr %p
  br label %join
no:
  %w = load i8, ptr %p
  %inv = xor i8 %w, -1
  br label %join
join:
  %val = phi i8 [ %v, %yes ], [ %inv, %no ]
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %header
exit:
  ret i8 %val
}

; CHECK-LABEL: define i8 @cold(
; CHECK-NOT: @llvm.prefetch
; CHECK: ret i8

define i8 @cold(ptr %base, ptr %indices, i1 %flag, i64 %mask, i64 %n) !prof !41 {
entry:
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %next, %join ]
  %a = getelementptr i8, ptr %indices, i64 %i
  %b = load i8, ptr %a
  %lo = zext i8 %b to i64
  %off = or i64 %i, %lo
  %idx = and i64 %off, %mask
  %p = getelementptr i8, ptr %base, i64 %idx
  br i1 %flag, label %yes, label %no
yes:
  %v = load i8, ptr %p
  br label %join
no:
  %w = load i8, ptr %p
  %inv = xor i8 %w, -1
  br label %join
join:
  %val = phi i8 [ %v, %yes ], [ %inv, %no ]
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %header
exit:
  ret i8 %val
}

; CHECK-LABEL: define i8 @one_arm(
; CHECK-NOT: @llvm.prefetch
; CHECK: ret i8

define i8 @one_arm(ptr %base, ptr %indices, i1 %flag, i64 %mask, i64 %n) !prof !40 {
entry:
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %next, %join ]
  %a = getelementptr i8, ptr %indices, i64 %i
  %b = load i8, ptr %a
  %lo = zext i8 %b to i64
  %off = or i64 %i, %lo
  %idx = and i64 %off, %mask
  %p = getelementptr i8, ptr %base, i64 %idx
  br i1 %flag, label %yes, label %no
yes:
  %v = load i8, ptr %p
  br label %join
no:
  %w = load i8, ptr %base
  %inv = xor i8 %w, -1
  br label %join
join:
  %val = phi i8 [ %v, %yes ], [ %inv, %no ]
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %header
exit:
  ret i8 %val
}

; CHECK-LABEL: define i8 @volatile_arm(
; CHECK-NOT: @llvm.prefetch
; CHECK: ret i8

define i8 @volatile_arm(ptr %base, ptr %indices, i1 %flag, i64 %mask, i64 %n) !prof !40 {
entry:
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %next, %join ]
  %a = getelementptr i8, ptr %indices, i64 %i
  %b = load i8, ptr %a
  %lo = zext i8 %b to i64
  %off = or i64 %i, %lo
  %idx = and i64 %off, %mask
  %p = getelementptr i8, ptr %base, i64 %idx
  br i1 %flag, label %yes, label %no
yes:
  %v = load volatile i8, ptr %p
  br label %join
no:
  %w = load i8, ptr %p
  %inv = xor i8 %w, -1
  br label %join
join:
  %val = phi i8 [ %v, %yes ], [ %inv, %no ]
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %header
exit:
  ret i8 %val
}

; CHECK-LABEL: define i8 @varying(
; CHECK-NOT: @llvm.prefetch
; CHECK: ret i8

define i8 @varying(ptr %base, ptr %indices, i1 %flag, i64 %mask, i64 %n) !prof !40 {
entry:
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %next, %join ]
  %a = getelementptr i8, ptr %indices, i64 %i
  %b = load i8, ptr %a
  %lo = zext i8 %b to i64
  %off = or i64 %i, %lo
  %idx = and i64 %off, %mask
  %test = icmp eq i64 %i, 0
  %p = getelementptr i8, ptr %base, i64 %idx
  br i1 %test, label %yes, label %no
yes:
  %v = load i8, ptr %p
  br label %join
no:
  %w = load i8, ptr %p
  %inv = xor i8 %w, -1
  br label %join
join:
  %val = phi i8 [ %v, %yes ], [ %inv, %no ]
  %next = add i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %header
exit:
  ret i8 %val
}

!llvm.module.flags = !{!3}
!3 = !{i32 1, !"ProfileSummary", !4}
!4 = !{!5, !6, !7, !8, !9, !10, !11, !12, !13, !14}
!5 = !{!"ProfileFormat", !"InstrProf"}
!6 = !{!"TotalCount", i64 25605564}
!7 = !{!"MaxCount", i64 2406667}
!8 = !{!"MaxInternalCount", i64 2406667}
!9 = !{!"MaxFunctionCount", i64 991280}
!10 = !{!"NumCounts", i64 26847}
!11 = !{!"NumFunctions", i64 1773}
!12 = !{!"IsPartialProfile", i64 0}
!13 = !{!"PartialProfileRatio", double 0.000000e+00}
!14 = !{!"DetailedSummary", !15}
!15 = !{!16, !17, !18, !19, !20, !21, !22, !23, !24, !25, !26, !27, !28, !29, !30, !31}
!16 = !{i32 10000, i64 2406667, i32 1}
!17 = !{i32 100000, i64 1120400, i32 2}
!18 = !{i32 200000, i64 991280, i32 4}
!19 = !{i32 300000, i64 597880, i32 7}
!20 = !{i32 400000, i64 366443, i32 12}
!21 = !{i32 500000, i64 208798, i32 23}
!22 = !{i32 600000, i64 125769, i32 38}
!23 = !{i32 700000, i64 105940, i32 69}
!24 = !{i32 800000, i64 80640, i32 93}
!25 = !{i32 900000, i64 16840, i32 152}
!26 = !{i32 950000, i64 6897, i32 257}
!27 = !{i32 990000, i64 2092, i32 521}
!28 = !{i32 999000, i64 100, i32 730}
!29 = !{i32 999900, i64 4, i32 2065}
!30 = !{i32 999990, i64 1, i32 3397}
!31 = !{i32 999999, i64 1, i32 3397}
!40 = !{!"function_entry_count", i64 500000}
!41 = !{!"function_entry_count", i64 0}
!42 = !{i32 1}
