#!/usr/bin/env python3
"""Verify scalar i64 accumulation in both vector loops and run the guarded oracle."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ORIGINAL = HERE.parent / "eight-runtime"
SHARED = runpy.run_path(str(ORIGINAL / "run.py"))
KERNELS = SHARED["KERNELS"] | {
    "count_shifted": ("shifted", *SHARED["KERNELS"]["count_custom"][1:]),
}
TARGETS = SHARED["TARGETS"]
NAME = r"%[-.\w]+"
TABLE_CONTROLS = {"count_irregular", "count_shifted"}


def written_fixture():
    # Exercise both a typed array GEP and a directly indexed packed constant.
    fixture = SHARED["write_fixture"]()
    bytes_ = re.search(r'@custom = internal constant \[256 x i8\] c"([^"]+)"', fixture)[1]
    shifted = re.search(r"^define i64 @count_custom\(.*?^}", fixture, re.M | re.S)[0]
    shifted = shifted.replace("@count_custom(", "@count_shifted(").replace(
        "getelementptr inbounds [256 x i8], ptr @custom, i64 0, i64 %index",
        "getelementptr inbounds <{ i8, [256 x i8] }>, ptr @shifted, i64 0, i32 1, i64 %index",
    )
    fixture += (
        f'\n@shifted = internal constant <{{ i8, [256 x i8] }}> '
        f'<{{ i8 0, [256 x i8] c"{bytes_}" }}>\n\n{shifted}\n'
    )
    fixture = re.sub(
        r'@custom = internal constant \[256 x i8\] c"([^"]+)"',
        lambda match: (
            "@custom = internal constant <{ [128 x i8], [128 x i8] }> "
            f'<{{ [128 x i8] c"{match[1][:384]}", '
            f'[128 x i8] c"{match[1][384:]}" }}>'
        ),
        fixture,
    )
    return fixture.replace(
        "getelementptr inbounds [256 x i8], ptr @custom, i64 0, i64 %index",
        "getelementptr inbounds i8, ptr @custom, i64 %index",
    )


def run(argv, env, *, data=None):
    return subprocess.run(
        argv, env=env, input=data, text=True, check=True, capture_output=True
    ).stdout


def vectorize(tools, env, target, fixture, options=()):
    triple, cpu, _machine = target
    return run([
        tools / "opt", "-passes=loop-vectorize", f"-mtriple={triple}",
        f"-mcpu={cpu}", "-verify-each", "-vplan-verify-each", *options, "-S", "-",
    ], env, data=fixture)


def require(condition, context):
    if not condition:
        raise ValueError(context)


def definitions(block):
    return dict(re.findall(rf"^  ({NAME}) = (.+)$", block, re.M))


def require_gate(function, block, minimum, bypass, continue_to):
    body = SHARED["block_body"](function, block)
    check = re.search(rf"^  ({NAME}) = icmp ult i64 %n, {minimum}$", body, re.M)
    require(check and f"br i1 {check[1]}, label %{bypass}, label %{continue_to}" in body,
            f"{block}: expected a {minimum}-byte gate to %{bypass} or %{continue_to}")


def require_loop(function, block, table, lanes, interleave, preheader):
    body = SHARED["block_body"](function, block)
    values = definitions(body)
    require(body and not re.search(rf"@{re.escape(table)}\b", body),
            f"{block}: expected a table-free vector loop")
    require(not any("phi <" in value for value in values.values()),
            f"{block}: expected scalar phis")
    phis = {name: value for name, value in values.items() if value.startswith("phi i64 ")}
    require(len(phis) == interleave + 1, f"{block}: unexpected i64 phis")
    steps = [(name, match[1]) for name, value in values.items()
             if (match := re.fullmatch(rf"add nuw i64 ({NAME}), {lanes * interleave}", value))]
    require(len(steps) == 1, f"{block}: missing canonical induction increment")
    step, index = steps[0]
    require(index in phis and f"[ {step}, %{block} ]" in phis[index],
            f"{block}: step must feed the canonical induction")

    base = next((name for name, value in values.items()
                 if re.fullmatch(rf"getelementptr inbounds (?:nuw )?i8, ptr %src, i64 {index}",
                                 value)), None)
    require(base is not None, f"{block}: missing unit-stride source GEP")
    expected_addresses = {base}
    if interleave == 2:
        following = next((name for name, value in values.items()
                          if re.fullmatch(rf"getelementptr inbounds (?:nuw )?i8, ptr {base}, i64 {lanes}",
                                          value)), None)
        require(following is not None, f"{block}: missing second group's source GEP")
        expected_addresses.add(following)
    loads = [match[1] for value in values.values()
             if (match := re.fullmatch(rf"load <{lanes} x i8>, ptr ({NAME}), align 1", value))]
    require(len(loads) == interleave and set(loads) == expected_addresses,
            f"{block}: wrong byte loads")

    updates = set()
    for name, phi in phis.items():
        if name == index:
            continue
        backedge = re.search(rf"\[ ({NAME}), %{re.escape(block)} \]", phi)
        require(backedge, f"{block}: missing count backedge")
        update = values[backedge[1]]
        add = re.fullmatch(rf"add i64 {name}, ({NAME})", update)
        require(add and f"%{preheader} ]" in phi,
                f"{block}: expected a scalar i64 count update")
        reduce = re.fullmatch(
            rf"call i64 @llvm\.vector\.reduce\.add\.v{lanes}i64\(<{lanes} x i64> ({NAME})\)",
            values[add[1]],
        )
        require(reduce and re.fullmatch(rf"zext <{lanes} x i1> {NAME} to <{lanes} x i64>",
                                        values[reduce[1]]),
                f"{block}: missing in-loop population count of a predicate")
        updates.add(add[1])
    require(len(updates) == interleave, f"{block}: missing independent reductions")
    return {"vf": lanes, "uf": interleave, "step": lanes * interleave,
            "scalar_count_updates": len(updates), "table_lookup": False}


def inspect_native(ir, main_vf, main_uf):
    functions = {}
    for name, (table, *_options) in KERNELS.items():
        function = re.search(rf"^define [^@\n]*\bi64 @{name}\(.*?^}}", ir, re.M | re.S)
        require(function, f"missing function {name}")
        function = function[0]
        scalar = SHARED["block_body"](function, "loop")
        require(re.search(rf"getelementptr inbounds .*ptr @{table}, .*i64 %index", scalar),
                f"{name}: missing scalar table address")
        if name in TABLE_CONTROLS:
            vector = SHARED["block_body"](function, "vector.body")
            epilogue = SHARED["block_body"](function, "vec.epilog.vector.body")
            require(re.search(r"\bphi <4 x i64>", vector) and f"@{table}" in vector,
                    f"{name}: expected a VF4 table-based main loop")
            if main_uf == 1:
                require(re.search(r"\bphi <4 x i64>", epilogue) and f"@{table}" in epilogue,
                        f"{name}: expected a VF4 table-based epilogue")
            else:
                require(not epilogue, f"{name}: expected no vector epilogue for VF4/UF2")
            functions[name] = {"main_vf": 4, "epilogue_vf": 4 if epilogue else None,
                               "table_lookup": True}
            continue

        try:
            require_gate(function, "iter.check", 4, "vec.epilog.scalar.ph",
                         "vector.main.loop.iter.check")
            require_gate(function, "vector.main.loop.iter.check", 16, "vec.epilog.ph",
                         "vector.ph")
            functions[name] = {
                "main": require_loop(function, "vector.body", table, main_vf, main_uf,
                                     "vector.ph"),
                "epilogue": require_loop(function, "vec.epilog.vector.body", table, 4, 1,
                                         "vec.epilog.ph"),
            }
        except (ValueError, KeyError) as error:
            raise ValueError(f"{name}: {error}") from error
    return functions


def require_population_counts(ir, tools, env, obj, main_vf, main_uf):
    names = ",".join(KERNELS)
    asm = run([tools / "llvm-objdump", "-d", f"--disassemble-symbols={names}", obj], env)
    for name in KERNELS:
        function = re.search(rf"^define [^@\n]*\bi64 @{name}\(.*?^}}", ir, re.M | re.S)
        symbol = re.search(rf"^[0-9a-f]+ <{name}>:\n(.*?)(?=\n\n|\Z)", asm, re.M | re.S)
        require(function and symbol, f"{name}: missing optimized IR or assembly")
        regular = name not in TABLE_CONTROLS
        for block, lanes, interleave in (("vector.body", main_vf, main_uf),
                                         ("vec.epilog.vector.body", 4, 1)):
            loop = SHARED["block_body"](function[0], block)
            calls = re.findall(rf"\bcall .* @llvm\.ctpop\.i{lanes}\(", loop)
            require(len(calls) == (interleave if regular else 0),
                    f"{name}/{block}: unexpected population count intrinsics")
        instructions = re.findall(r"\bpopcnt[lq]?\b", symbol[1])
        require(len(instructions) == (main_uf + 1 if regular else 0),
                f"{name}: unexpected scalar POPCNT instructions")


def with_library(library):
    env = os.environ.copy()
    env["LD_LIBRARY_PATH"] = os.pathsep.join(
        path for path in (str(library), env.get("LD_LIBRARY_PATH")) if path
    )
    return env


def compile_object(tools, env, target, obj, ir, options=()):
    triple, cpu, machine = target
    run([tools / "llc", "-O=3", f"-mtriple={triple}", f"-mcpu={cpu}", *options,
         "-relocation-model=pic", "-filetype=obj", "-o", obj, "-"], env, data=ir)
    with obj.open("rb") as stream:
        header = stream.read(20)
    require(header[:6] == b"\x7fELF\x02\x01"
            and int.from_bytes(header[18:20], "little") == machine,
            f"{obj.name}: unexpected object architecture")


def verify_native(tools, env, target, build, name, ir, main_vf, main_uf):
    details = {"functions": inspect_native(ir, main_vf, main_uf)}
    optimized = run([tools / "opt", "-passes=instcombine", "-verify-each", "-S", "-"],
                    env, data=ir)
    runtime = {}
    for phase, output in (("loop_vectorize", ir), ("instcombine", optimized)):
        obj = build / f"{name}_{phase}.o"
        compile_object(tools, env, target, obj, output)
        if phase == "instcombine":
            require_population_counts(output, tools, env, obj, main_vf, main_uf)
            details["verified_scalar_popcnt"] = True
        driver = build / f"{name}_{phase}"
        run([tools / "clang", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror",
             "-fno-vectorize", "-fno-slp-vectorize", HERE / "verify.c", obj, "-o",
             driver], env)
        runtime[phase] = json.loads(run([driver], env))
    details["runtime"] = runtime
    return details


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tools", type=Path, required=True)
    parser.add_argument("--lib", type=Path, required=True)
    parser.add_argument("--baseline-lib", type=Path, required=True)
    parser.add_argument("--require-no-popcnt-baseline", action="store_true",
                        help="fail if Haswell without POPCNT differs from the baseline")
    parser.add_argument("--cpu", type=int, default=8)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()

    tools = args.tools.resolve()
    library = args.lib.resolve(strict=True)
    baseline = args.baseline_lib.resolve(strict=True)
    require(library != baseline, "the candidate and baseline must be different builds")
    candidate_dso = (library / "libLLVM.so").resolve(strict=True)
    baseline_dso = (baseline / "libLLVM.so").resolve(strict=True)
    require(candidate_dso != baseline_dso, "the candidate and baseline must use different DSOs")
    env = with_library(library)
    baseline_env = with_library(baseline)
    os.sched_setaffinity(0, {args.cpu})
    fixture = written_fixture()
    targets = {}
    with tempfile.TemporaryDirectory(prefix="llvm-pop-count-") as work:
        build = Path(work)
        for target_name, target in TARGETS.items():
            triple, cpu, machine = target
            ir = vectorize(tools, env, target, fixture)
            details = {"triple": triple, "cpu": cpu, "elf_machine": machine}
            if target_name == "x86_64_haswell":
                details["default"] = verify_native(tools, env, target, build,
                                                   target_name, ir, 16, 1)
                fallback_ir = vectorize(tools, env, target, fixture,
                                        ("-force-vector-interleave=2",))
                details["forced_uf2"] = verify_native(tools, env, target, build,
                                                      "forced_uf2", fallback_ir, 8, 2)
                no_popcnt = ("-mattr=-popcnt",)
                candidate_ir = vectorize(tools, env, target, fixture, no_popcnt)
                baseline_ir = vectorize(tools, baseline_env, target, fixture, no_popcnt)
                matches_baseline = candidate_ir == baseline_ir
                require(matches_baseline or not args.require_no_popcnt_baseline,
                        f"{target_name} without POPCNT: IR differs from the baseline compiler")
                no_popcnt_obj = build / "no_popcnt.o"
                compile_object(tools, env, target, no_popcnt_obj, candidate_ir, no_popcnt)
                asm = run([tools / "llvm-objdump", "-d", no_popcnt_obj], env)
                require(not re.search(r"\bpopcnt[lq]?\b", asm),
                        f"{target_name} without POPCNT: emitted a scalar POPCNT instruction")
                details["no_popcnt"] = {"matches_baseline": matches_baseline}
            else:
                expected = vectorize(tools, baseline_env, target, fixture)
                require(ir == expected, f"{target_name}: IR differs from the baseline compiler")
                for function in re.finditer(r"^define [^@\n]*\bi64 @[^\(]+\(.*?^}", ir,
                                            re.M | re.S):
                    loop = SHARED["block_body"](function[0], "vector.body")
                    require(not re.search(r"\bphi <8 x i64>|\bload <8 x i8>", loop),
                            f"{target_name}: unexpected VF8 main loop")
                details["matches_baseline"] = True
                compile_object(tools, env, target, build / f"{target_name}.o", ir)
            targets[target_name] = details

    def digest(path):
        with path.open("rb") as stream:
            return hashlib.file_digest(stream, "sha256").hexdigest()

    report = {
        "candidate_llvm_sha256": digest(candidate_dso),
        "baseline_llvm_sha256": digest(baseline_dso),
        "fixture_sha256": hashlib.sha256(fixture.encode()).hexdigest(),
        "cpu": args.cpu,
        "targets": targets,
    }
    text = json.dumps(report, indent=2) + "\n"
    if args.output:
        args.output.write_text(text)
    else:
        print(text, end="")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        raise SystemExit(str(error)) from None
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.stderr or str(error)) from None
