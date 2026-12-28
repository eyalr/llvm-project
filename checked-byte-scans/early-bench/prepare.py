#!/usr/bin/env python3
"""Fetch pinned sources and build byte-for-byte kernel extracts and corpora."""

import argparse
import gzip
import hashlib
import json
from pathlib import Path
import random
import re
import struct
import subprocess
import tarfile


GIT = "https://raw.githubusercontent.com/git/git/v2.48.0"
LIBARCHIVE = "https://raw.githubusercontent.com/libarchive/libarchive/v3.8.3"
SQLITE = "8a76202d64b84b0fb2a4f28b7b7e228b3fd328a0"
SQLITE_SHA256 = "65a092606a83af0f76c44b75e84029b7fcda3812b0598066301ec70ee131eebf"
SOURCES = [
    ("git-ws.c", f"{GIT}/ws.c", "424807c8c8e1647e4dcad5bed772165750ed198479a4927a7d4fbeb193891419"),
    ("git-ctype.c", f"{GIT}/ctype.c", "ef2be0e95b607f509f1fc1cc6ed458bba0a2ae3f9cb94fcf799c3cd54b10a4d8"),
    ("git-sane-ctype.h", f"{GIT}/sane-ctype.h", "1ce24228b4ae191d12e330e90e71ed50d79e86074bd31fc109452917d5bb6e21"),
    ("git-t4100-apply1.patch", f"{GIT}/t/t4100/t-apply-1.patch", "612e7ae9ded1ff091737e1763c547a419a6297a7d96acb7a11daf2f2b543f0e9"),
    ("git-t4100-apply2.patch", f"{GIT}/t/t4100/t-apply-2.patch", "1dd72f02e8e93c6f842c77d55d3f0539077989439cc147b6dfcf1b0da9c0cd50"),
    ("git-t4100-apply3.patch", f"{GIT}/t/t4100/t-apply-3.patch", "913b0d81b313aebae33816a46c7a82401537f6ab393766edd2f0cc5da4e474bf"),
    ("libarchive-archive_read_support_format_tar.c", f"{LIBARCHIVE}/libarchive/archive_read_support_format_tar.c", "478a14ec0c49551c2c759bafde78ecf9c8603aa62782deb2f4939306ee3e0e91"),
    ("citm_catalog.json", "https://raw.githubusercontent.com/simdjson/simdjson-data/1968b86207384429fe6aa3fee88b99d45cecf688/jsonexamples/citm_catalog.json", "a73e7a883f6ea8de113dff59702975e60119b4b58d451d518a929f31c92e2059"),
    ("twitter.json", "https://raw.githubusercontent.com/simdjson/simdjson-data/1968b86207384429fe6aa3fee88b99d45cecf688/jsonexamples/twitter.json", "30721e496a8d73cfc50658923c34eb2c0fbe15ee6835005e43ee624d8dedf200"),
]
CAPACITY = 4096
UNKNOWN = 0xFFFFFFFF


def acquire(path, url, sha256):
    if not path.is_file():
        tmp = path.with_name(path.name + ".part")
        subprocess.run(
            ["curl", "--fail", "--location", "--silent", "--show-error", "--retry", "2",
             url, "-o", tmp],
            check=True,
        )
        tmp.replace(path)
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != sha256:
        raise ValueError(f"source hash mismatch for {path.name}: {actual}")


def excerpt(text, pattern, name):
    matches = list(re.finditer(pattern, text, re.MULTILINE | re.DOTALL))
    if len(matches) != 1:
        raise ValueError(f"expected one source block in {name}")
    match = matches[0]
    line = text.count("\n", 0, match.start()) + 1
    return f'#line {line} "{name}"\n{match.group()}\n'


