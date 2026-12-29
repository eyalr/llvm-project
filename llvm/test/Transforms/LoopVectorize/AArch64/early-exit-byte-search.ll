; RUN: opt -passes=loop-vectorize -mtriple=aarch64-linux-gnu -verify-each -verify-dom-info -verify-loop-info -verify-loop-lcssa -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=aarch64-linux-gnu -mattr=+sve2 -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=aarch64-linux-gnu -mattr=-neon -S %s | FileCheck %s --check-prefix=SCALAR
; SCALAR-NOT: @llvm.speculative.load

; Peel before loading an aligned tag granule. An earlier stop must bypass
; the vector load and resume at the exact scalar index.
define i64 @search(ptr noundef %src, i64 %n) {
; CHECK-LABEL: define i64 @search(
; CHECK:       [[SKIP:%.*]] = and i64 {{.*}}, 15
; CHECK:       [[ALIGNED:%.*]] = getelementptr i8, ptr {{%.*}}, i64 [[SKIP]]
; CHECK:       call i1 @llvm.can.load.speculatively.p0(ptr [[ALIGNED]], i64 16)
; CHECK:       byte.search.align:
; CHECK:       icmp eq i64 {{.*}}, [[SKIP]]
; CHECK:       byte.search.peel:
; CHECK:       load i8
; CHECK:       br i1 {{.*}}, label %byte.search.align.exit, label %byte.search.align
; CHECK:       byte.search.align.exit:
; CHECK:       [[PEELED:%.*]] = phi i64
; CHECK:       br label %byte.search.join
; CHECK:       byte.search.body:
; CHECK:       @llvm.speculative.load.v16i8.p0(ptr align 16
; CHECK:       [[MASK:%.*]] = freeze <16 x i1>
; CHECK:       @llvm.experimental.cttz.elts.i32.v16i1(<16 x i1> [[MASK]], i1 false)
; CHECK:       byte.search.join:
; CHECK:       phi i64 {{.*}}[ [[PEELED]], %byte.search.align.exit ]
; CHECK:       switch i8
entry:
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %src, i64 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [ i8 10, label %hit
                              i8 13, label %hit ]
latch:
  %next = add nuw i64 %i, 1
  %more = icmp ult i64 %next, %n
  br i1 %more, label %loop, label %exit
hit:
  ret i64 %i
exit:
  ret i64 %n
}
