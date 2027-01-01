#!/usr/bin/env python3
"""A file that an earlier directory has and a later one has too, as a loose file,
must not stay open in the first: the production functions of src/Main/jkRes.c."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_late_join_looks_test import extract_function

SRC = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()

    code = "\n\n".join(extract_function("Main/jkRes.c", name) for name in ("jkRes_FileOpen", "jkRes_FileClose"))
    fixture = (SRC / "Tests/gob_handles_test.c").read_text(encoding="utf-8").replace("/* NATIVE_FUNCTIONS */", code)
    with tempfile.TemporaryDirectory(prefix="gob-handles-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(fixture, encoding="utf-8")
        # -Wall only: the decompiled function has an unused variable and cuts long paths on purpose.
        flags = ["-std=c11", "-Wall"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
