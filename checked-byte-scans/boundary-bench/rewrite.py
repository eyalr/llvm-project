#!/usr/bin/env python3
"""Probe vector boundaries in the late-profile Git scanner's optimized IR."""

import argparse
from pathlib import Path
import re


def exactly_once(body, old, new):
    if body.count(old) != 1:
        raise ValueError(f"expected one occurrence of {old}")
    return body.replace(old, new)


def remaining(body):
    """Replace the rounded latch bound with a remaining-byte induction."""
    body = exactly_once(body, "  %17 = add nuw nsw i64 %7, 31\n"
                        "  %18 = and i64 %17, 16352\n", "")
    # Keep LLVM's unnamed values consecutively numbered.
    body = exactly_once(
        body, "  %20 = phi i64 [ 0, %16 ], [ %33, %32 ]",
        "  %remaining = phi i64 [ %7, %16 ], [ %next.remaining, %32 ]\n"
        "  %20 = phi i64 [ 0, %16 ], [ %33, %32 ]")
    body = exactly_once(body, "  %34 = icmp eq i64 %33, %18",
                        "  %next.remaining = sub i64 %remaining, 32\n"
                        "  %34 = icmp ule i64 %remaining, 32")
    body = exactly_once(body, "  %38 = or disjoint i64 %20, %37\n"
                        "  %39 = icmp uge i64 %38, %7",
                        "  %39 = icmp uge i64 %37, %remaining")
    mapping = {old: old - (2 if old < 38 else 3)
               for old in range(19, 56) if old != 38}
    body = re.sub(r"(?m)^(\d+):|%(\d+)(?!\d)", lambda m: renumber(m, mapping), body)
    return body


def renumber(match, mapping):
    if match[1] is not None:
        return f"{mapping.get(int(match[1]), int(match[1]))}:"
    return f"%{mapping.get(int(match[2]), int(match[2]))}"


def hybrid(body):
    """Keep the full-vector loop and scalar tail, with one padded short block."""
    vector_begin = body.index("  %21 = getelementptr i8, ptr %0, i64 %20\n")
    vector_end = body.index("  %31 = icmp eq i32 %30, 0\n")
    short = body[vector_begin:vector_end].replace("i64 %20\n", "i64 0\n")
    short = re.sub(r"%(2[1-9]|30)(?!\d)", r"%short.\1", short)
    body = exactly_once(
        body, "  %17 = add nuw nsw i64 %7, 31\n"
        "  %18 = and i64 %17, 16352\n"
        "  br label %19, !dbg !73",
        "  %17 = and i64 %7, 16352\n"
        "  %18 = icmp ult i32 %1, 32\n"
        "  br i1 %18, label %short.vector, label %19, !dbg !73")
    body = exactly_once(body, "  br i1 %31, label %32, label %35, !dbg !79",
                        "  br i1 %31, label %32, label %54, !dbg !79")
    body = exactly_once(
        body, "  %34 = icmp eq i64 %33, %18\n"
        "  br i1 %34, label %54, label %19, !dbg !79, !llvm.loop !80",
        "  %34 = icmp eq i64 %33, %17\n"
        "  br i1 %34, label %tail, label %19, !dbg !79, !llvm.loop !80\n\n"
        "tail:\n"
        "  %tail.count = sub i64 %7, %17\n"
        "  %tail.empty = icmp eq i64 %tail.count, 0\n"
        "  %tail.count.i32 = trunc i64 %tail.count to i32\n"
        "  %tail.ptr = getelementptr inbounds i8, ptr %0, i64 %17\n"
        "  br i1 %tail.empty, label %54, label %45\n\n"
        "short.vector:\n" + short + "  br label %35")
    body = exactly_once(
        body, "  %36 = tail call range(i32 0, 33) i32 @llvm.cttz.i32(i32 %30, i1 true)\n"
        "  %37 = zext nneg i32 %36 to i64\n"
        "  %38 = or disjoint i64 %20, %37\n"
        "  %39 = icmp uge i64 %38, %7\n"
        "  %40 = zext i1 %39 to i32",
        "  %36 = tail call range(i32 0, 33) i32 @llvm.cttz.i32(i32 %short.30, i1 false)\n"
        "  %37 = icmp uge i32 %36, %1\n"
        "  %38 = zext i1 %37 to i32\n"
        "  %39 = or i32 %38, 0\n"
        "  %40 = or i32 %39, 0")
    body = exactly_once(body, "[ %1, %6 ]", "[ %1, %6 ], [ %tail.count.i32, %tail ]")
    body = exactly_once(body, "[ %0, %6 ]", "[ %0, %6 ], [ %tail.ptr, %tail ]")
    body = exactly_once(body, "[ 1, %32 ]", "[ 1, %tail ], [ 0, %19 ]")
    return body


