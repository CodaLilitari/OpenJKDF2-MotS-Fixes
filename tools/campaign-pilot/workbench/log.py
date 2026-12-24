#!/usr/bin/env python3
"""log.py RUN [-t [FROM]] [-n LINES] : where a run is, or with -t what its two logs have to tell (from this second of the level on), without the heartbeat

Without -t: for each player the levels so far, the deaths, and when he came to the last steps of the present level."""
import argparse, re, sys
from pathlib import Path

a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument("run", type=Path)
a.add_argument("-t", type=float, nargs="?", const=0, metavar="FROM")
a.add_argument("-n", type=int, default=60)
o = a.parse_args()
HUM = re.compile(r" at -?[\d.]+ -?[\d.]+ -?[\d.]+ sec |^[\d.]+ (frames|allowance|agree|AGREE|~|screen|fighting|route|fires|no shot|hurt|Force energy|held up|wriggling|go (push|jump|drop|climb))|lift \d+ (stops|leaves)| first at")
for seat in ("host", "client"):
    log = o.run / f"{seat}.log"
    if not log.exists():
        continue
    lines = log.read_text(errors="replace").splitlines()
    begins = [i for i, l in enumerate(lines) if re.match(r"[\d.]+ level \S+ things", l)]
    here = lines[begins[-1]:] if begins else lines
    if o.t is None:
        steps = [f"{m[2]}@{float(m[1]):.0f}" for m in (re.match(r"([\d.]+) step (\d+)", l) for l in here) if m]
        print(seat, *(lines[i].split()[2] for i in begins), "| deaths", sum(" died at" in l for l in lines), "| steps", *steps[-12:])
        continue
    print("==", seat)
    last, more, shown = "", 0, 0
    for l in here:
        if HUM.search(l) or not re.match(r"[\d.]+ ", l) or float(l.split()[0]) < o.t:
            continue
        said = re.sub(r"^[\d.]+ ", "", l)
        key = re.sub(r" at -?\d.*", "", said)
        if key == last:
            more += 1
            continue
        if more:
            print(f"    and {more} more like it")
        last, more = key, 0
        print(l[:170])
        shown += 1
        if shown >= o.n:
            break
out = Path(f"{o.run}.out")
if o.t is None and out.exists():
    print(out.read_text(errors="replace").strip()[:400])
