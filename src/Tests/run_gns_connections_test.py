#!/usr/bin/env python3
"""Compile what stdComm_GNS.cpp does as players come and go, for a host and a guest, and
check that the end of the last game's connections leaves the next game alone."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src/Platform/Networking/GNS/stdComm_GNS.cpp"
START = "    void OnSteamNetConnectionStatusChanged( SteamNetConnectionStatusChangedCallback_t *pInfo )\n"


def handler(source: str, name: str, signature: str = START) -> str:
    """The class's own function, down to the brace that closes it."""
    at = source.index(signature, source.index(f"class {name}"))
    return source[at:source.index("\n    }\n", at) + 7]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.getenv("CXX", "c++"))
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    source = SOURCE.read_text(encoding="utf-8").replace("\r\n", "\n")
    code = (ROOT / "src/Tests/gns_connections_test.cpp").read_text(encoding="utf-8")
    multi = (ROOT / "src/Dss/sithMulti.c").read_text(encoding="utf-8")
    at = multi.index("int sithMulti_ShouldReportDisconnect(")
    code = code.replace("/* DISCONNECT */", multi[at:multi.index("\n}", at) + 2])
    code = code.replace("/* COUNT */", handler(source, "GNSServer", "    int RealConnectedPlayers()"))
    code = code.replace("/* HOST */", handler(source, "GNSServer")).replace("/* GUEST */", handler(source, "GNSClient"))
    with tempfile.TemporaryDirectory(prefix="gns-connections-") as temp:
        work = Path(temp)
        (work / "fixture.cpp").write_text(code, encoding="utf-8")
        flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused", "-DNDEBUG"]
        if args.sanitize:
            flags += ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
        subprocess.run([args.cxx, *flags, "fixture.cpp", "-o", "fixture"], cwd=work, check=True, timeout=120)
        subprocess.run([work / "fixture"], cwd=work, check=True, timeout=15)


if __name__ == "__main__":
    main()
