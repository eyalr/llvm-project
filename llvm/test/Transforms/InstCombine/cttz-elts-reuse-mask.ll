; RUN: opt -passes=instcombine -S < %s | FileCheck %s --check-prefixes=CHECK,LE
; RUN: opt -passes=instcombine -data-layout=E-p:64:64-n8:16:32:64 -S < %s | FileCheck %s --check-prefix=BE

target datalayout = "e-p:64:64-n8:16:32:64"

declare void @observe(i32)
declare void @observe_vector(<32 x i1>)
declare i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1>, i1 immarg)
declare i32 @llvm.experimental.cttz.elts.i32.v24i1(<24 x i1>, i1 immarg)

define i64 @guarded(<32 x i1> %mask) {
; CHECK-LABEL: define i64 @guarded(
; LE:           [[BITS:%.*]] = bitcast <32 x i1> %mask to i32
; LE:           [[TEST:%.*]] = icmp eq i32 [[BITS]], 0
; LE:           br i1 [[TEST]], label %miss, label %hit
; LE:         hit:
; LE-NOT:       bitcast
; LE:           [[COUNT:%.*]] = call range(i32 0, 33) i32 @llvm.cttz.i32(i32 [[BITS]], i1 true)
; LE-NEXT:      [[RESULT:%.*]] = zext nneg i32 [[COUNT]] to i64
; LE-NEXT:      ret i64 [[RESULT]]
; BE-LABEL: define i64 @guarded(
; BE:           call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 true)
entry:
  %bits = bitcast <32 x i1> %mask to i32
  %test = icmp ne i32 %bits, 0
  br i1 %test, label %hit, label %miss

hit:
  %lane = call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 true)
  ret i64 %lane

miss:
  ret i64 -1
}

define i64 @zero_defined(<32 x i1> noundef %mask) {
; CHECK-LABEL: define i64 @zero_defined(
; LE:           [[BITS:%.*]] = bitcast <32 x i1> %mask to i32
; LE:           call void @observe(i32 [[BITS]])
; LE-NOT:       bitcast
; LE:           [[COUNT:%.*]] = call range(i32 0, 33) i32 @llvm.cttz.i32(i32 [[BITS]], i1 false)
; LE-NEXT:      zext nneg i32 [[COUNT]] to i64
; BE-LABEL: define i64 @zero_defined(
; BE:           call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  %bits = bitcast <32 x i1> %mask to i32
  call void @observe(i32 %bits)
  %lane = call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  ret i64 %lane
}

; A call without noundef can receive poison without making the call site UB.
define i64 @potentially_poison(<32 x i1> %mask) {
; CHECK-LABEL: define i64 @potentially_poison(
; CHECK:         call void @observe(i32 %bits)
; CHECK:         call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  %bits = bitcast <32 x i1> %mask to i32
  call void @observe(i32 %bits)
  %lane = call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  ret i64 %lane
}

define i64 @non_dominating_mask(<32 x i1> noundef %mask, i1 %test) {
; CHECK-LABEL: define i64 @non_dominating_mask(
; CHECK:       count:
; CHECK:         call i64 @llvm.experimental.cttz.elts.i64.v32i1
entry:
  br i1 %test, label %observe, label %count

observe:
  %bits = bitcast <32 x i1> %mask to i32
  call void @observe(i32 %bits)
  br label %count

count:
  %lane = call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  ret i64 %lane
}

define i32 @illegal_mask_width(<24 x i1> noundef %mask) {
; CHECK-LABEL: define i32 @illegal_mask_width(
; CHECK:         call i32 @llvm.experimental.cttz.elts.i32.v24i1(<24 x i1> %mask, i1 false)
  %bits = bitcast <24 x i1> %mask to i24
  %extended = zext i24 %bits to i32
  call void @observe(i32 %extended)
  %lane = call i32 @llvm.experimental.cttz.elts.i32.v24i1(<24 x i1> %mask, i1 false)
  ret i32 %lane
}

define i64 @many_mask_uses(<32 x i1> noundef %mask) {
; CHECK-LABEL: define i64 @many_mask_uses(
; CHECK:         call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  %bits = bitcast <32 x i1> %mask to i32
  call void @observe(i32 %bits)
  call void @observe_vector(<32 x i1> %mask)
  call void @observe_vector(<32 x i1> %mask)
  call void @observe_vector(<32 x i1> %mask)
  call void @observe_vector(<32 x i1> %mask)
  call void @observe_vector(<32 x i1> %mask)
  call void @observe_vector(<32 x i1> %mask)
  %lane = call i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1> %mask, i1 false)
  ret i64 %lane
}
