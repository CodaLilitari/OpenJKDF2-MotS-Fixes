#!/usr/bin/env python3
"""Extract sithMulti_GetSpawnIdx and sithMulti_FindJoinSlot from src/Dss/sithMulti.c
and verify CTF respawn masks (16..31 start room, 0..7 Red, 8..15 Gold), sparse spawn
safety, and session player-cap admission enforcement under ASan/UBSan."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
MULTI = "Dss/sithMulti.c"
FUNCTIONS = ("sithMulti_GetSpawnIdx", "sithMulti_FindJoinSlot")


def production_code():
    source = (SRC / MULTI).read_text(encoding="utf-8")
    code = []
    for name in FUNCTIONS:
        match = re.search(
            r"^(?:static\s+)?[\w *]+\s+" + re.escape(name) + r"\([^;{}]*\)\s*\{",
            source,
            re.M,
        )
        if not match:
            raise ValueError(f"Missing definition for {name} in {MULTI}")
        end = source.index("\n}", match.end()) + 2
        code.append(source[match.start():end])
    return "\n\n".join(code)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    functions = production_code()
    fixture = (SRC / "Tests/ctf_spawn_slot_test.c").read_text(encoding="utf-8")
    code = fixture.replace("/* NATIVE_FUNCTIONS */", functions)
    with tempfile.TemporaryDirectory(prefix="ctf-spawn-slot-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(code, encoding="utf-8")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
