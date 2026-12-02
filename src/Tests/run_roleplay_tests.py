#!/usr/bin/env python3
"""Compile and run the OpenJKDF2 Roleplay Mod pure host unit tests under ASan + UBSan."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def find_compiler(preferred: str | None = None) -> str:
    candidates = [preferred] if preferred else ["cc", "gcc", "clang"]
    for cand in candidates:
        if cand and shutil.which(cand):
            return cand
    raise RuntimeError("No C compiler found in PATH")


def main() -> int:
    parser = argparse.ArgumentParser(description="Run Roleplay Mod host unit tests (ASan + UBSan)")
    parser.add_argument("--cc", default=None, help="C compiler to use")
    args = parser.parse_args()

    cc = find_compiler(args.cc)
    with tempfile.TemporaryDirectory(prefix="openjk-rp-tests-") as tmpdir:
        binary = Path(tmpdir) / "test_roleplay_host"
        compile_cmd = [
            cc,
            "-std=c11",
            "-O1",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-fsanitize=address,undefined",
            "-fno-omit-frame-pointer",
            f"-I{ROOT / 'src'}",
            str(ROOT / "src/Gameplay/jkRoleplayPure.c"),
            str(ROOT / "src/Tests/test_roleplay_host.c"),
            "-lm",
            "-o",
            str(binary),
        ]
        print("$", " ".join(compile_cmd), flush=True)
        subprocess.run(compile_cmd, check=True)

        print("$", str(binary), flush=True)
        subprocess.run([str(binary)], check=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