def prepare_kernels(src, sqlite_json, wrappers):
    ctype = (src / "git-ctype.c").read_text()
    ws = (src / "git-ws.c").read_text()
    archive = (src / "libarchive-archive_read_support_format_tar.c").read_text()

    parts = [
        '#include "git-sane-ctype.h"\n',
        excerpt(ctype, r"^enum \{.*?^\};\n\nconst unsigned char sane_ctype\[256\] = \{.*?^\};", "git/ctype.c"),
        excerpt(ws, r"^int ws_blank_line\(.*?^}", "git/ws.c"),
        "#define SQLITE_ASCII\n#define JSONB_TEXT 7\n",
        excerpt(sqlite_json, r"^static const char jsonIsOk\[256\] = \{.*?^\};", "sqlite/src/json.c"),
        '\n#line 1 "jsonb-extract.c"\n'
        "static unsigned check_text(const unsigned char *z, unsigned i, unsigned n, unsigned sz)\n"
        "{\n    unsigned j, k;\n    switch (JSONB_TEXT) {\n",
        excerpt(sqlite_json, r"^    case JSONB_TEXT: \{\n      j = i\+n;\n      k = j\+sz;\n"
                r"      while\( j<k \)\{.*?^    }", "sqlite/src/json.c"),
        "    }\n    return 0;\n}\n",
        excerpt(archive, r"^static int\narchive_block_is_null\(.*?^}",
                "libarchive/archive_read_support_format_tar.c"),
        '\n#line 1 "kernel-wrappers.c"\n' + wrappers.read_text(),
    ]
    (src / "kernels.c").write_text("\n".join(parts))


def records(build, name, samples, expected, origin, manifest):
    with (build / f"{name}.records").open("wb") as file:
        file.write(struct.pack("<I", len(samples)))
        for data, answer in zip(samples, expected, strict=True):
            if len(data) > CAPACITY + 3:
                raise ValueError(f"record too large for {name}")
            file.write(struct.pack("<II", len(data), answer))
            file.write(data)
    manifest[name] = {
        "origin": origin,
        "records": len(samples),
        "bytes": sum(map(len, samples)),
        "min_record_bytes": min(map(len, samples)),
        "max_record_bytes": max(map(len, samples)),
        "expected_counts": {str(value): expected.count(value) for value in sorted(set(expected))},
    }


def blank(line):
    return int(all(c in b" \r\n\t" for c in line))


def invalid_jsonb_text(line):
    return next((i + 1 for i, c in enumerate(line) if c < 32 or c in b'"\\'), 0)


def patch_lines(src):
    samples, applied, training, held_out = [], [], [], []
    for number in (1, 2, 3):
        patch = src / f"git-t4100-apply{number}.patch"
        in_hunk = False
        for line in patch.read_bytes().splitlines(keepends=True):
            if line.startswith(b"@@ "):
                in_hunk = True
            elif in_hunk and line[:1] in (b" ", b"+", b"-"):
                samples.append(line[1:])
                if not line.startswith(b"-"):
                    applied.append(line[1:])
                    (held_out if number == 3 else training).append(line[1:])
            elif not line.startswith(b"\\ "):
                in_hunk = False
    return samples, applied, training, held_out


def jsonb_leaf(payload):
    length = len(payload)
    if length <= 11:
        return bytes([length << 4 | 7]) + payload
    if length <= 255:
        return bytes([0xC7, length]) + payload
    return b"\xD7" + length.to_bytes(2, "big") + payload


def json_string_values(value):
    if isinstance(value, str):
        yield value
    elif isinstance(value, list):
        for child in value:
            yield from json_string_values(child)
    elif isinstance(value, dict):
        for child in value.values():
            yield from json_string_values(child)


def record_overlap(manifest, label, training, held_out):
    known, tested = set(training), set(held_out)
    manifest[label + "-train"]["distinct_records"] = len(known)
    manifest[label + "-test"]["distinct_records"] = len(tested)
    manifest[label + "-test"]["distinct_values_seen_in_training"] = len(known & tested)
    manifest[label + "-test"]["records_seen_in_training"] = sum(
        payload in known for payload in held_out
    )


def text_samples(values):
    return [
        payload for value in values
        if len(payload := value.encode("utf-8")) <= CAPACITY and invalid_jsonb_text(payload) == 0
    ]


def distinct_split(build, prefix, eligible, origin, manifest):
    distinct = list(dict.fromkeys(eligible))
    test_values = set(distinct[::5])
    splits = {
        "train": [payload for payload in eligible if payload not in test_values],
        "test": [payload for payload in eligible if payload in test_values],
    }
    records(build, prefix, eligible, [0] * len(eligible), origin, manifest)
    manifest[prefix]["distinct_records"] = len(distinct)
    for label, samples in splits.items():
        records(build, f"{prefix}-{label}", samples, [0] * len(samples),
                origin + f", {label} split by ordered distinct value", manifest)
    record_overlap(manifest, prefix, splits["train"], splits["test"])
    all_splits = {prefix: eligible}
    all_splits.update((f"{prefix}-{label}", samples) for label, samples in splits.items())
    for label, samples in all_splits.items():
        manifest[label]["duplicate_records"] = len(samples) - len(set(samples))
        manifest[label]["length_buckets"] = {
            "zero": sum(len(payload) == 0 for payload in samples),
            "1_to_31": sum(0 < len(payload) < 32 for payload in samples),
            "32_to_4096": sum(len(payload) >= 32 for payload in samples),
        }
    return splits


