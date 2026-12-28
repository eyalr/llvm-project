; RUN: opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-scev-strict -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' -S %s | FileCheck %s -DMISSING=10

; RUN: sed -e 's/i8 10, label %omit/i8 10, label %class.b/' -e 's/label %lookahead, label %class.b/label %lookahead, label %omit/' -e 's/label %both, label %class.b/label %both, label %omit/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s -DMISSING=-63
; RUN: sed -e 's/noundef //g' -e 's/label %lookahead, label %class.b/label %lookahead, label %omit/' -e 's/label %both, label %class.b/label %both, label %omit/' %s | opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -passes=loop-vectorize -S | FileCheck %s --check-prefix=UNPROFITABLE

; The two single-byte classes partition all bytes except the follower,
; which has no source recurrence. Reuse its pair mask to derive class B
; from the vector byte count, the raw class A count, and the follower count.
; Repeat the check with the trigger as the missing singleton. The version
; with both singletons missing exceeds the budget and keeps its original uses.
; CHECK-LABEL: define void @count_complement(
; CHECK: byte.scan.vector.body:
; CHECK: [[SINGLE_MASK:%.*]] = icmp eq <32 x i8> {{%.*}}, splat (i8 [[MISSING]])
; CHECK-NEXT: [[SINGLE_BITS:%.*]] = bitcast <32 x i1> [[SINGLE_MASK]] to i32
; CHECK: call i32 @llvm.ctpop.i32
; CHECK: [[SINGLE_POP:%.*]] = call i32 @llvm.ctpop.i32(i32 [[SINGLE_BITS]])
; CHECK-NEXT: [[SINGLE_SUM:%.*]] = add i32 {{%.*}}, [[SINGLE_POP]]
; CHECK: [[CLASS_POP:%.*]] = call i32 @llvm.ctpop.i32
; CHECK-NEXT: [[CLASS_SUM:%.*]] = add i32 {{%.*}}, [[CLASS_POP]]
; CHECK-NOT: @llvm.ctpop
; CHECK: byte.scan.vector.exit:
; CHECK-DAG: [[SINGLE_TOTAL:%.*]] = phi i32 [ [[SINGLE_SUM]], %byte.scan.vector.body ]
; CHECK-DAG: [[CLASS_TOTAL:%.*]] = phi i32 [ [[CLASS_SUM]], %byte.scan.vector.body ]
; CHECK: [[VECTOR_BYTES:%.*]] = trunc i64 {{%.*}} to i32
; CHECK-NEXT: [[PARTIAL:%.*]] = add i32 0, [[CLASS_TOTAL]]
; CHECK-NEXT: [[EXCLUDED:%.*]] = add i32 [[PARTIAL]], [[SINGLE_TOTAL]]
; CHECK-NEXT: sub i32 [[VECTOR_BYTES]], [[EXCLUDED]]
; CHECK: ret void
; UNPROFITABLE-LABEL: define void @count_complement(ptr %base, i64 %length, ptr %out)
; UNPROFITABLE-NOT: freeze
; UNPROFITABLE-NOT: byte.scan.vector.
; UNPROFITABLE: ret void
define void @count_complement(ptr noundef %base, i64 noundef %length, ptr %out) {
entry:
  %nonempty = icmp ne i64 %length, 0
  br i1 %nonempty, label %preheader, label %exit

preheader:
  br label %header

header:
  %index = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %a = phi i32 [ 0, %preheader ], [ %new.a, %latch ]
  %b = phi i32 [ 0, %preheader ], [ %new.b, %latch ]
  %pairs = phi i32 [ 0, %preheader ], [ %new.pairs, %latch ]
  %byte.ptr = getelementptr inbounds i8, ptr %base, i64 %index
  %byte = load i8, ptr %byte.ptr, align 1
  switch i8 %byte, label %below.8 [
    i8 0, label %class.b
    i8 -63, label %guard
    i8 10, label %omit
  ]

guard:
  %second.index = add nuw i64 %index, 1
  %available = icmp ult i64 %second.index, %length
  br i1 %available, label %lookahead, label %class.b

lookahead:
  %second.ptr = getelementptr inbounds i8, ptr %base, i64 %second.index
  %second = load i8, ptr %second.ptr, align 1
  %matched = icmp eq i8 %second, 10
  br i1 %matched, label %both, label %class.b

below.8:
  %lt8 = icmp ult i8 %byte, 8
  br i1 %lt8, label %class.a, label %below.16

below.16:
  %lt16 = icmp ult i8 %byte, 16
  br i1 %lt16, label %class.b, label %below.24

below.24:
  %lt24 = icmp ult i8 %byte, 24
  br i1 %lt24, label %class.a, label %below.32

below.32:
  %lt32 = icmp ult i8 %byte, 32
  br i1 %lt32, label %class.b, label %below.40

below.40:
  %lt40 = icmp ult i8 %byte, 40
  br i1 %lt40, label %class.a, label %below.48

below.48:
  %lt48 = icmp ult i8 %byte, 48
  br i1 %lt48, label %class.b, label %below.56

below.56:
  %lt56 = icmp ult i8 %byte, 56
  br i1 %lt56, label %class.a, label %below.64

below.64:
  %lt64 = icmp ult i8 %byte, 64
  br i1 %lt64, label %class.b, label %below.72

below.72:
  %lt72 = icmp ult i8 %byte, 72
  br i1 %lt72, label %class.a, label %below.80

below.80:
  %lt80 = icmp ult i8 %byte, 80
  br i1 %lt80, label %class.b, label %below.88

below.88:
  %lt88 = icmp ult i8 %byte, 88
  br i1 %lt88, label %class.a, label %class.b

class.a:
  %inc.a = add i32 %a, 1
  br label %latch

class.b:
  %inc.b = add i32 %b, 1
  br label %latch

both:
  %inc.pairs = add i32 %pairs, 1
  br label %latch

omit:
  br label %latch

latch:
  %new.a = phi i32 [ %inc.a, %class.a ], [ %a, %class.b ], [ %a, %both ], [ %a, %omit ]
  %new.b = phi i32 [ %b, %class.a ], [ %inc.b, %class.b ], [ %b, %both ], [ %b, %omit ]
  %new.pairs = phi i32 [ %pairs, %class.a ], [ %pairs, %class.b ], [ %inc.pairs, %both ], [ %pairs, %omit ]
  %last = phi i64 [ %index, %class.a ], [ %index, %class.b ], [ %second.index, %both ], [ %index, %omit ]
  %next = add nuw i64 %last, 1
  %more = icmp ult i64 %next, %length
  br i1 %more, label %header, label %done

done:
  %end.a = phi i32 [ %new.a, %latch ]
  %end.b = phi i32 [ %new.b, %latch ]
  %end.pairs = phi i32 [ %new.pairs, %latch ]
  br label %exit

exit:
  %result.a = phi i32 [ 0, %entry ], [ %end.a, %done ]
  %result.b = phi i32 [ 0, %entry ], [ %end.b, %done ]
  %result.pairs = phi i32 [ 0, %entry ], [ %end.pairs, %done ]
  %out.b = getelementptr i32, ptr %out, i64 1
  %out.pairs = getelementptr i32, ptr %out, i64 2
  store i32 %result.a, ptr %out, align 4
  store i32 %result.b, ptr %out.b, align 4
  store i32 %result.pairs, ptr %out.pairs, align 4
  ret void
}