def clipped(body):
    """Clip each vector result and hand a one-byte remainder to the scalar loop."""
    body = exactly_once(body, "  %17 = add nuw nsw i64 %7, 31\n",
                        "  %17 = add nuw nsw i64 %7, 30\n")
    body = exactly_once(
        body, "  %31 = icmp eq i32 %30, 0",
        "  %remaining = sub i64 %7, %20\n"
        "  %partial = icmp ult i64 %remaining, 32\n"
        "  %remaining.i32 = trunc i64 %remaining to i32\n"
        "  %excess = sub i32 32, %remaining.i32\n"
        "  %shift = select i1 %partial, i32 %excess, i32 0\n"
        "  %in.range = shl i32 %30, %shift\n"
        "  %31 = icmp eq i32 %in.range, 0")
    body = exactly_once(
        body, "  br i1 %34, label %54, label %19, !dbg !79, !llvm.loop !80",
        "  br i1 %34, label %tail, label %19, !dbg !79, !llvm.loop !80\n\n"
        "tail:\n"
        "  %tail.single = icmp ult i64 %33, %7\n"
        "  %tail.ptr = getelementptr inbounds i8, ptr %0, i64 %33\n"
        "  br i1 %tail.single, label %45, label %54")
    body = exactly_once(body, "[ %1, %6 ]", "[ %1, %6 ], [ 1, %tail ]")
    body = exactly_once(body, "[ %0, %6 ]", "[ %0, %6 ], [ %tail.ptr, %tail ]")
    body = exactly_once(
        body, "  %36 = tail call range(i32 0, 33) i32 @llvm.cttz.i32(i32 %30, i1 true)\n"
        "  %37 = zext nneg i32 %36 to i64\n"
        "  %38 = or disjoint i64 %20, %37\n"
        "  %39 = icmp uge i64 %38, %7\n"
        "  %40 = zext i1 %39 to i32\n", "")
    body = exactly_once(body, "[ %40, %35 ]", "[ 0, %35 ]")
    body = exactly_once(body, "[ 1, %32 ]", "[ 1, %tail ]")
    mapping = {old: old - 5 for old in range(41, 56)}
    return re.sub(r"(?m)^(\d+):|%(\d+)(?!\d)", lambda m: renumber(m, mapping), body)


def end_relative(body):
    """Use a signed offset from the logical end as the loop induction."""
    changes = (
        ("add nuw nsw i64 %7, 31", "sub i64 0, %7"),
        ("%18 = and i64 %17, 16352", "%18 = getelementptr i8, ptr %0, i64 %7"),
        ("%20 = phi i64 [ 0, %16 ], [ %33, %32 ]",
         "%20 = phi i64 [ %17, %16 ], [ %33, %32 ]"),
        ("getelementptr i8, ptr %0, i64 %20", "getelementptr i8, ptr %18, i64 %20"),
        ("add nuw i64 %20, 32", "add nsw i64 %20, 32"),
        ("icmp eq i64 %33, %18", "icmp sge i64 %33, 0"),
        ("or disjoint i64 %20, %37", "add nsw i64 %20, %37"),
        ("icmp uge i64 %38, %7", "icmp sge i64 %38, 0"),
    )
    for old, new in changes:
        body = exactly_once(body, old, new)
    return body


def floor(body):
    """Use one padded vector for subvector trips and scalar tails otherwise."""
    changes = (
        ("  %17 = add nuw nsw i64 %7, 31\n  %18 = and i64 %17, 16352",
         "  %17 = and i64 %7, 16352\n"
         "  %short = icmp ult i64 %7, 32\n"
         "  %18 = select i1 %short, i64 32, i64 %17"),
        ("  br i1 %31, label %32, label %35, !dbg !79",
         "  br i1 %31, label %32, label %hit, !dbg !79"),
        ("  br i1 %34, label %54, label %19, !dbg !79, !llvm.loop !80",
         "  br i1 %34, label %tail, label %19, !dbg !79, !llvm.loop !80\n\n"
         "hit:\n  br i1 %short, label %35, label %54\n\n"
         "tail:\n"
         "  %tail.count = sub i64 %7, %18\n"
         "  %tail.done = icmp ule i64 %7, %18\n"
         "  %tail.count.i32 = trunc i64 %tail.count to i32\n"
         "  %tail.ptr = getelementptr inbounds i8, ptr %0, i64 %18\n"
         "  br i1 %tail.done, label %54, label %45"),
        ("[ %1, %6 ]", "[ %1, %6 ], [ %tail.count.i32, %tail ]"),
        ("[ %0, %6 ]", "[ %0, %6 ], [ %tail.ptr, %tail ]"),
        ("[ 1, %32 ]", "[ 1, %tail ], [ 0, %hit ]"),
        ("  %38 = or disjoint i64 %20, %37", "  %38 = or i64 %37, 0"),
    )
    for old, new in changes:
        body = exactly_once(body, old, new)
    return body


def without_precheck(body):
    """Skip the first-byte probe only for the IR replay experiment."""
    begin = body.index("\n9:")
    end = body.index("\n16:")
    body = body[:begin] + body[end:]
    body = exactly_once(body, "label %45, label %9", "label %45, label %16")
    body = exactly_once(body, "[ 0, %9 ], ", "")
    mapping = {old: old - 7 for old in range(16, 56)}
    return re.sub(r"(?m)^(\d+):|%(\d+)(?!\d)", lambda m: renumber(m, mapping), body)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    rewrites = {"remaining": remaining, "hybrid": hybrid, "clipped": clipped,
                "end-relative": end_relative, "floor": floor}
    parser.add_argument("mode", choices=rewrites)
    parser.add_argument("--omit-first-check", action="store_true")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    module = args.input.read_text()
    function = re.search(r"^define [^\n]* @git_blank_bounded\([^\n]*\{\n.*?^}",
                         module, re.MULTILINE | re.DOTALL)
    if function is None:
        raise ValueError("expected the optimized bounded Git scanner")
    body = rewrites[args.mode](function.group())
    if args.omit_first_check:
        if args.mode != "hybrid":
            parser.error("omitting the first check is supported with hybrid only")
        body = without_precheck(body)
    args.output.write_text(module[:function.start()] + body + module[function.end():])


if __name__ == "__main__":
    main()