def json_all_lengths(build, src, manifest):
    catalog = json.loads((src / "citm_catalog.json").read_bytes())
    prefix = "json-citm-all"
    origin = "all unchanged decoded CITM string values compatible with JSONB_TEXT"
    splits = distinct_split(build, prefix, text_samples(json_string_values(catalog)), origin, manifest)
    selected = [payload for payload in splits["train"] if len(payload) >= 32]
    records(build, f"{prefix}-train-atleast32", selected, [0] * len(selected),
            origin + ", training values of at least 32 bytes from the distinct-value split",
            manifest)
    for label, samples in (
        ("below32", [payload for payload in splits["test"] if len(payload) < 32]),
        ("atleast32", [payload for payload in splits["test"] if len(payload) >= 32]),
    ):
        records(build, f"{prefix}-test-{label}", samples, [0] * len(samples),
                origin + f", {label} bucket of held-out distinct values", manifest)


def twitter_text(build, src, manifest):
    dataset = json.loads((src / "twitter.json").read_bytes())
    values = (status["text"] for status in dataset["statuses"] if isinstance(status.get("text"), str))
    distinct_split(build, "json-twitter", text_samples(values),
                   "unchanged Twitter benchmark JSON statuses[].text values compatible with JSONB_TEXT",
                   manifest)


def read_records(path):
    data = path.read_bytes()
    count, = struct.unpack_from("<I", data)
    offset = 4
    rows = []
    for _ in range(count):
        length, expected = struct.unpack_from("<II", data, offset)
        offset += 8
        rows.append((data[offset:offset + length], expected))
        offset += length
    if offset != len(data):
        raise ValueError(f"incorrect length in {path.name}")
    return rows


def mixed_test_sets(build, manifest):
    for scanner, held_out in (("git", "git-apply-test"), ("json", "json-citm-test")):
        groups = [(held_out, 384), (f"{scanner}-long-first", 64), (f"{scanner}-long-last", 64)]
        combined = []
        for name, count in groups:
            choices = read_records(build / f"{name}.records")
            combined.extend(choices[i % len(choices)] for i in range(count))
        random.Random(1987).shuffle(combined)
        samples, expected = map(list, zip(*combined))
        name = f"{scanner}-mixed-test"
        records(build, name, samples, expected,
                "75% held-out genuine records, 12.5% controlled first-hit, 12.5% controlled last-hit",
                manifest)
        manifest[name]["groups"] = dict(groups)


