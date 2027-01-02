#!/usr/bin/env python3
"""Verify competitive join callbacks and targeted spectator appearances."""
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
    # The welcome fixture exercises activation and roster order. Check here
    # that the same path reaches the appearance callback we compile below.
    startup = extract_function("Dss/jkDSS.c", "jkDSS_Startup")
    activate = extract_function("Dss/sithMulti.c", "sithMulti_ActivateJoined")
    feed = extract_function("Dss/sithMulti.c", "sithMulti_FeedKeyframe")
    if "sithMulti_SetHandleridk(jkDSS_idk4)" not in startup or "sithMulti_pfNewPlayerJoinedCallback()" not in activate:
        raise AssertionError("A new player must trigger the local appearance announcement")
    if "jkDSS_SendPlayerLooksTo(" not in feed:
        raise AssertionError("The spectator keyframe must include current player appearances")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()

    verify_source_invariants()

    functions = "\n".join(extract_function("Dss/jkDSS.c", name)
                          for name in ("jkDSS_idk4", "jkDSS_SendPlayerLooksTo"))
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
