; RUN: opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-scev-strict -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' -S %s | FileCheck %s
; RUN: sed 's/add i32 %acc.pair, 1/add nuw i32 %acc.pair, 1/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR
; RUN: sed 's/icmp eq i8 %next.byte, 43/icmp eq i8 %next.byte, -109/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR
; RUN: sed 's/br i1 %have.second, label %lookahead, label %count.other/br label %lookahead/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR
; RUN: sed 's/\[ %acc.copy, %count.other \]/[ %other, %count.other ]/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR
; RUN: sed 's/ptr noundef %base, i64 noundef %length/ptr %base, i64 %length/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-scev-strict -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' -S | FileCheck %s --check-prefix=FROZEN
; RUN: sed 's/ptr noundef %base, i64 noundef %length/ptr %base, i64 noundef %length/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=ONLY-BASE
; RUN: sed 's/ptr noundef %base, i64 noundef %length/ptr noundef %base, i64 %length/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=ONLY-LENGTH
; RUN: sed 's/noundef //g' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=x86-64 -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR
; RUN: sed -e 's/noundef //g' -e 's/load i8, ptr %next.byte.ptr/load volatile i8, ptr %next.byte.ptr/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR
; RUN: sed -e 's/noundef //g' -e 's/!llvm.loop !0$/!llvm.loop !1/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=SCALAR

