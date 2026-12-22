#!/usr/bin/env python3
"""A late joiner has to hear of the rooms that a script opened before he came:
the production functions of src/World/sithSector.c, and that every place in
src/Dss/sithMulti.c which picks the rooms to send asks them."""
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
FUNCTIONS = ("sithSector_RememberOpened", "sithSector_DiffersFromStart", "sithSector_ShowSectorAdjoins",
             "sithSector_HideSectorAdjoins", "sithSector_FreeWorldSectors")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()

    multi = (SRC / "Dss/sithMulti.c").read_text(encoding="utf-8")
    if "SITH_SECTOR_ADJOINSOFF" in multi or multi.count("sithSector_DiffersFromStart(") != 4:
        raise AssertionError("src/Dss/sithMulti.c must ask sithSector_DiffersFromStart which rooms to send")

    source = (SRC / "World/sithSector.c").read_text(encoding="utf-8")
    state = re.findall(r"^static [^\n(]*sithSector_\w*WasOpened\w*;$", source, re.M)
    if len(state) != 2:
        raise AssertionError("the memory of opened rooms has changed; update this test")
    code = "\n".join(state) + "\n" + "\n\n".join(extract_function("World/sithSector.c", name) for name in FUNCTIONS)
    fixture = (SRC / "Tests/opened_rooms_test.c").read_text(encoding="utf-8").replace("/* NATIVE_FUNCTIONS */", code)
    with tempfile.TemporaryDirectory(prefix="opened-rooms-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(fixture, encoding="utf-8")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
