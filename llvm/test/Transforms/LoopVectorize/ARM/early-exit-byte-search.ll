; RUN: opt -passes=loop-vectorize -mtriple=armv7-linux-gnueabihf -mattr=+neon -verify-each -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=armv7-linux-gnueabihf -mattr=-neon -S %s | FileCheck %s --check-prefix=SCALAR
; SCALAR-NOT: @llvm.speculative.load

; Rank matches in reverse lane order. The maximum is zero when no byte
; matches, and subtracting it from the width gives the first index.
define i32 @known(ptr noundef dereferenceable(67) %src, i32 %n) {
; CHECK-LABEL: define i32 @known(
; CHECK:       @llvm.umin.i32(i32 67,
; CHECK:       @llvm.speculative.load.v16i8.p0
; CHECK:       select <16 x i1> {{.*}}, <16 x i8> <i8 16, i8 15, {{.*}}i8 1>, <16 x i8> zeroinitializer
; CHECK:       call i8 @llvm.vector.reduce.umax.v16i8
; CHECK:       sub i8 16,
entry:
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %loop
loop:
  %i = phi i32 [ 0, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %src, i32 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [ i8 10, label %hit
                              i8 13, label %hit ]
latch:
  %next = add nuw i32 %i, 1
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %exit
hit:
  ret i32 %i
exit:
  ret i32 %n
}

define i32 @unknown(ptr noundef %src, i32 %n) {
; CHECK-LABEL: define i32 @unknown(
; CHECK-NOT:   byte.search
; CHECK:       ret i32
entry:
  %empty = icmp eq i32 %n, 0
  br i1 %empty, label %exit, label %loop
loop:
  %i = phi i32 [ 0, %entry ], [ %next, %latch ]
  %p = getelementptr inbounds i8, ptr %src, i32 %i
  %c = load i8, ptr %p
  switch i8 %c, label %latch [ i8 10, label %hit
                              i8 13, label %hit ]
latch:
  %next = add nuw i32 %i, 1
  %more = icmp ult i32 %next, %n
  br i1 %more, label %loop, label %exit
hit:
  ret i32 %i
exit:
  ret i32 %n
}
