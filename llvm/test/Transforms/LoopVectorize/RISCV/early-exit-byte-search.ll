; RUN: opt -passes=loop-vectorize -mtriple=riscv32-linux-gnu -mattr=+v -verify-each -S %s | FileCheck %s --check-prefix=RV32
; RUN: opt -passes=loop-vectorize -mtriple=riscv64-linux-gnu -mattr=+v,+zvl256b -verify-each -S %s | FileCheck %s --check-prefix=RV64
; RUN: opt -passes=loop-vectorize -mtriple=riscv64-linux-gnu -mattr=-v -S %s | FileCheck %s --check-prefix=SCALAR
; RUN: opt -passes=loop-vectorize -mtriple=riscv32-unknown-elf -mattr=+v -S %s | FileCheck %s --check-prefix=SCALAR
; SCALAR-NOT: @llvm.speculative.load

define i32 @find32(ptr noundef %src, i32 %n) {
; RV32-LABEL: define i32 @find32(
; RV32:       and i32 {{.*}}, 4095
; RV32:       call i32 @llvm.umin.i32
; RV32:       @llvm.speculative.load.v16i8.p0
; RV32:       @llvm.experimental.cttz.elts.i32.v16i1
; RV32:       phi i32
; RV64-LABEL: define i32 @find32(
; RV64-NOT:   byte.search
; RV64:       ret i32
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

define i64 @find64(ptr noundef %src, i64 %n) {
; RV64-LABEL: define i64 @find64(
; RV64:       and i64 {{.*}}, 4095
; RV64:       @llvm.speculative.load.v32i8.p0
; RV64:       @llvm.experimental.cttz.elts.i32.v32i1
; RV32-LABEL: define i64 @find64(
; RV32-NOT:   byte.search
; RV32:       ret i64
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
