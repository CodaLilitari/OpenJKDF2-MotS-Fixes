#!/usr/bin/env python3
"""Extract production jkDSS_SendPlayerLooksTo from src/Dss/jkDSS.c and verify
authoritative late-join model/looks delivery (including CTF NULL saber material
fallback) and the order of Stage 4 messages in src/Dss/sithMulti.c."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]


def extract_function(rel_path: str, name: str) -> str:
    source = (SRC / rel_path).read_text(encoding="utf-8")
    match = re.search(
        r"^(?:static\s+)?[\w *]+\s+" + re.escape(name) + r"\([^;{}]*\)\s*\{",
        source,
        re.M,
    )
    if not match:
        raise ValueError(f"Missing definition for {name} in {rel_path}")
    end = source.index("\n}", match.end()) + 2
    return source[match.start():end]


def verify_source_invariants() -> None:
    multi = (SRC / "Dss/sithMulti.c").read_text(encoding="utf-8")
    m = re.search(
        r"sithMulti_SyncPlayers\(sithMulti_newPlayerId,\s*1\);(.*?)sithMulti_SendWelcome\(sithMulti_newPlayerId,",
        multi,
        re.S,
    )
    if not m or "jkDSS_SendPlayerLooksTo" not in m.group(1):
        raise AssertionError(
            "Stage 4 in src/Dss/sithMulti.c must call jkDSS_SendPlayerLooksTo "
            "between sithMulti_SyncPlayers and sithMulti_SendWelcome"
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()

    verify_source_invariants()

    functions = extract_function("Dss/jkDSS.c", "jkDSS_SendPlayerLooksTo")
    fixture = (SRC / "Tests/late_join_looks_test.c").read_text(encoding="utf-8")
    code = fixture.replace("/* NATIVE_FUNCTIONS */", functions)
    with tempfile.TemporaryDirectory(prefix="late-join-looks-") as temp:
        work = Path(temp)
        (work / "fixture.c").write_text(code, encoding="utf-8")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        subprocess.run([args.cc, *flags, "fixture.c", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
