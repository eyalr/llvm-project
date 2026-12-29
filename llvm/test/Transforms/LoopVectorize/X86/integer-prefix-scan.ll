; RUN: opt -passes='loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>' -verify-loop-lcssa -mtriple=x86_64-unknown-linux -mcpu=haswell -S %s | FileCheck %s
; RUN: opt -passes=loop-vectorize -mtriple=x86_64-unknown-linux -mattr=-sse,-sse2,-avx -S %s | FileCheck %s --check-prefix=SCALAR
; SCALAR-NOT: prefix.scan.body
; SCALAR: ret void
; SCALAR-NOT: prefix.scan.body

; Regrouping a signed recurrence must not transfer its overflow flags to
; intermediate sums. Retain both the nonzero seed and the final result.
define i32 @inclusive(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @inclusive(
; CHECK:       icmp uge i64 {{.*}}, 4
; CHECK:       prefix.scan.body:
; CHECK:       [[CARRY:%.*]] = phi <4 x i32>
; CHECK:       [[DATA:%.*]] = load <4 x i32>
; CHECK:       [[L1:%.*]] = shufflevector <4 x i32> zeroinitializer, <4 x i32> [[DATA]], <4 x i32> <i32 3, i32 4, i32 5, i32 6>
; CHECK:       [[P1:%.*]] = add <4 x i32> [[DATA]], [[L1]]
; CHECK:       [[L2:%.*]] = shufflevector <4 x i32> zeroinitializer, <4 x i32> [[P1]], <4 x i32> <i32 2, i32 3, i32 4, i32 5>
; CHECK:       [[P2:%.*]] = add <4 x i32> [[P1]], [[L2]]
; CHECK:       [[OUT:%.*]] = add <4 x i32> [[P2]], [[CARRY]]
; CHECK:       [[LAST:%.*]] = shufflevector <4 x i32> [[P2]], <4 x i32> poison, <4 x i32> <i32 3, i32 3, i32 3, i32 3>
; CHECK:       [[NEXT:%.*]] = add <4 x i32> [[CARRY]], [[LAST]]
; CHECK:       store <4 x i32> [[OUT]]
; CHECK:       prefix.scan.exit:
; CHECK:       [[FINAL:%.*]] = extractelement <4 x i32>
; CHECK:       br i1 {{.*}}, label %exit, label %prefix.scan.scalar.ph
; CHECK:       prefix.scan.scalar.ph:
; CHECK:       phi i32 [ %seed, %entry ]
; CHECK:       add nsw i32
; CHECK:       phi i32 {{.*}}[ [[FINAL]], %prefix.scan.exit ]
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

; In-place exclusive offsets, with the input read before the store.
define void @exclusive(ptr %a, i64 %n) {
; CHECK-LABEL: define void @exclusive(
; CHECK-NOT:   ptrtoaddr
; CHECK:       prefix.scan.body:
; CHECK:       load <4 x i32>
; CHECK:       [[LOCAL:%.*]] = add <4 x i32> %prefix.scan.partial,
; CHECK:       shufflevector <4 x i32> zeroinitializer, <4 x i32> [[LOCAL]]
; CHECK:       store <4 x i32>
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %a, i64 %i
  %x = load i32, ptr %p
  store i32 %sum, ptr %p
  %next = add i32 %sum, %x
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret void
}

; Previous output in memory. Dependences shorter than a block need the
; original scalar order, including for partially overlapping words.
define void @previous(ptr %a, ptr %b, i64 %n) {
; CHECK-LABEL: define void @previous(
; CHECK:       sub i64
; CHECK:       icmp uge i64 {{.*}}, 16
; CHECK:       prefix.scan.ph:
; CHECK:       getelementptr i8, ptr {{.*}}, i64 -4
; CHECK:       load i32
; CHECK:       prefix.scan.body:
; CHECK:       [[SUM:%.*]] = add <4 x i32> {{.*}}, %prefix.scan.carry
; CHECK:       %prefix.scan.next.carry = shufflevector <4 x i32> [[SUM]], <4 x i32> poison, <4 x i32> <i32 3, i32 3, i32 3, i32 3>
; CHECK:       store <4 x i32> [[SUM]]
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %p = getelementptr inbounds i32, ptr %a, i64 %i
  %q = getelementptr i32, ptr %b, i64 %i
  %prev = getelementptr i8, ptr %q, i64 -4
  %x = load i32, ptr %p
  %y = load i32, ptr %prev
  %sum = add i32 %x, %y
  store i32 %sum, ptr %q
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret void
}

; No scan for non-add recurrences, atomic or volatile accesses, non-unit
; strides, disabled loops or tiny fixed trip counts.

define i32 @multiply(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @multiply(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = mul i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

define i32 @volatile_load(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @volatile_load(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load volatile i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

define i32 @atomic_store(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @atomic_store(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store atomic i32 %next, ptr %q unordered, align 4
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

define i32 @stride(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @stride(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %twice = shl i64 %i, 1
  %p = getelementptr inbounds i32, ptr %src, i64 %twice
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

define i32 @disabled(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @disabled(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop, !llvm.loop !0
exit:
  ret i32 %next
}

define i32 @small(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @small(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, 2
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

define i32 @size(ptr noalias %src, ptr noalias %dst, i64 %n, i32 %seed) optsize {
; CHECK-LABEL: define i32 @size(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %src, i64 %i
  %q = getelementptr inbounds i32, ptr %dst, i64 %i
  %x = load i32, ptr %p, align 1
  %next = add nsw i32 %x, %sum
  store i32 %next, ptr %q, align 1
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}


; Two-lane in-place scans cost more than unrolled scalar code on x86.
define i64 @inplace64(ptr %a, i64 %n) {
; CHECK-LABEL: define i64 @inplace64(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i64
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  store i64 %next, ptr %p
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %next
}

; Returning the penultimate sum requires a scalar iteration, even for
; a trip count divisible by the vector width.
define i32 @penultimate(ptr %a, i64 %n) {
; CHECK-LABEL: define i32 @penultimate(
; CHECK:       prefix.scan.body:
; CHECK:       prefix.scan.exit:
; CHECK-NOT:   br i1
; CHECK:       br label %prefix.scan.scalar.ph
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %a, i64 %i
  %x = load i32, ptr %p
  %next = add i32 %sum, %x
  store i32 %next, ptr %p
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %sum
}

; An uncertain overlap is too expensive for the two-lane x86 path.
define i64 @may_alias64(ptr %a, ptr %b, i64 %n) {
; CHECK-LABEL: define i64 @may_alias64(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i64
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  %q = getelementptr inbounds i64, ptr %b, i64 %i
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  store i64 %next, ptr %q
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %next
}

; Scalar iteration i writes the input read at i+2. The ordinary loop
; vectorizer may preserve store-before-load order, but a prefix scan
; cannot move this load ahead of the store.
define i8 @store_two_ahead(ptr %a, i64 %n, i8 %seed) {
; CHECK-LABEL: define i8 @store_two_ahead(
; CHECK-NOT:   prefix.scan.body
; CHECK:       store i8
; CHECK:       load i8
; CHECK:       ret i8
entry:
  %b = getelementptr inbounds i8, ptr %a, i64 2
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i8 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i8, ptr %a, i64 %i
  %q = getelementptr inbounds i8, ptr %b, i64 %i
  store i8 %sum, ptr %q, align 1
  %x = load i8, ptr %p, align 1
  %next = add i8 %sum, %x
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i8 %next
}

; A pointer loaded before the allocation cannot point into the new
; output, even though its address escapes before the first iteration.
declare noalias ptr @allocate(i64)

define void @fresh_output(ptr %input, ptr %result, i64 %n) {
; CHECK-LABEL: define void @fresh_output(
; CHECK-NOT:   ptrtoaddr
; CHECK:       prefix.scan.body:
; CHECK:       load <2 x i64>
; CHECK:       store <2 x i64>
; CHECK:       ret void
entry:
  %a = load ptr, ptr %input
  %b = call noalias ptr @allocate(i64 %n)
  store ptr %b, ptr %result
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  %q = getelementptr inbounds i64, ptr %b, i64 %i
  store i64 %sum, ptr %q
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret void
}

; After the pointer escapes, loading through %input may read it back.
define void @escaped_output(ptr %input, ptr %result, i64 %n) {
; CHECK-LABEL: define void @escaped_output(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret void
entry:
  %b = call noalias ptr @allocate(i64 %n)
  store ptr %b, ptr %result
  %a = load ptr, ptr %input
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  %q = getelementptr inbounds i64, ptr %b, i64 %i
  store i64 %sum, ptr %q
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret void
}

; Four disjoint i64 inputs amortize the cross-lane shuffle on AVX2.
define i64 @disjoint64(ptr noalias %a, ptr noalias %b, i64 %n) {
; CHECK-LABEL: define i64 @disjoint64(
; CHECK:       prefix.scan.body:
; CHECK:       load <4 x i64>
; CHECK:       add <4 x i64>
; CHECK:       store <4 x i64>
; CHECK:       ret i64
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i64 [ 0, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i64, ptr %a, i64 %i
  %q = getelementptr inbounds i64, ptr %b, i64 %i
  %x = load i64, ptr %p
  %next = add i64 %sum, %x
  store i64 %next, ptr %q
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i64 %next
}

; Keep a variable-length in-place scan scalar when the caller supplies
; the seed and consumes the final carry.
define i32 @inplace_seeded(ptr %a, i64 %n, i32 %seed) {
; CHECK-LABEL: define i32 @inplace_seeded(
; CHECK-NOT:   prefix.scan.body
; CHECK:       ret i32
entry:
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %sum = phi i32 [ %seed, %entry ], [ %next, %loop ]
  %p = getelementptr inbounds i32, ptr %a, i64 %i
  %x = load i32, ptr %p
  %next = add i32 %sum, %x
  store i32 %next, ptr %p
  %inc = add nuw i64 %i, 1
  %done = icmp eq i64 %inc, %n
  br i1 %done, label %exit, label %loop
exit:
  ret i32 %next
}

!0 = distinct !{!0, !1}
!1 = !{!"llvm.loop.vectorize.disable"}
