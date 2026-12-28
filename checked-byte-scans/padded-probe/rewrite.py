#!/usr/bin/env python3
"""Prototype rounded AVX2 scans under a whole-buffer readability contract."""

from pathlib import Path
import re
import sys


FUNCTIONS = ("git_blank_bounded", "jsonb_text_bounded")


def sub_once(pattern, replacement, ir):
    result, count = re.subn(pattern, replacement, ir, flags=re.M)
    if count != 1:
        raise ValueError(f"Expected one match for {pattern}, got {count}")
    return result


def rewrite(body, function):
    git = function.startswith("git_")
    trip = "%0" if git else "%wide.trip.count"
    done = "return.loopexit"
    original_hit = done if git else "if.then.i"
    scan_result = "%padded.hit" if git else "%12"

    # The existing entry excludes lengths outside [1,4096]. The same
    # first-byte check is therefore legal for every new vector dispatch.
    body = sub_once(
        r"^  br i1 %min\.iters\.check, label %scalar\.ph, label %vector\.first\.check[^\n]*$",
        "  br label %vector.first.check",
        body,
    )
    body = sub_once(
        r"^  %n\.vec = sub i64 ([^\n]+)$",
        rf"  %n.vec = sub i64 \1\n"
        f"  %round.add = add nuw i64 {trip}, 31\n"
        "  %rounded.n = and i64 %round.add, -32",
        body,
    )
    body = sub_once(
        r"^  (%\d+ = icmp eq i64 %index\.next), %n\.vec$",
        r"  \1, %rounded.n",
        body,
    )
    body = sub_once(
        r"^  %cmp\.n = icmp eq i64 [^\n]+\n"
        r"  br i1 %cmp\.n, label %return\.loopexit, label %scalar\.ph[^\n]*$",
        f"  br label %{done}",
        body,
    )
    # Keep the now-unreachable scalar subgraph valid until simplifycfg
    # removes it, which also removes its incoming values from the exit PHIs.
    body, scalar_phis = re.subn(r"^  %bc\.resume\.val7? = phi [^\n]+\n", "", body, flags=re.M)
    if scalar_phis != (2 if git else 1):
        raise ValueError("Unexpected scalar preheader")
    body = re.sub(r"%bc\.resume\.val7?\b", "poison", body)
    body = sub_once(
        r"^  (%wide\.load = load <32 x i8>[^\n]+), !tbaa !\d+$",
        r"  \1",
        body,
    )
    extra = ""
    if git:
        # The bool-returning baseline scan never needed a lane until now.
        # Use the same frozen mask as the branch and the original VW.
        reduction = re.search(r"@llvm\.vector\.reduce\.or\.v32i1\(<32 x i1> (%\d+)\)", body)
        extra = (
            f"  %padded.lane = call i64 @llvm.experimental.cttz.elts.i64.v32i1"
            f"(<32 x i1> {reduction[1]}, i1 true)\n"
            "  %padded.hit = add nuw i64 %index, %padded.lane\n"
        )
    return sub_once(
        rf"^(vector\.early\.exit:[^\n]*\n(?:  %\d+ = [^\n]+\n)*)"
        rf"  br label %{re.escape(original_hit)}[^\n]*$",
        lambda m: (m[1] + extra + f"  %logical.hit = icmp ult i64 {scan_result}, {trip}\n"
                   f"  br i1 %logical.hit, label %{original_hit}, label %middle.block"),
        body,
    )


def poison_padding(body, function):
    trip = "%0" if function.startswith("git_") else "%wide.trip.count"
    offsets = ", ".join(f"i64 {i}" for i in range(32))
    instructions = (
        "  %pad.iv.insert = insertelement <32 x i64> poison, i64 %index, i64 0\n"
        "  %pad.iv = shufflevector <32 x i64> %pad.iv.insert, <32 x i64> poison,"
        " <32 x i32> zeroinitializer\n"
        f"  %pad.indices = add <32 x i64> %pad.iv, <{offsets}>\n"
        f"  %pad.n.insert = insertelement <32 x i64> poison, i64 {trip}, i64 0\n"
        "  %pad.n = shufflevector <32 x i64> %pad.n.insert, <32 x i64> poison,"
        " <32 x i32> zeroinitializer\n"
        "  %pad.active = icmp ult <32 x i64> %pad.indices, %pad.n\n"
        "  %pad.values = select <32 x i1> %pad.active, <32 x i8> %wide.load,"
        " <32 x i8> poison\n"
    )
    return sub_once(
        r"^  (%\d+ = freeze <32 x i8>) %wide\.load([^\n]*)$",
        lambda m: instructions + f"  {m[1]} %pad.values{m[2]}",
        body,
    )


def skip_single_byte_vector(body, function):
    trip = "%0" if function.startswith("git_") else "%wide.trip.count"
    return sub_once(
        r"^(vector\.first\.check:[^\n]*\n(?:  [^\n]*\n)*?  br i1 [^\n]*)label %vector\.ph([^\n]*$)",
        lambda m: (
            m[1] + "label %vector.first.onebyte" + m[2] + "\n"
            "\nvector.first.onebyte:\n"
            f"  %only.one.byte = icmp eq i64 {trip}, 1\n"
            "  br i1 %only.one.byte, label %middle.block, label %vector.ph"
        ),
        body,
    )


def main():
    d = Path(sys.argv[1])
    dump = (d / "post-LV.dump").read_text()
    for fn in FUNCTIONS:
        module = re.search(
            rf"^; \*\*\* IR Dump After LoopVectorizePass on {fn} \*\*\*\n"
            r"(.*?)(?=^; \*\*\* IR Dump|\Z)",
            dump, re.M | re.S,
        )[1]
        body = re.search(rf"^define [^\n]* @{fn}\(.*?^\}}", module, re.M | re.S)
        function = rewrite(body[0], fn)
        if "--poison-padding" in sys.argv[2:]:
            function = poison_padding(function, fn)
        if "--one-byte" in sys.argv[2:]:
            function = skip_single_byte_vector(function, fn)
        rewritten = module[:body.start()] + function + module[body.end():]
        if not re.search(r"^declare i64 @llvm\.experimental\.cttz\.elts\.i64\.v32i1\(", rewritten, re.M):
            rewritten += "\ndeclare i64 @llvm.experimental.cttz.elts.i64.v32i1(<32 x i1>, i1 immarg)\n"
        if "--poison-padding" in sys.argv[2:]:
            variant = "poison"
        elif "--one-byte" in sys.argv[2:]:
            variant = "rounded-one"
        else:
            variant = "rounded"
        (d / f"{fn}.{variant}.module.ll").write_text(rewritten)


if __name__ == "__main__":
    main()