; Narrow vector chunks are padded on the low end. This keeps the last
; actual byte in lane 31 so a trailing trigger can be replayed in the tail.
; CHECK-LABEL: define i32 @count_short_bytes(
; CHECK: preheader:
; CHECK-NEXT: [[VECTORIZE:%.*]] = icmp sgt i64 %length, 8
; CHECK-NEXT: br i1 [[VECTORIZE]], label %byte.scan.vector.entry, label %byte.scan.scalar.ph
; CHECK: byte.scan.vector.ph:
; CHECK: %byte.scan.first.index = phi i64 [ 0, %byte.scan.vector.load.full ], [ -24, %byte.scan.vector.load.eight ], [ -16, %byte.scan.vector.load.sixteen ]
; CHECK: byte.scan.vector.body:
; CHECK: %byte.scan.carry = phi i32 [ 0, %byte.scan.vector.ph ], [ %byte.scan.last, %byte.scan.vector.latch ]
; CHECK: %byte.scan.last = lshr i32 {{%.*}}, 31
; CHECK: or i32 {{%.*}}, %byte.scan.carry
; CHECK: call i32 @llvm.ctpop.i32(
; CHECK: byte.scan.vector.exit:
; CHECK: %byte.scan.last.lcssa = phi i32 [ %byte.scan.last, %byte.scan.vector.body ]
; CHECK: [[REPLAY:%.*]] = zext i32 %byte.scan.last.lcssa to i64
; CHECK-NEXT: [[RESUME:%.*]] = sub i64 {{%.*}}, [[REPLAY]]
; CHECK: byte.scan.vector.entry:
; CHECK-NEXT: [[FULL:%.*]] = icmp ugt i64 %length, 32
; CHECK-NEXT: br i1 [[FULL]], label %byte.scan.vector.load.full, label %byte.scan.vector.partial
; CHECK: byte.scan.vector.partial:
; CHECK-NEXT: [[SIXTEEN:%.*]] = icmp ugt i64 %length, 16
; CHECK-NEXT: br i1 [[SIXTEEN]], label %byte.scan.vector.load.sixteen, label %byte.scan.vector.load.eight
; CHECK: byte.scan.vector.load.full:
; CHECK-NEXT: {{%.*}} = load <32 x i8>, ptr %base, align 1
; CHECK: byte.scan.vector.load.eight:
; CHECK-NEXT: [[EIGHT_BYTES:%.*]] = load <8 x i8>, ptr %base, align 1
; CHECK-NEXT: shufflevector <8 x i8> zeroinitializer, <8 x i8> [[EIGHT_BYTES]],
; CHECK: byte.scan.vector.load.sixteen:
; CHECK-NEXT: [[SIXTEEN_BYTES:%.*]] = load <16 x i8>, ptr %base, align 1
; CHECK-NEXT: shufflevector <16 x i8> zeroinitializer, <16 x i8> [[SIXTEEN_BYTES]],
; CHECK: byte.scan.scalar.ph:
; CHECK-NEXT: %byte.scan.resume = phi i64 [ 0, %preheader ], [ [[RESUME]], %byte.scan.vector.exit ]
; CHECK: switch i8
; Freeze only in the preheader. The zero-length branch must keep its
; original operand, and all vector loads and scalar-tail uses share the
; selected base and length.
; FROZEN-LABEL: define i32 @count_short_bytes(
; FROZEN: entry:
; FROZEN-NEXT: %has.bytes = icmp ne i64 %length, 0
; FROZEN-NEXT: br i1 %has.bytes, label %preheader, label %exit
; FROZEN: preheader:
; FROZEN-DAG: [[BASE:%.*]] = freeze ptr %base
; FROZEN-DAG: [[LENGTH:%.*]] = freeze i64 %length
; FROZEN: icmp sgt i64 [[LENGTH]], 8
; FROZEN: icmp ult i64 {{%.*}}, [[LENGTH]]
; FROZEN: icmp ugt i64 [[LENGTH]], 32
; FROZEN: icmp ugt i64 [[LENGTH]], 16
; FROZEN: load <32 x i8>, ptr [[BASE]], align 1
; FROZEN: load <8 x i8>, ptr [[BASE]], align 1
; FROZEN: load <16 x i8>, ptr [[BASE]], align 1
; FROZEN: getelementptr i8, ptr [[BASE]], i64
; FROZEN: header:
; FROZEN: %current.ptr = getelementptr inbounds i8, ptr [[BASE]], i64 %index
; FROZEN: %have.second = icmp ult i64 %next.byte.index, [[LENGTH]]
; FROZEN: %next.byte.ptr = getelementptr inbounds i8, ptr [[BASE]], i64 %next.byte.index
; FROZEN: %more = icmp ult i64 %next, [[LENGTH]]

; ONLY-BASE-LABEL: define i32 @count_short_bytes(
; ONLY-BASE: preheader:
; ONLY-BASE-NEXT: freeze ptr %base
; ONLY-BASE-NEXT: icmp sgt i64 %length, 8

; ONLY-LENGTH-LABEL: define i32 @count_short_bytes(
; ONLY-LENGTH: preheader:
; ONLY-LENGTH-NEXT: [[LENGTH:%.*]] = freeze i64 %length
; ONLY-LENGTH-NEXT: icmp sgt i64 [[LENGTH]], 8
; ONLY-LENGTH: load <32 x i8>, ptr %base, align 1

; SCALAR-LABEL: define i32 @count_short_bytes(
; SCALAR-NOT: freeze
; SCALAR-NOT: byte.scan.vector.
; SCALAR: ret i32
define i32 @count_short_bytes(ptr noundef %base, i64 noundef %length) {
entry:
  %has.bytes = icmp ne i64 %length, 0
  br i1 %has.bytes, label %preheader, label %exit

preheader:
  br label %header

header:
  %index = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %acc.pair = phi i32 [ 0, %preheader ], [ %new.pair, %latch ]
  %single = phi i32 [ 0, %preheader ], [ %new.single, %latch ]
  %acc.copy = phi i32 [ 0, %preheader ], [ %new.single.copy, %latch ]
  %other = phi i32 [ 0, %preheader ], [ %new.other, %latch ]
  %current.ptr = getelementptr inbounds i8, ptr %base, i64 %index
  %current = load i8, ptr %current.ptr, align 1
  switch i8 %current, label %count.other [
    i8 -109, label %guard
    i8 43, label %count.single
  ]

guard:
  %next.byte.index = add nuw i64 %index, 1
  %have.second = icmp ult i64 %next.byte.index, %length
  br i1 %have.second, label %lookahead, label %count.other

lookahead:
  %next.byte.ptr = getelementptr inbounds i8, ptr %base, i64 %next.byte.index
  %next.byte = load i8, ptr %next.byte.ptr, align 1
  %matched = icmp eq i8 %next.byte, 43
  br i1 %matched, label %count.pair, label %count.other

count.pair:
  %inc.pair = add i32 %acc.pair, 1
  br label %latch

count.single:
  %inc.single = add i32 %single, 1
  br label %latch

count.other:
  %inc.other = add i32 %other, 1
  br label %latch

latch:
  %new.pair = phi i32 [ %inc.pair, %count.pair ], [ %acc.pair, %count.single ], [ %acc.pair, %count.other ]
  %new.single = phi i32 [ %single, %count.pair ], [ %inc.single, %count.single ], [ %single, %count.other ]
  %new.single.copy = phi i32 [ %acc.copy, %count.pair ], [ %inc.single, %count.single ], [ %acc.copy, %count.other ]
  %new.other = phi i32 [ %other, %count.pair ], [ %other, %count.single ], [ %inc.other, %count.other ]
  %last = phi i64 [ %next.byte.index, %count.pair ], [ %index, %count.single ], [ %index, %count.other ]
  %next = add nuw i64 %last, 1
  %more = icmp ult i64 %next, %length
  br i1 %more, label %header, label %scanned, !llvm.loop !0

scanned:
  %end.pair = phi i32 [ %new.pair, %latch ]
  %end.single = phi i32 [ %new.single, %latch ]
  %end.single.copy = phi i32 [ %new.single.copy, %latch ]
  %end.other = phi i32 [ %new.other, %latch ]
  %result.1 = add i32 %end.pair, %end.single
  %result.2 = xor i32 %end.single.copy, %end.other
  %result = xor i32 %result.1, %result.2
  br label %exit

exit:
  %count = phi i32 [ 0, %entry ], [ %result, %scanned ]
  ret i32 %count
}

!0 = distinct !{!0, !2}
!2 = !{!"llvm.loop.mustprogress"}
!1 = distinct !{!1, !2, !3}
!3 = !{!"llvm.loop.vectorize.disable"}
