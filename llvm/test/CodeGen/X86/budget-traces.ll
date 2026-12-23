; RUN: llc -mtriple=x86_64 -O3 -verify-machineinstrs %s -o - | FileCheck %s --check-prefix=BASE
; RUN: llc -mtriple=x86_64 -O3 -verify-machineinstrs -budget-traces -budget-trace-function=other %s -o - | FileCheck %s --check-prefix=BASE
; RUN: llc -mtriple=x86_64 -O3 -verify-machineinstrs -budget-traces -budget-trace-function=sample1 %s -o - | FileCheck %s --check-prefix=PACK
; RUN: sed 's/ !prof !2 {/ {/' %s | llc -mtriple=x86_64 -O3 -verify-machineinstrs -budget-traces -o - | FileCheck %s --check-prefix=BASE

; Move the chain containing b5 and b6 before b1 without breaking its fallthrough.
; BASE-LABEL: sample1:
; BASE: movl $1, %edi
; BASE: movl $5, %edi
; PACK-LABEL: sample1:
; PACK: movl $5, %edi
; PACK-NEXT: callq
; PACK-NOT: jmp
; PACK: movl $6, %edi
; PACK: movl $1, %edi

declare void @work(i32)
define void @sample1(i32 %x) !prof !2 {
  switch i32 %x, label %b0 [
    i32 1, label %b1
    i32 2, label %b2
    i32 3, label %b3
    i32 4, label %b4
    i32 5, label %b5
    i32 6, label %b6
    i32 7, label %b7
    i32 8, label %b8
    i32 9, label %b9
  ], !prof !3
b0:
  call void @work(i32 0)
  br label %exit
b1:
  call void @work(i32 1)
  br label %b7
b2:
  call void @work(i32 2)
  br label %b7
b3:
  call void @work(i32 3)
  br label %b8
b4:
  call void @work(i32 4)
  br label %exit
b5:
  call void @work(i32 5)
  br label %b6
b6:
  call void @work(i32 6)
  br label %b9
b7:
  call void @work(i32 7)
  br label %b9
b8:
  call void @work(i32 8)
  br label %b9
b9:
  call void @work(i32 9)
  br label %exit
exit:
  ret void
}
!2 = !{!"function_entry_count", i64 3922}
!3 = !{!"branch_weights", i32 154, i32 634, i32 92, i32 332, i32 878, i32 283, i32 362, i32 204, i32 435, i32 548}
