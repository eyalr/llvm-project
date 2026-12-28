#!/usr/bin/env python3
"""Extract unchanged PHP 7.4.33 ASCII case conversion code for the harness."""

import json
from pathlib import Path
import re
import sys


source = Path(sys.argv[1])
text = source.read_text()
parts = [
    r"\A/\*.*?\*/",
    r"^static const unsigned char tolower_map\[256\] = \{.*?^\};",
    r"^#define zend_tolower_ascii\(c\)[^\n]+",
    r"^ZEND_API char\* ZEND_FASTCALL zend_str_tolower_copy\(.*?^\}",
    r"^ZEND_API void ZEND_FASTCALL zend_str_tolower\(.*?^\}",
]
fragments = []
for part in parts:
    matches = list(re.finditer(part, text, re.MULTILINE | re.DOTALL))
    if len(matches) != 1:
        raise ValueError(f"expected a single PHP source fragment, got {len(matches)}")
    match = matches[0]
    line = text.count("\n", 0, match.start()) + 1
    fragments.append(f"#line {line} {json.dumps(source.as_posix())}\n{match.group()}")

preamble = "#include <stddef.h>\n#define ZEND_API\n#define ZEND_FASTCALL\n"
generated = [fragments[0], preamble, *fragments[1:]]
Path(sys.argv[2]).write_text("\n\n".join(generated) + "\n")
