#!/usr/bin/env python3
"""Exercise the saber emission resolver with generated blade and weapon textures."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from run_cog_locality_test import find_compiler


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--sanitize", action="store_true",
                        help="Enable AddressSanitizer and UndefinedBehaviorSanitizer")
    args = parser.parse_args()
    compiler = find_compiler(args.cc)
    tests = Path(__file__).resolve().parent
    source = (tests.parent / "Gameplay" / "jkSaber.c").read_text(encoding="utf-8")
    binding = source.index("int jkSaber_SetWeaponModel(")
    binding_end = source.index("\n}\n", binding) + 3
    first = source.index("typedef struct jkSaberBladeColor")
    last = source.index("#endif // !TARGET_RETRO_HOMEBREW", first)
    with tempfile.TemporaryDirectory(prefix="openjk-saber-glow-") as directory:
        work = Path(directory)
        (work / "saber-glow.inc").write_text(source[binding:binding_end] + source[first:last], encoding="utf-8")
        binary = work / ("saber-glow.exe" if os.name == "nt" else "saber-glow")
        command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                   "-I", str(work), str(tests / "saber_glow_test.c"),
                   "-o", str(binary)]
        if args.sanitize:
            command.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"])
        if os.name != "nt":
            command.append("-lm")
        subprocess.run(command, cwd=work, check=True)
        subprocess.run([str(binary)], cwd=work, check=True)


if __name__ == "__main__":
    main()
