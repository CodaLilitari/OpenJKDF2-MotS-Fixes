#!/usr/bin/env python3
"""motion.py --engine E --game DIR LEVEL "X Y Z YAW FORWARD JUMP DUCKED SECONDS [LIFT]/..." [x<12.95] [s134] : motions tried out in the engine

One motion per slash: from where, which way he looks, how hard he presses forward (0 to 1), when he jumps (-1: never),
ducked (1) or not (0), for how long, and for a Force jump how fast it lifts him. One line for each: the highest point,
the first moment beyond a limit or in a room, and the end. -v prints every step."""
import argparse, os, re, subprocess, sys, tempfile
from pathlib import Path

TOOL = Path(__file__).resolve().parents[1] / "campaign_pilot.py"
a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument("--engine", required=True, type=Path)
a.add_argument("--game", required=True, type=Path)
a.add_argument("-v", action="store_true")
a.add_argument("level")
a.add_argument("motions")
a.add_argument("limits", nargs="*")
argv = [" " + x if re.match(r"-[\d.]", x) else x for x in sys.argv[1:]]  # a motion that begins at a negative x
o = a.parse_args(argv)

with tempfile.TemporaryDirectory() as work:  # a map that is there already stays as it is
    subprocess.run([sys.executable, str(TOOL), "prepare", o.level, "--again", "--engine", str(o.engine), "--game", str(o.game), "--work", work],
                   env={**os.environ, "OPENJKDF2_PILOT_PROBE": o.motions.strip()}, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    said = Path(work, "survey", o.level, "engine.out")
    lines = said.read_text(errors="replace").splitlines() if said.exists() else []

rows = []
for line in lines:
    if line.startswith("probe from"):
        rows.append([])
    elif rows:
        m = re.match(r"\s+([\d.]+)\s+(-?[\d.]+) (-?[\d.]+) (-?[\d.]+)\s+v \S+ \S+ (\S+) (\w+) sec (-?\d+)", line)
        if m:
            rows[-1].append((*map(float, m.groups()[:5]), m[6], int(m[7])))
            if o.v:
                print(len(rows) - 1, line)
if not rows:
    sys.exit("the engine said nothing: is this the right game and an engine with agent hooks?")
for name, row in zip(o.motions.split("/"), rows):
    if not row:
        print(name.strip(), "| no room there")
        continue
    top = max(row, key=lambda r: r[3])
    out = [name.strip(), f"top {top[3]:.2f} at {top[0]:.2f} s"]
    for limit in o.limits:
        if limit[0] == "s":
            hit = next((r for r in row if r[6] == int(limit[1:])), None)
        else:
            axis, sign, value = "xyz".index(limit[0]) + 1, limit[1], float(limit[2:])
            hit = next((r for r in row if (r[axis] < value if sign == "<" else r[axis] > value)), None)
        out.append(f"{limit}: " + ("never" if not hit else f"{hit[0]:.2f} s at {hit[1]:.2f} {hit[2]:.2f} {hit[3]:.2f}, rising {hit[4]:.2f}"))
    end = row[-1]
    print(" | ".join(out + [f"ends at {end[1]:.2f} {end[2]:.2f} {end[3]:.2f}, {end[5]}, room {end[6]}"]))
