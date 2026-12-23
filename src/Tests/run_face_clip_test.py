#!/usr/bin/env python3
"""A lit face has to be cut alike wherever it lies in memory: the production
function rdClip_Face3GS of src/Engine/rdClip.c with buffers far apart."""
import argparse
import os
from pathlib import Path
import re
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

    types = (SRC / "types.h").read_text(encoding="utf-8")
    frustum = re.search(r"typedef struct rdClipFrustum\n\{.*?\n\} rdClipFrustum;", types, re.S)
    status = re.findall(r"^\s*CLIPSTAT_\w+\s*=\s*\w+,?.*$|^#define CLIPSTAT_\w+ .*$", "\n".join(
        path.read_text(encoding="utf-8") for path in (SRC / "types_enums.h", SRC / "Engine/rdClip.h", SRC / "types.h") if path.exists()), re.M)
    if not frustum or not status:
        raise AssertionError("the frustum or the clip status has moved; update this test")
    flags_code = "\n".join(line for line in status if line.startswith("#"))
    values = [line.split("//")[0].strip().rstrip(",") for line in status if not line.startswith("#")]
    if values:
        flags_code += "\nenum { " + ", ".join(values) + " };"
    code = extract_function("Engine/rdClip.c", "rdClip_Face3GS").replace("INST_WORKBUFS\n", "\n")
    fixture = (SRC / "Tests/face_clip_test.c").read_text(encoding="utf-8")
    fixture = fixture.replace("/* NATIVE_FRUSTUM */", frustum.group(0) + "\n" + flags_code).replace("/* NATIVE_FUNCTIONS */", code)
    with tempfile.TemporaryDirectory(prefix="face-clip-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(fixture, encoding="utf-8")
        flags = ["-std=gnu11", "-Wall", "-Wno-unused"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([args.cc, *flags, "fixture.c", "-lm", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
