#!/usr/bin/env python3
"""Extract SessionSlotLimit, RealConnectedPlayers, Unwelcome, HasFreeSlot, and
WelcomePeer from src/Platform/Networking/JKZone/stdComm_JKZone.cpp and verify
that WelcomePeer preserves jkPlayer_maxPlayers while enforcing the session cap."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
JKZONE = "Platform/Networking/JKZone/stdComm_JKZone.cpp"
FUNCTIONS = (
    "SessionSlotLimit",
    "RealConnectedPlayers",
    "Unwelcome",
    "HasFreeSlot",
    "WelcomePeer",
)


def production_code():
    source = (SRC / JKZONE).read_text(encoding="utf-8")
    code = []
    for name in FUNCTIONS:
        match = re.search(
            r"^static\s+[\w *]+\s+" + re.escape(name) + r"\([^;{}]*\)\s*\{",
            source,
            re.M,
        )
        if not match:
            raise ValueError(f"Missing definition for {name} in {JKZONE}")
        end = source.index("\n}", match.end()) + 2
        code.append(source[match.start():end])
    return "\n\n".join(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.getenv("CXX", "c++"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    fixture = (SRC / "Tests/jkzone_welcome_cap_test.cpp").read_text(encoding="utf-8")
    code = fixture.replace("/* NATIVE_FUNCTIONS */", production_code())
    with tempfile.TemporaryDirectory(prefix="jkzone-welcome-cap-") as temp:
        work = Path(temp)
        (work / "fixture.cpp").write_text(code, encoding="utf-8")
        flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([args.cxx, *flags, "fixture.cpp", "-o", "fixture"], cwd=work, check=True, timeout=60)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
