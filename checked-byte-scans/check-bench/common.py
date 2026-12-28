"""Shared paths and compatibility with the original benchmark package."""

from pathlib import Path
import runpy
from types import SimpleNamespace


EARLY = Path(__file__).resolve().parent.parent / "early-bench"
LENGTHS = (0, 1, 7, 15, 31, 32, 33)


def previous(name):
    return SimpleNamespace(**runpy.run_path(str(EARLY / name)))


def boundary_cases(kernel):
    return [
        (f"{kernel}-bounded", f"{kernel}-n{length}-{hit}")
        for length in LENGTHS
        for hit in (("none",) if length == 0 else ("first", "none") if length == 1
                    else ("first", "last", "none"))
    ]
