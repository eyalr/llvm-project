; RUN: opt -mtriple=x86_64-unknown-linux-gnu -mcpu=haswell -verify-scev-strict -passes='require<scalar-evolution>,loop-vectorize,verify<domtree>,verify<loops>,verify<scalar-evolution>,verify' -S %s | FileCheck %s

; Three overlapping classes cover every byte. No byte can pad the loads
; without altering a materialized mask, so the vector prefix uses 32 bytes.
; CHECK-LABEL: define i32 @count_no_padding(
; CHECK: preheader:
; CHECK-NEXT: [[GO:%.*]] = icmp sgt i64 %length, 32
; CHECK-NEXT: br i1 [[GO]], label %byte.scan.vector.ph, label %byte.scan.scalar.ph
; CHECK: byte.scan.vector.body:
; CHECK: load <32 x i8>
; CHECK-NOT: byte.scan.vector.load.
; CHECK: ret i32
define i32 @count_no_padding(ptr noundef %base, i64 noundef %length) {
entry:
  %has.bytes = icmp ne i64 %length, 0
  br i1 %has.bytes, label %preheader, label %exit

preheader:
  br label %header

header:
  %index = phi i64 [ 0, %preheader ], [ %next, %latch ]
  %a = phi i32 [ 0, %preheader ], [ %new.a, %latch ]
  %b = phi i32 [ 0, %preheader ], [ %new.b, %latch ]
  %c = phi i32 [ 0, %preheader ], [ %new.c, %latch ]
  %current.ptr = getelementptr inbounds i8, ptr %base, i64 %index
  %current = load i8, ptr %current.ptr, align 1
  switch i8 %current, label %classify [ i8 -63, label %guard
                                       i8 0, label %only.a ]

guard:
  %second.index = add nuw i64 %index, 1
  %have.second = icmp ult i64 %second.index, %length
  br i1 %have.second, label %lookahead, label %only.c

lookahead:
  %second.ptr = getelementptr inbounds i8, ptr %base, i64 %second.index
  %second = load i8, ptr %second.ptr, align 1
  %matched = icmp eq i8 %second, 0
  br i1 %matched, label %paired, label %only.c

classify:
  %below.80 = icmp ult i8 %current, 80
  br i1 %below.80, label %only.a, label %classify.96

classify.96:
  %below.96 = icmp ult i8 %current, 96
  br i1 %below.96, label %both.ab, label %classify.160

classify.160:
  %below.160 = icmp ult i8 %current, -96
  br i1 %below.160, label %only.b, label %classify.176

classify.176:
  %below.176 = icmp ult i8 %current, -80
  br i1 %below.176, label %both.bc, label %only.c

only.a:
  %inc.only.a.a = add i32 %a, 1
  br label %latch

both.ab:
  %inc.both.ab.a = add i32 %a, 1
  %inc.both.ab.b = add i32 %b, 1
  br label %latch

only.b:
  %inc.only.b.b = add i32 %b, 1
  br label %latch

both.bc:
  %inc.both.bc.b = add i32 %b, 1
  %inc.both.bc.c = add i32 %c, 1
  br label %latch

only.c:
  %inc.only.c.c = add i32 %c, 1
  br label %latch

paired:
  br label %latch

latch:
  %new.a = phi i32 [ %inc.only.a.a, %only.a ], [ %inc.both.ab.a, %both.ab ], [ %a, %only.b ], [ %a, %both.bc ], [ %a, %only.c ], [ %a, %paired ]
  %new.b = phi i32 [ %b, %only.a ], [ %inc.both.ab.b, %both.ab ], [ %inc.only.b.b, %only.b ], [ %inc.both.bc.b, %both.bc ], [ %b, %only.c ], [ %b, %paired ]
  %new.c = phi i32 [ %c, %only.a ], [ %c, %both.ab ], [ %c, %only.b ], [ %inc.both.bc.c, %both.bc ], [ %inc.only.c.c, %only.c ], [ %c, %paired ]
  %last = phi i64 [ %index, %only.a ], [ %index, %both.ab ], [ %index, %only.b ], [ %index, %both.bc ], [ %index, %only.c ], [ %second.index, %paired ]
  %next = add nuw i64 %last, 1
  %more = icmp ult i64 %next, %length
  br i1 %more, label %header, label %scanned

scanned:
  %end.a = phi i32 [ %new.a, %latch ]
  %end.b = phi i32 [ %new.b, %latch ]
  %end.c = phi i32 [ %new.c, %latch ]
  %tmp = add i32 %end.a, %end.b
  %result = xor i32 %tmp, %end.c
  br label %exit

exit:
  %count = phi i32 [ 0, %entry ], [ %result, %scanned ]
  ret i32 %count
}
