#!/usr/bin/env python3
"""Compile JK Zone's console line splitter and lobby list fitting from the
source and check them against long lines and an uneven font."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
FUNCTIONS = {
    "Main/sithCommand.c": ("sithCommand_PrintJKZoneLines",),
    "Platform/Networking/JKZone/jkzone_lobby.cpp": ("Measure", "FitWidth", "Wrap", "PushOnline"),
}


def production_functions():
    code = []
    for path, names in FUNCTIONS.items():
        source = (SRC / path).read_text(encoding="utf-8")
        for name in names:
            match = re.search(r"^[\w *]+ " + re.escape(name) + r"\([^;{}]*\)\s*\{", source, re.M)
            if not match:
                raise ValueError(f"Missing definition for {name} in {path}")
            end = source.index("\n}", match.end()) + 2
            code.append(source[match.start():end])
    return "\n".join(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.getenv("CXX", "c++"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    fixture = (SRC / "Tests/jkzone_text_test.cpp").read_text(encoding="utf-8")
    command = (SRC / "Main/sithCommand.c").read_text(encoding="utf-8")
    cols = re.search(r"^#define SITHCOMMAND_JKZONE_COLS \(\d+\)$", command, re.M)
    if not cols:
        raise ValueError("Missing SITHCOMMAND_JKZONE_COLS in Main/sithCommand.c")
    code = fixture.replace("/* NATIVE_FUNCTIONS */", cols.group() + "\n" + production_functions())
    with tempfile.TemporaryDirectory(prefix="jkzone-text-") as temp:
        work = Path(temp)
        (work / "fixture.cpp").write_text(code, encoding="utf-8")
        flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        subprocess.run([args.cxx, *flags, "fixture.cpp", "-o", "fixture"], cwd=work, check=True, timeout=60)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
