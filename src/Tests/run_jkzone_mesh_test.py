#!/usr/bin/env python3
"""Exercise the native JK Zone model change from packet construction to playout."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
ZONE = SRC / "Platform/Networking/JKZone"


def section(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first) + len(end)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.getenv("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()

    def read(path):
        return path.read_text(encoding="utf-8")

    types = read(SRC / "types.h")
    motion = read(ZONE / "jkzone_motion.c")
    declarations = [
        section(types, "typedef struct net_msg\n", "} net_msg;"),
        section(types, "typedef struct SithMessage\n", "} SithMessage;"),
        section(read(SRC / "types_enums.h"), "enum DSS_ID\n", "\n};"),
        section(read(SRC / "Dss/sithMulti.h"), "#define NETMSG_START ", "#define NETMSG_LEN").rsplit("#define", 1)[0],
    ]
    functions = [
        section(motion, signature, "\n}") for signature in (
            "int stdComm_JKZone_TimelineTime(",
            "static int motion_Hold(",
            "void stdComm_JKZone_ReplacePendingMesh(",
            "static uint32_t motion_TimedFields(",
            "int stdComm_JKZone_HoldForTimeline(",
        )
    ]
    functions.append(section(read(SRC / "Dss/jkDSS.c"), "void jkDSS_SendJKSetWeaponMesh(", "\n}"))
    test = read(SRC / "Tests/jkzone_mesh_test.c")
    code = (test.replace("/* PACKET_DECLARATIONS */", "\n".join(declarations))
                .replace("/* NATIVE_FUNCTIONS */", "\n".join(functions)))
    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-value"]
    if args.sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
    with tempfile.TemporaryDirectory(prefix="jkzone-mesh-") as folder:
        work = Path(folder)
        (work / "fixture.c").write_text(code, encoding="utf-8")
        subprocess.run([args.cc, *flags, "-I", ZONE, "fixture.c", ZONE / "jkzone_playout.c",
                        "-lm", "-o", "fixture"], cwd=work, check=True, timeout=45)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
