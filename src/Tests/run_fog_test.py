#!/usr/bin/env python3
"""Compile and run the standalone sithFog host unit test against production sithFog.cpp."""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"))
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=None,
        help="Optional build directory containing generated/globals.h (auto-detected if omitted)",
    )
    args = parser.parse_args()

    repo = Path(__file__).resolve().parents[2]
    src_dir = repo / "src"
    json_inc = repo / "3rdparty" / "json" / "include"

    with tempfile.TemporaryDirectory(prefix="openjkdf2-fog-test-") as td:
        td_path = Path(td)
        # Provide a minimal globals.h stub if no CMake generated/globals.h is given.
        inc_flags = [f"-I{src_dir}", f"-I{json_inc}"]
        if args.build_dir and (args.build_dir / "generated" / "globals.h").is_file():
            inc_flags.append(f"-I{args.build_dir / 'generated'}")
        else:
            stub_inc = td_path / "stub_inc"
            stub_inc.mkdir()
            (stub_inc / "globals.h").write_text(
                "#pragma once\n"
                "#ifdef __cplusplus\n"
                "extern \"C\" {\n"
                "#endif\n"
                "extern struct HostServices* pSithHS;\n"
                "#ifdef __cplusplus\n"
                "}\n"
                "#endif\n",
                encoding="utf-8",
            )
            inc_flags.append(f"-I{stub_inc}")

        exe = td_path / "fog_test"
        cmd = [
            args.cxx,
            "-std=c++17",
            "-fshort-wchar",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-missing-field-initializers",
            "-DSDL2_RENDER",
            "-DSTDSOUND_NULL",
            "-DQOL_IMPROVEMENTS",
            "-DARCH_64BIT",
            "-DLINUX_TMP",
            "-DNO_JK_MMAP",
            "-DLINUX",
            "-DPLATFORM_LINUX",
            "-DPLATFORM_POSIX",
            *inc_flags,
            str(src_dir / "General" / "sithFog.cpp"),
            str(src_dir / "Tests" / "fog_test.cpp"),
            "-o",
            str(exe),
        ]
        subprocess.run(cmd, check=True)
        res = subprocess.run([str(exe)], cwd=td_path, check=True)
        return res.returncode


if __name__ == "__main__":
    sys.exit(main())
