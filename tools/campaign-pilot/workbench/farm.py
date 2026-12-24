#!/usr/bin/env python3
"""farm.py --engine E [--jk DIR] [--mots DIR] LEVEL... : each level again and again from its own start, several pairs side by side

The level with the fewest runs on this engine goes first. Results are added to OUT/farm.txt, one line per run; the logs of
every failure stay in OUT/keep. Call it again to go on. The words `jk` and `mots` stand for all levels of a game.

A Mysteries of the Sith level begins with the powers the pair has by then in a real campaign. That makes the run a test,
and its log says so. Only `campaign_pilot.py campaign` gives evidence of a playthrough."""
import argparse, os, re, shutil, signal, subprocess, sys, time
from pathlib import Path

TOOL = Path(__file__).resolve().parents[1] / "campaign_pilot.py"
# bins: 14 mana, 20 rank, 21 jump, 22 speed, 23 seeing, 24 pull, 25 healing, 26 persuasion; w9: they come after nine seconds
POWERS = {
    "s1l1_rebelbase": "",
    "s1l2_astcrust": "i20=4 i21=4 i22=1 i23=4 i24=4 i14=200",
    "s1l3_astcore": "i20=4 i21=4 i22=1 i23=4 i24=4 i14=200",
    "s1l4_astdestruct": "i20=6 i21=4 i22=1 i23=4 i24=4 i25=4 i26=1 i14=300",
    "s2l1_palace": "",
    "s2l2a_katraasii": "i20=3 i21=3 i23=1 i24=2 i14=150",
    "s2l2b_katraasii": "w9 i20=4 i21=4 i24=4 i25=2 i14=200",
    "s2l4_stronghold": "w9 i20=4 i21=4 i24=4 i25=2 i14=200",
    "s4l1_escortship": "w9 i20=5 i21=4 i24=4 i25=4 i14=250",
    "s4l2_shipyards": "w9 i20=5 i21=4 i24=4 i25=4 i14=250",
    "s4l3_kaerobanibase": "w9 i20=5 i21=4 i24=4 i25=4 i14=250",
    "s5l2_darkswamp": "i20=6 i21=4 i24=4 i25=4 i23=1 i26=1 i14=300",
    "s5l3_uppersith": "i20=7 i21=4 i24=4 i25=4 i23=1 i26=1 i14=350",
    "s5l4_lowersith": "i20=8 i21=4 i24=4 i25=4 i23=3 i26=1 i14=400",
}
JK = ("01narshadda 02narshadda 03katarn 04escapehouse 06abarons 06bbarons 07yun 08escape88 09fuelstation 10cargo 11gorc "
      "12escape 14tower 15maw 16aescapeship 17asarris 18ascend 19a 19b 20aboc 21ajerec").split()

