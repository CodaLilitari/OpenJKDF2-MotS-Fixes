#!/usr/bin/env python3
"""Compile the in-game console's line wrapping from jkQuakeConsole.c and check
that long lines are stored in pieces that fit the screen."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
CONSOLE = "Main/jkQuakeConsole.c"
FUNCTIONS = ("jkQuakeConsole_TextWidth", "jkQuakeConsole_StoreLine", "jkQuakeConsole_PrintLine")
DEFINES = ("JKQUAKECONSOLE_NUM_LINES", "JKQUAKECONSOLE_WRAP_LEN")


def production_code():
    source = (SRC / CONSOLE).read_text(encoding="utf-8")
    defines = []
    for name in DEFINES:
        match = re.search(r"^#define " + name + r" \(\d+\)$", source, re.M)
        if not match:
            raise ValueError(f"Missing {name} in {CONSOLE}")
        defines.append(match.group())
    code = []
    for name in FUNCTIONS:
        match = re.search(r"^[\w *]+ " + re.escape(name) + r"\([^;{}]*\)\s*\{", source, re.M)
        if not match:
            raise ValueError(f"Missing definition for {name} in {CONSOLE}")
        end = source.index("\n}", match.end()) + 2
        code.append(source[match.start():end])
    return "\n".join(defines), "\n".join(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    defines, functions = production_code()
    fixture = (SRC / "Tests/console_wrap_test.c").read_text(encoding="utf-8")
    code = defines + "\n" + fixture.replace("/* NATIVE_FUNCTIONS */", functions)
    with tempfile.TemporaryDirectory(prefix="console-wrap-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(code, encoding="utf-8")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
