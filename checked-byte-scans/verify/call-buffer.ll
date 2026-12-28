; The destination returned by get_buffer can overlap the source.
target triple = "x86_64-unknown-linux-gnu"

@shared_class = dso_local constant <{ [33 x i8], [223 x i8] }> <{ [33 x i8] c"\00\00\00\00\00\00\00\00\00\01\01\01\01\01\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\00\01", [223 x i8] zeroinitializer }>, align 1

declare ptr @get_buffer(i64)

define ptr @classify_call_buffer(ptr readonly %src, i64 %n) {
entry:
  %dst = call ptr @get_buffer(i64 %n)
  %empty = icmp eq i64 %n, 0
  br i1 %empty, label %exit, label %loop

loop:
  %i = phi i64 [ 0, %entry ], [ %next, %loop ]
  %src.ptr = getelementptr inbounds i8, ptr %src, i64 %i
  %byte = load i8, ptr %src.ptr, align 1
  %index = zext i8 %byte to i64
  %table.ptr = getelementptr inbounds i8, ptr @shared_class, i64 %index
  %lookup = load i8, ptr %table.ptr, align 1
  %dst.ptr = getelementptr inbounds i8, ptr %dst, i64 %i
  store i8 %lookup, ptr %dst.ptr, align 1
  %next = add nuw i64 %i, 1
  %done = icmp eq i64 %next, %n
  br i1 %done, label %exit, label %loop

exit:
  ret ptr %dst
}