a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument("levels", nargs="+")
a.add_argument("--engine", type=Path, required=True)
a.add_argument("--jk", type=Path)
a.add_argument("--mots", type=Path)
a.add_argument("--work", type=Path, default=Path(os.environ.get("OPENJKDF2_PILOT_WORK", Path.home() / ".cache/openjkdf2-campaign-pilot")))
a.add_argument("--out", type=Path, default=Path("."))
a.add_argument("-t", type=float, default=1e9, help="stop after so many seconds; what still runs then does not count")
a.add_argument("-n", type=int, default=1, help="runs wanted per level")
a.add_argument("-p", type=int, default=max(1, (os.cpu_count() or 2) // 2), help="pairs side by side: two cores each")
a.add_argument("-s", type=float, default=3, help="speed of the clock")
a.add_argument("--stall", type=int, default=300, help="seconds of game time without headway that end a run")
o = a.parse_args()

levels = [x for l in o.levels for x in (JK if l == "jk" else list(POWERS) if l == "mots" else [l])]
engine = o.engine.resolve(); name = engine.name; out = o.out.resolve(); table = out / "farm.txt"
(out / "runs").mkdir(parents=True, exist_ok=True)
rows = [l.rstrip("\n").split("\t") for l in table.open()] if table.exists() else []
number = max([int(r[5][1:]) for r in rows if len(r) > 5 and r[5][1:].isdigit()] or [0])
begun = time.time(); running = []


def runs(level):
    return sum(r[0] == name and r[1] == level for r in rows) + sum(x[1] == level for x in running)


def usual(level):
    took = [float(r[3]) for r in rows if r[1] == level and r[2] == "PASS"][-6:]
    return max(took) * 1.15 + 8 if took else 90


def start(level):
    global number
    number += 1
    run = out / "runs" / f"f{number}"
    shutil.rmtree(run, ignore_errors=True)
    mots = re.match(r"s\d", level)
    game = o.mots if mots else o.jk
    if not game:
        sys.exit(f"where is the game of {level}? --{'mots' if mots else 'jk'} DIR")
    command = [sys.executable, str(TOOL), "play", level, "--engine", str(engine), "--game", str(game), "--work", str(o.work), "--trace", "1",
               "--no-pictures", "--speed", str(o.s), "--run", str(run), "--stall", str(o.stall)]
    if POWERS.get(level):
        command += ["--start", "0 0 0 -99 " + POWERS[level]]
    running.append((subprocess.Popen(command, stdout=open(f"{run}.out", "w"), stderr=subprocess.STDOUT, start_new_session=True), level, run, time.time()))


def finish(entry, stopped=False):
    running.remove(entry)
    process, level, run, since = entry
    said = Path(f"{run}.out").read_text(errors="replace")
    found = re.search(r"^(PASS|FAIL) .*$", said, re.M)
    line = found[0] if found else "FAIL nothing said: " + said[-200:].replace("\n", " ")
    took = time.time() - since
    if stopped or "told to stop" in line:
        print(f"  {level} cut short at {took:.0f} s")
    else:
        deaths = re.search(r"deaths \{([^}]*)\}", line)
        row = [name, level, line[:4], f"{took:.0f}", (deaths[1].replace("'", "") if deaths else "") + ("" if line[:4] == "PASS" else " " + line[5:170]), run.name]
        with table.open("a") as f:
            f.write("\t".join(row) + "\n")
        rows.append(row)
        print("  " + " ".join(row[1:]))
        if line[:4] == "FAIL":
            keep = out / "keep" / f"{name[-4:]}-{level}-{run.name}"
            keep.mkdir(parents=True, exist_ok=True)
            for f in [run / "host.log", run / "client.log", run / "result.json"] + [run / s / f for s in ("host", "client") for f in ("crash.log", "engine.err")]:
                if f.exists():
                    shutil.copy(f, keep / (f.name if f.parent == run else f"{f.parent.name}-{f.name}"))
    shutil.rmtree(run, ignore_errors=True)
    Path(f"{run}.out").unlink(missing_ok=True)
    sys.stdout.flush()


while True:
    left = o.t - (time.time() - begun)
    for entry in list(running):
        if entry[0].poll() is not None:
            finish(entry)
    if left < 4:
        for entry in list(running):
            os.kill(entry[0].pid, signal.SIGTERM)
        for entry in list(running):
            try:
                entry[0].wait(6)
            except subprocess.TimeoutExpired:
                os.killpg(entry[0].pid, signal.SIGKILL)
            finish(entry, True)
        break
    if len(running) < o.p:
        open_ = [l for l in levels if runs(l) < o.n and usual(l) < left]
        if open_:
            start(min(open_, key=lambda l: (runs(l), -usual(l))))
            time.sleep(1)
            continue
        if not running:
            break
    time.sleep(0.5)
print(name, " ".join(f"{l}:{sum(r[0] == name and r[1] == l and r[2] == 'PASS' for r in rows)}/{sum(r[0] == name and r[1] == l for r in rows)}" for l in levels))
