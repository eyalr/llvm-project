; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -mattr=+movbe -stop-after=codegenprepare -print-after=codegenprepare -o /dev/null %s 2>&1 | FileCheck %s
; RUN: llc -mtriple=x86_64-linux -mcpu=znver4 -mattr=-movbe -stop-after=codegenprepare -print-after=codegenprepare -o /dev/null %s 2>&1 | FileCheck %s --check-prefix=NO
; RUN: sed "s/, !nontemporal !42//" %s | llc -mtriple=x86_64-linux -mcpu=znver4 -mattr=+movbe -verify-machineinstrs -o - | FileCheck %s --check-prefix=ASM
; RUN: sed '/^!llvm.module.flags/d' %s | llc -mtriple=x86_64-linux -mcpu=znver4 -mattr=+movbe -stop-after=codegenprepare -print-after=codegenprepare -o /dev/null 2>&1 | FileCheck %s --check-prefix=NO
; RUN: llc -mtriple=x86_64-linux -mcpu=skylake -mattr=+movbe -stop-after=codegenprepare -print-after=codegenprepare -o /dev/null %s 2>&1 | FileCheck %s --check-prefix=NO
; NO: define i64 @hot(
; NO-NOT: @llvm.bswap.i16
; NO: load i8
; NO: load i8
; ASM-LABEL: hot:
; ASM: movbew

; CHECK-LABEL: define i64 @hot(
; CHECK: load i16, ptr %p, align 1
; CHECK: call i16 @llvm.bswap.i16
; CHECK: zext i16
define i64 @hot(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @cold(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @cold(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !41 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @local_mask(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @local_mask(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %mask = zext i16 %m to i64
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @gap(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @gap(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 2
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @volatile_load(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @volatile_load(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load volatile i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @atomic_load(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @atomic_load(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load atomic i8, ptr %q monotonic, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @negative(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @negative(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i1 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @interleaved(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @interleaved(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  store i8 3, ptr %alias
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @shared(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @shared(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  store i8 %a, ptr %alias
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
}

; CHECK-LABEL: define i64 @streaming(
; CHECK-NOT: @llvm.bswap.i16
; CHECK: ret i64
define i64 @streaming(ptr %p, ptr %alias, i16 %m, i1 %skip) !prof !40 {
  %mask = zext i16 %m to i64
  br i1 %skip, label %exit, label %body
exit:
  ret i64 0
body:
  %a = load i8, ptr %p, align 1, !nontemporal !42
  %h = zext i8 %a to i64
  %x = shl i64 %h, 8
  %q = getelementptr i8, ptr %p, i64 1
  %b = load i8, ptr %q, align 1
  %l = zext i8 %b to i64
  %r = or i64 %x, %l
  %idx = and i64 %r, %mask
  %addr = getelementptr i8, ptr %alias, i64 %idx
  %result = ptrtoint ptr %addr to i64
  ret i64 %result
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
