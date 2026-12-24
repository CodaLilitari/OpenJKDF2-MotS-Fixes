#!/usr/bin/env python3
"""A guest presses Cancel while the level is being sent, and joins again. Do they get all of it?

Usage: cancel_join.py DRIVER LEVEL STAGE [jk|mots]

DRIVER is built with `src/Tests/run_coop_world_e2e_test.py --build-dir BUILD --build-only FOLDER`, and STAGE is the
stage_jk or stage_mots that a run of that test leaves in its --stage folder. "0 differ" is right.
"""
import re
import sys
import tempfile
import time
import types
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "src" / "Tests"))
from run_coop_world_e2e_test import Party, after_scene, brief, compare, everywhere

LINES = r"Joiner|JoinRequest|Idk|idk|Last sync|has left|Assigning|Connection |Sending the final|Too many|DIALOG|left"


def told(log: Path) -> list[str]:
    return [line.strip()[:160] for line in log.read_text(errors="replace").replace("\r", "\n").split("\n") if re.search(LINES, line)]


def main() -> int:
    if len(sys.argv) not in (4, 5):
        print(__doc__)
        return 2
    driver, level, stage = Path(sys.argv[1]).resolve(), sys.argv[2], Path(sys.argv[3])
    game = sys.argv[4] if len(sys.argv) > 4 else "jk"
    options = types.SimpleNamespace(driver=driver, libs=str(driver.parent), wait=9)
    with tempfile.TemporaryDirectory(prefix="cancel-") as tmp:
        for n, (ms, pause) in enumerate(((1200, 0.0), (1200, 9.0), (2500, 0.0))):
            party = Party(options, stage, Path(tmp) / f"p{n}", game, 27440 + n)
            try:
                host = party.host(level)
                time.sleep(1)
                after_scene(host)
                everywhere(host, host)
                time.sleep(9)
                guest = party.start("Guest")
                guest.do(f"cancel {ms}")
                guest.do(f"join {party.port}", 90)
                guest.until("in the menu", lambda s: s["menu"], 20)
                print(f"[cancel after {ms} ms, join again after {pause:g} s] host still sending: {host.state()['joining']}", flush=True)
                time.sleep(pause)
                state = host.state()
                print(f"  by then: sending {state['joining']}, {brief(state)}")
                try:
                    guest.do(f"join {party.port}", 90)
                    party.together(host, guest)
                    time.sleep(2.5)
                    after_scene(host, guest)
                    what, out = compare(host, guest)
                    print(f"  {what}; {len(out)} differ")
                    for line in out[:8]:
                        print("    ", line)
                except (RuntimeError, ValueError) as error:  # ValueError: names that can't be read
                    print(f"  the second join: {type(error).__name__}: {error}")
                print("   | " + "\n   | ".join(told(host.folder / "Host.log")[-22:]), flush=True)
            finally:
                party.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
