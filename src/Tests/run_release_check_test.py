#!/usr/bin/env python3
"""Compile the fork's release check rules from stdReleaseCheck.cpp and check
how they read GitHub's answers. With --live REPO COMMIT STATE, also ask GitHub
itself about COMMIT, as the game does, and expect STATE (2 current, 3 newer,
4 unknown); that needs the network and libcurl, so the gate doesn't run it."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "src"
HEADER = "Platform/Common/stdReleaseCheck.h"
SOURCE = "Platform/Common/stdReleaseCheck.cpp"
FUNCTIONS = ("stdReleaseCheck_Printable", "stdReleaseCheck_ResolveRepo", "stdReleaseCheck_ValidRepo", "stdReleaseCheck_ValidTag",
             "stdReleaseCheck_ValidCommit", "stdReleaseCheck_LatestUrl", "stdReleaseCheck_CompareUrl",
             "stdReleaseCheck_ReadLatest", "stdReleaseCheck_ReadCompare", "stdReleaseCheck_AnswerError")
LIVE_FUNCTIONS = ("stdReleaseCheck_Write", "stdReleaseCheck_Get", "stdReleaseCheck_Worker")


def function(source, name):
    match = re.search(r"^static [\w:<>&* ]+?\b" + re.escape(name) + r"\([^;{}]*\)\s*\{", source, re.M)
    if not match:
        raise ValueError(f"Missing definition for {name} in {SOURCE}")
    end = source.index("\n}", match.end()) + 2
    return source[match.start():end]


def struct(source, name):
    match = re.search(r"^struct " + re.escape(name) + r"\n\{.*?^\};", source, re.M | re.S)
    if not match:
        raise ValueError(f"Missing struct {name} in {SOURCE}")
    return match.group()


def production_code():
    header = (SRC / HEADER).read_text(encoding="utf-8")
    source = (SRC / SOURCE).read_text(encoding="utf-8")
    states = re.findall(r"^#define STDRELEASECHECK_(?:OFF|CHECKING|CURRENT|NEWER|UNKNOWN) +\(\d\).*$", header, re.M)
    if len(states) != 5:
        raise ValueError(f"Missing the check's states in {HEADER}")
    limit = re.search(r"^#define STDRELEASECHECK_MAX_ANSWER .*$", source, re.M)
    if not limit:
        raise ValueError(f"Missing STDRELEASECHECK_MAX_ANSWER in {SOURCE}")
    repo = re.search(r"^#define STDRELEASECHECK_DEFAULT_REPO .*$", header, re.M)
    if not repo:
        raise ValueError(f"Missing the default repository in {HEADER}")
    declarations = "\n".join([*states, repo.group(), limit.group(), struct(source, "stdReleaseCheck_Release")])
    rules = "\n".join(function(source, name) for name in FUNCTIONS)
    live = "\n".join([struct(source, "stdReleaseCheck_Job"),
                      *(function(source, name) for name in LIVE_FUNCTIONS)])
    return declarations, rules, live


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.getenv("CXX", "c++"))
    parser.add_argument("--sanitize", action="store_true")
    parser.add_argument("--live", nargs=3, metavar=("REPO", "COMMIT", "STATE"))
    args = parser.parse_args()
    declarations, rules, live = production_code()
    fixture = (SRC / "Tests/release_check_test.cpp").read_text(encoding="utf-8")
    code = (fixture.replace("/* RELEASE_CHECK_DECLARATIONS */", declarations)
                   .replace("/* NATIVE_FUNCTIONS */", rules)
                   .replace("/* LIVE_FUNCTIONS */", live))
    with tempfile.TemporaryDirectory(prefix="release-check-") as temp:
        work = Path(temp)
        (work / "fixture.cpp").write_text(code, encoding="utf-8")
        flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-isystem", str(ROOT / "3rdparty/json/single_include")]
        libraries = []
        if args.live:
            flags += ["-DRELEASE_CHECK_LIVE", "-DPLATFORM_NO_CACERT_BLOB", "-pthread"]
            libraries = ["-lcurl"]
        if args.sanitize:
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        subprocess.run([args.cxx, *flags, "fixture.cpp", *libraries, "-o", "fixture"], cwd=work, check=True, timeout=120)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)
        if args.live:
            subprocess.run([work / "fixture", *args.live], cwd=work, check=True, timeout=60)


if __name__ == "__main__":
    main()
