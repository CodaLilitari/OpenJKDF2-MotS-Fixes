#!/usr/bin/env python3
"""Compile the actual projectile-emission and saber-admission code against generated fixtures."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from run_cog_locality_test import find_compiler


def collector_fixture(source, header):
    """Exercise the remaining slot after a player headlight at each collector."""
    limit = re.search(r"^#define SITHREND_NUM_LIGHTS\s+\(\d+\)", header, re.MULTILINE)[0]
    conditions = re.findall(r"^\s*if\s*\(([^()\n]*->actorParams\.timeLeftLengthChange[^()\n]*)\)",
                            source, re.MULTILINE)
    if len(conditions) != 4:
        raise ValueError("Review the expected four saber light collectors")
    lines = [limit, "static void testCollectorLimits(void) {",
             "    struct { struct { float timeLeftLengthChange; } actorParams; } source = {{1.0f}};"]
    for condition in conditions:
        thing = re.search(r"(\w+)->actorParams", condition)[1]
        counter = "sithRender_numThingLights" if thing == "i" else "lightIdx"
        lines.extend([
            "    {",
            f"        int {counter} = SITHREND_NUM_LIGHTS - 1;",
            f"        (void){counter};",
            f"        assert({condition.replace(thing + '->', 'source.')});",
            f"        ++{counter};",
            f"        assert(!({condition.replace(thing + '->', 'source.')}));",
            "    }"
        ])
    return "\n".join([*lines, "}"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    engine = tests.parent / "Engine"
    source = (engine / "sithRender.c").read_text(encoding="utf-8")
    start = source.index("#define SITHRENDER_EMISSION_TINT")
    end = source.index("// Added: colored saber glow. Room for", start)
    with tempfile.TemporaryDirectory(prefix="openjk-projectile-light-") as tmp:
        work = Path(tmp)
        (work / "projectile-glow.inc").write_text(source[start:end], encoding="utf-8")
        (work / "collector-limits.inc").write_text(
            collector_fixture(source, (engine / "sithRender.h").read_text(encoding="utf-8")),
            encoding="utf-8")
        compiler = find_compiler(args.cc)
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-DSDL2_RENDER"]
        if args.sanitize:
            flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"])
        for target, extra in (("accelerated", []), ("retro", ["-DTARGET_RETRO_HOMEBREW",
                                                           "-Wno-unused-function", "-Wno-unused-variable"])):
            binary = work / (target + (".exe" if os.name == "nt" else ""))
            command = [compiler, *flags, *extra, "-I", str(work),
                       str(tests / "projectile_glow_test.c"), "-o", str(binary)]
            subprocess.run(command, cwd=work, check=True, timeout=90)
            subprocess.run([str(binary)], cwd=work, check=True, timeout=30)


if __name__ == "__main__":
    main()
