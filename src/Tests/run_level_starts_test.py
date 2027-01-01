"""Compile the real start selection and campaign attachment functions with an isolated level."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    src = Path(__file__).resolve().parents[1]
    flags = ["-std=gnu11", "-O2", "-DNO_JK_MMAP", "-DLINUX", "-DSTDSOUND_OPENAL", "-DQOL_IMPROVEMENTS"]
    if args.sanitize:
        flags.extend(["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-sanitize=alignment"])
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp / "globals.h").write_text("extern struct HostServices* pSithHS;\n", encoding="utf-8")
        with (tmp / "starts.inc").open("w", encoding="utf-8") as out:
            for relative, names in [
                ("World/sithThing.c", ["sithThing_CanSync"]),
                ("Dss/sithMulti.c", ["sithMulti_GetSpawnIdx", "sithMulti_IsLaid", "sithMulti_CoopSyncAttachments"]),
            ]:
                code = (src / relative).read_text(encoding="utf-8", errors="replace")
                for name in names:
                    matches = re.findall(rf"^(?:static )?(?:int|void) {name}\([^;\n]*\)\s*\{{.*?^\}}", code, re.M | re.S)
                    if len(matches) != 1:
                        raise RuntimeError(f"Expected one definition of {name}")
                    print(matches[0], file=out)
        binary = tmp / "starts"
        subprocess.run([args.cc, *flags, f"-I{src}", f"-I{tmp}", str(src / "Tests/level_starts_test.c"),
                        "-o", str(binary)], check=True, timeout=45)
        subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    main()
