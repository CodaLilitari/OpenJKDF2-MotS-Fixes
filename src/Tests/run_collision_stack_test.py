#!/usr/bin/env python3
"""Run bounded production collision stack checks without assets or an engine build.

Usage: python3 src/Tests/run_collision_stack_test.py --cc gcc --sanitize
Checks desktop standalone (16 slots), retro-homebrew (4 slots), and legacy
mmap (4 slots) builds of the extracted sithCollision.c routines under ASan/UBSan.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, find_compiler

ROOT = Path(__file__).resolve().parents[2]
PATHS = ("src/Engine/sithCollision.c", "src/engine_config.h", "symbols.syms")
EXPECTED_SYMS = (
    "sithCollision_aNumSearchedSectors 0x847F28 int[SITHCOLLISION_MAX_STACK]",
    "sithCollision_aCollisions 0x00848628 sithCollisionSearchResult[SITHCOLLISION_MAX_STACK]",
    "sithCollision_aNumStackCollisions 0x84DA28 int[SITHCOLLISION_MAX_STACK]",
    "sithCollision_apSearchedSectors 0x0084D628 sithCollisionSectorEntry[SITHCOLLISION_MAX_STACK]",
)
FUNCTIONS = (
    ("sithCollision_PopStack", r"^SithCollision\*\s+sithCollision_PopStack\s*\("),
    ("sithCollision_SearchForCollisions", r"^flex_t\s+sithCollision_SearchForCollisions\s*\("),
    ("sithCollision_DecreaseStackLevel", r"^void\s+sithCollision_DecreaseStackLevel\s*\("),
    ("sithCollision_SearchForThingCollisions", r"^flex_t\s+sithCollision_SearchForThingCollisions\s*\("),
    ("sithCollision_SearchForSurfaceCollisions", r"^void\s+sithCollision_SearchForSurfaceCollisions\s*\("),
    ("sithCollision_FindSectorInRadius", r"^SithSector\*\s+sithCollision_FindSectorInRadius\s*\("),
    ("sithCollision_MoveThing", r"^flex_t\s+sithCollision_MoveThing\s*\("),
    ("sithCollision_HasLOS", r"^int\s+sithCollision_HasLOS\s*\("),
    ("sithCollision_PopClosest", r"^static SithCollision\*\s+sithCollision_PopClosest\s*\("),
    ("sithCollision_RaycastFromCamera", r"^SithThing\*\s+sithCollision_RaycastFromCamera\s*\("),
    ("sithCollision_RaycastSector", r"^SithThing\*\s+sithCollision_RaycastSector\s*\("),
    ("sithCollision_CheckPathClear", r"^int\s+sithCollision_CheckPathClear\s*\("),
)


def prepare(directory):
    originals = {name: (ROOT / name).read_bytes() for name in PATHS}
    sources = {name: value.decode("utf-8").replace("\r\n", "\n")
               for name, value in originals.items()}

    syms_lines = {line.strip() for line in sources["symbols.syms"].splitlines()}
    for expected in EXPECTED_SYMS:
        if expected not in syms_lines:
            raise RuntimeError(f"Missing expected symbols.syms entry: {expected}")

    code = sources["src/Engine/sithCollision.c"]
    extracted = [extract_block(code, pattern, name) for name, pattern in FUNCTIONS]
    (directory / "collision_operations.inc").write_text("\n\n".join(extracted) + "\n", encoding="utf-8")
    shutil.copyfile(Path(__file__).with_name("collision_stack_test.c"), directory / "collision_stack_test.c")
    return originals


def run(compiler, sanitize):
    flags = [
        "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
        "-Wno-unused-variable", "-Wno-sign-compare", "-Wno-unused-function",
        "-Wno-parentheses",
        "-fno-strict-aliasing", f"-I{ROOT / 'src'}",
    ]
    if sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    env = os.environ.copy()
    env.setdefault("UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1")
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0:halt_on_error=1")
    print(subprocess.check_output([compiler, "--version"], text=True).splitlines()[0], flush=True)

    configs = (
        ("standalone-16", ["-DNO_JK_MMAP"]),
        ("retro-homebrew-4", ["-DNO_JK_MMAP", "-DTARGET_RETRO_HOMEBREW"]),
        ("legacy-mmap-4", []),
    )
    with tempfile.TemporaryDirectory(prefix="openjk-collision-stack-") as temporary:
        directory = Path(temporary)
        originals = prepare(directory)
        for label, defines in configs:
            binary = directory / (label + (".exe" if os.name == "nt" else ""))
            subprocess.run(
                [compiler, *flags, *defines, "collision_stack_test.c", "-lm", "-o", str(binary)],
                cwd=directory, env=env, check=True, timeout=60,
            )
            result = subprocess.run(
                [str(binary)], cwd=directory, env=env, text=True,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30,
            )
            if result.returncode:
                raise RuntimeError(f"{label} failed ({result.returncode})\n{result.stdout}{result.stderr}")
            if result.stderr:
                print(result.stderr, file=sys.stderr, end="")
            print(f"{label}: {result.stdout.strip()}", flush=True)
        for name, content in originals.items():
            if (ROOT / name).read_bytes() != content:
                raise RuntimeError(f"Production input changed during the test: {name}")
            print(f"SHA256 {hashlib.sha256(content).hexdigest()} {name}")
        print("PASS all three collision stack layouts; production inputs unchanged")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    run(find_compiler(args.cc), args.sanitize)
