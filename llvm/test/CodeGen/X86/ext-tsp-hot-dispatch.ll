; RUN: llc -mtriple=x86_64 -O3 %s -o %t.base
; RUN: llc -mtriple=x86_64 -O3 -enable-ext-tsp-block-placement %s -o %t.ext
; RUN: llc -mtriple=x86_64 -O3 -ext-tsp-hot-dispatch %s -o %t.dispatch
; RUN: diff %t.ext %t.dispatch
; RUN: not diff %t.base %t.dispatch
; RUN: llc -mtriple=x86_64 -O3 -ext-tsp-hot-dispatch -ext-tsp-block-placement-max-blocks=32 %s -o %t.limit
; RUN: diff %t.base %t.limit
; RUN: sed 's/ !prof !0 {/ {/' %s > %t.noprof.ll
; RUN: llc -mtriple=x86_64 -O3 %t.noprof.ll -o %t.a
; RUN: llc -mtriple=x86_64 -O3 -ext-tsp-hot-dispatch %t.noprof.ll -o %t.b
; RUN: diff %t.a %t.b
;
; A hot switch inside a loop should select the same layout as explicit
; ExtTSP. Keep the existing block limit and require a function profile.

declare void @consume(i32)

define void @run(ptr %p, i64 %n) !prof !0 {
entry:
  br label %loop
loop:
  %i = phi i64 [0, %entry], [%next, %latch]
  %a = getelementptr i32, ptr %p, i64 %i
  %x = load i32, ptr %a
  switch i32 %x, label %latch [
    i32 0, label %a0
    i32 1, label %a1
    i32 2, label %a2
    i32 3, label %a3
    i32 4, label %a4
    i32 5, label %a5
    i32 6, label %a6
    i32 7, label %a7
    i32 8, label %a8
    i32 9, label %a9
    i32 10, label %a10
    i32 11, label %a11
    i32 12, label %a12
    i32 13, label %a13
    i32 14, label %a14
    i32 15, label %a15
    i32 16, label %a16
    i32 17, label %a17
    i32 18, label %a18
    i32 19, label %a19
    i32 20, label %a20
    i32 21, label %a21
    i32 22, label %a22
    i32 23, label %a23
    i32 24, label %a24
    i32 25, label %a25
    i32 26, label %a26
    i32 27, label %a27
    i32 28, label %a28
    i32 29, label %a29
    i32 30, label %a30
    i32 31, label %a31
    i32 32, label %a32
    i32 33, label %a33
    i32 34, label %a34
    i32 35, label %a35
    i32 36, label %a36
    i32 37, label %a37
    i32 38, label %a38
    i32 39, label %a39
    i32 40, label %a40
    i32 41, label %a41
    i32 42, label %a42
    i32 43, label %a43
    i32 44, label %a44
    i32 45, label %a45
    i32 46, label %a46
    i32 47, label %a47
    i32 48, label %a48
    i32 49, label %a49
    i32 50, label %a50
    i32 51, label %a51
    i32 52, label %a52
    i32 53, label %a53
    i32 54, label %a54
    i32 55, label %a55
    i32 56, label %a56
    i32 57, label %a57
    i32 58, label %a58
    i32 59, label %a59
    i32 60, label %a60
    i32 61, label %a61
    i32 62, label %a62
    i32 63, label %a63
  ], !prof !2
a0:
  call void @consume(i32 0)
  br label %latch
a1:
  call void @consume(i32 1)
  br label %latch
a2:
  call void @consume(i32 2)
  br label %latch
a3:
  call void @consume(i32 3)
  br label %latch
a4:
  call void @consume(i32 4)
  br label %latch
a5:
  call void @consume(i32 5)
  br label %latch
a6:
  call void @consume(i32 6)
  br label %latch
a7:
  call void @consume(i32 7)
  br label %latch
a8:
  call void @consume(i32 8)
  br label %latch
a9:
  call void @consume(i32 9)
  br label %latch
a10:
  call void @consume(i32 10)
  br label %latch
a11:
  call void @consume(i32 11)
  br label %latch
a12:
  call void @consume(i32 12)
  br label %latch
a13:
  call void @consume(i32 13)
  br label %latch
a14:
  call void @consume(i32 14)
  br label %latch
a15:
  call void @consume(i32 15)
  br label %latch
a16:
  call void @consume(i32 16)
  br label %latch
a17:
  call void @consume(i32 17)
  br label %latch
a18:
  call void @consume(i32 18)
  br label %latch
a19:
  call void @consume(i32 19)
  br label %latch
a20:
  call void @consume(i32 20)
  br label %latch
a21:
  call void @consume(i32 21)
  br label %latch
a22:
  call void @consume(i32 22)
  br label %latch
a23:
  call void @consume(i32 23)
  br label %latch
a24:
  call void @consume(i32 24)
  br label %latch
a25:
  call void @consume(i32 25)
  br label %latch
a26:
  call void @consume(i32 26)
  br label %latch
a27:
  call void @consume(i32 27)
  br label %latch
a28:
  call void @consume(i32 28)
  br label %latch
a29:
  call void @consume(i32 29)
  br label %latch
a30:
  call void @consume(i32 30)
  br label %latch
a31:
  call void @consume(i32 31)
  br label %latch
a32:
  call void @consume(i32 32)
  br label %latch
a33:
  call void @consume(i32 33)
  br label %latch
a34:
  call void @consume(i32 34)
  br label %latch
a35:
  call void @consume(i32 35)
  br label %latch
a36:
  call void @consume(i32 36)
  br label %latch
a37:
  call void @consume(i32 37)
  br label %latch
a38:
  call void @consume(i32 38)
  br label %latch
a39:
  call void @consume(i32 39)
  br label %latch
a40:
  call void @consume(i32 40)
  br label %latch
a41:
  call void @consume(i32 41)
  br label %latch
a42:
  call void @consume(i32 42)
  br label %latch
a43:
  call void @consume(i32 43)
  br label %latch
a44:
  call void @consume(i32 44)
  br label %latch
a45:
  call void @consume(i32 45)
  br label %latch
a46:
  call void @consume(i32 46)
  br label %latch
a47:
  call void @consume(i32 47)
  br label %latch
a48:
  call void @consume(i32 48)
  br label %latch
a49:
  call void @consume(i32 49)
  br label %latch
a50:
  call void @consume(i32 50)
  br label %latch
a51:
  call void @consume(i32 51)
  br label %latch
a52:
  call void @consume(i32 52)
  br label %latch
a53:
  call void @consume(i32 53)
  br label %latch
a54:
  call void @consume(i32 54)
  br label %latch
a55:
  call void @consume(i32 55)
  br label %latch
a56:
  call void @consume(i32 56)
  br label %latch
a57:
  call void @consume(i32 57)
  br label %latch
a58:
  call void @consume(i32 58)
  br label %latch
a59:
  call void @consume(i32 59)
  br label %latch
a60:
  call void @consume(i32 60)
  br label %latch
a61:
  call void @consume(i32 61)
  br label %latch
a62:
  call void @consume(i32 62)
  br label %latch
a63:
  call void @consume(i32 63)
  br label %latch
latch:
  %next = add i64 %i, 1
  %more = icmp ult i64 %next, %n
  br i1 %more, label %loop, label %done, !prof !1
done:
  ret void
}

!0 = !{!"function_entry_count", i64 1000}
!1 = !{!"branch_weights", i32 10000, i32 1}
!2 = !{!"branch_weights", i32 1, i32 2, i32 19, i32 36, i32 53, i32 7, i32 24, i32 41, i32 58, i32 12, i32 29, i32 46, i32 63, i32 17, i32 34, i32 51, i32 5, i32 22, i32 39, i32 56, i32 10, i32 27, i32 44, i32 61, i32 15, i32 32, i32 49, i32 3, i32 20, i32 37, i32 54, i32 8, i32 25, i32 42, i32 59, i32 13, i32 30, i32 47, i32 64, i32 18, i32 35, i32 52, i32 6, i32 23, i32 40, i32 57, i32 11, i32 28, i32 45, i32 62, i32 16, i32 33, i32 50, i32 4, i32 21, i32 38, i32 55, i32 9, i32 26, i32 43, i32 60, i32 14, i32 31, i32 48, i32 2}