def prepare_data(build, src, archive_path, offsets, sqlite_tests, manifest):
    git_samples, applied, training, held_out = patch_lines(src)
    records(build, "git-patches", git_samples, list(map(blank, git_samples)),
            "Git t4100 checked-in patch hunk lines with diff prefixes removed", manifest)
    records(build, "git-apply-lines", applied, list(map(blank, applied)),
            "Git t4100 checked-in patch context and added lines, with the diff prefixes removed",
            manifest)
    for label, lines in (("train", training), ("test", held_out)):
        records(build, f"git-apply-{label}", lines, list(map(blank, lines)),
                f"Git t4100 context and added lines in the {label} split", manifest)

    for scope, length in (("short", 32), ("long", CAPACITY)):
        for hit in ("first", "last", "none"):
            git_control = []
            json_control = []
            for row in range(32):
                raw = (b" \t\r\n" * (length + 1))[row % 4:row % 4 + length]
                position = 0 if hit == "first" else length - 1
                git_control.append(raw if hit == "none" else raw[:position] + b"x" + raw[position + 1:])
                base = (b"SQLite JSONB ordinary text; UTF8: caf\xc3\xa9. " * length)
                text = base[row:row + length]
                json_control.append(
                    text if hit == "none" else text[:position] + b'"' + text[position + 1:]
                )

            label = f"{scope}-{hit}"
            records(build, f"git-{label}", git_control, list(map(blank, git_control)),
                    "controlled whitespace strings", manifest)
            answers = list(map(invalid_jsonb_text, json_control))
            records(build, f"json-{label}", json_control, answers,
                    "controlled JSONB_TEXT payloads", manifest)
            records(build, f"sql-{label}", list(map(jsonb_leaf, json_control)),
                    [int(answer == 0) for answer in answers],
                    "same controlled payloads with SQLite JSONB_TEXT wire headers", manifest)

    blobs = list(dict.fromkeys(
        bytes.fromhex(token.decode())
        for token in re.findall(rb"\bx'((?:[0-9a-f]{2})+)'", sqlite_tests, re.IGNORECASE)
        if len(token) <= 2 * (CAPACITY + 3)
    ))
    records(build, "sql-fixtures", blobs, [UNKNOWN] * len(blobs),
            "distinct original BLOB literals in SQLite test/jsonb01.test", manifest)

    catalog = json.loads((src / "citm_catalog.json").read_bytes())
    payloads = [
        payload for value in json_string_values(catalog)
        if 32 <= len(payload := value.encode("utf-8")) <= CAPACITY
        and invalid_jsonb_text(payload) == 0
    ]
    origin = "unchanged decoded CITM catalog string values compatible with JSONB_TEXT, 32 to 4096 bytes"
    records(build, "json-citm", payloads, [0] * len(payloads), origin, manifest)
    for label in ("train", "test"):
        split = [payload for i, payload in enumerate(payloads) if (i % 5 == 0) == (label == "test")]
        records(build, f"json-citm-{label}", split, [0] * len(split),
                f"{origin}, {label} split by original record order", manifest)
        records(build, f"sql-citm-{label}", list(map(jsonb_leaf, split)), [1] * len(split),
                f"{origin}, {label} split with JSONB_TEXT wire headers", manifest)
    records(build, "sql-citm", list(map(jsonb_leaf, payloads)), [1] * len(payloads),
            origin + ", with JSONB_TEXT wire headers", manifest)
    training = [payload for i, payload in enumerate(payloads) if i % 5 != 0]
    record_overlap(manifest, "json-citm", training, payloads[::5])

    tar_samples = []
    with gzip.open(archive_path, "rb") as raw:
        for offset in offsets:
            raw.seek(offset)
            block = raw.read(512)
            if len(block) != 512:
                raise ValueError("unexpected truncated tar block")
            tar_samples.append(block)
    records(build, "tar-blocks", tar_samples, [int(not any(block)) for block in tar_samples],
            "first 24 member headers and the two genuine zero end-of-archive blocks", manifest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--sqlite-archive", type=Path)
    parser.add_argument("--refresh-derived", action="store_true")
    args = parser.parse_args()
    build = args.build
    if args.refresh_derived:
        path = build / "corpora.json"
        manifest = json.loads(path.read_text())
        mixed_test_sets(build, manifest)
        json_all_lengths(build, build / "src", manifest)
        twitter_text(build, build / "src", manifest)
        temporary = path.with_suffix(".tmp")
        temporary.write_text(json.dumps(manifest, indent=2) + "\n")
        temporary.replace(path)
        return
    src = build / "src"
    src.mkdir(parents=True, exist_ok=True)
    for name, url, sha in SOURCES:
        acquire(src / name, url, sha)

    archive_path = args.sqlite_archive or build / "sqlite.tar.gz"
    acquire(archive_path, f"https://codeload.github.com/sqlite/sqlite/tar.gz/{SQLITE}", SQLITE_SHA256)
    prefix = f"sqlite-{SQLITE}"
    with tarfile.open(archive_path) as archive:
        sqlite_json = archive.extractfile(f"{prefix}/src/json.c").read().decode()
        sqlite_tests = archive.extractfile(f"{prefix}/test/jsonb01.test").read()
        members = archive.getmembers()
        offsets = [member.offset for member in members[:24]] + [archive.offset, archive.offset + 512]
    manifest = {}
    wrappers = Path(__file__).with_name("kernel-wrappers.c")
    prepare_kernels(src, sqlite_json, wrappers)
    prepare_data(build, src, archive_path, offsets, sqlite_tests, manifest)
    mixed_test_sets(build, manifest)
    json_all_lengths(build, src, manifest)
    twitter_text(build, src, manifest)
    (build / "corpora.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
