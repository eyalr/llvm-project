#!/usr/bin/env python3
"""Collect CPU time and peak RSS for one compiler invocation."""

import json
from pathlib import Path
import resource
import subprocess
import sys


output, *command = sys.argv[1:]
completed = subprocess.run(command, check=False)
usage = resource.getrusage(resource.RUSAGE_CHILDREN)
result = {
    "cpu_user_ns": round(usage.ru_utime * 1_000_000_000),
    "cpu_system_ns": round(usage.ru_stime * 1_000_000_000),
    "peak_rss_kib": usage.ru_maxrss,
    "returncode": completed.returncode,
}
Path(output).write_text(json.dumps(result, indent=2) + "\n")
sys.exit(completed.returncode if completed.returncode >= 0 else 128 - completed.returncode)
