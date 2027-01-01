#!/usr/bin/env python3
"""Play Co-op campaigns with two copies of the real game and compare their levels.

A host and a guest run without windows, over Valve GNS on this computer, with the retail
files of Jedi Knight or Mysteries of the Sith, which are only read. Each is told what to
do line by line (coop_world_e2e.c). What the guest has of the level must be what the host
has: every thing, wall and room, and all that moves or changes by itself.

  late      the host has been everywhere in a level when the guest comes, and things come and go meanwhile
  together  both are there from the start, and the guest goes everywhere
  saved     the host goes on from a saved game, single player's or Co-op's, and the guest comes
  gear      what the guest carries, whose difficulty counts, and the secrets found
  alone     the guest goes ahead alone, and the enemies there go for the guest as they do in single player
  bodies    enemies die in a blast that throws them about in the host's game alone, and lie at one place in both
  journey   both go on from level to level as the campaign does, and on Jedi Knight's other way, too
  cancel    cancel while the level is being sent and immediately rejoin on the same connection slot
  leaving   the guest or the host leaves: in a level, and just as it ends
  ending    the campaign's last level ends, and the same two play a new one

The build is a Ninja one, as for run_coop_e2e_test.py (--build-dir). --driver takes a
driver that was built before, such as by CI with --build-only.
"""

from __future__ import annotations

import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import select
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
import threading
import time

sys.dont_write_bytecode = True
from run_coop_e2e_test import DEFAULT_BUILD_DIR, DEFAULT_JK1_ROOT, DEFAULT_MOTS_ROOT, build_driver, clone_staged_dir, stage_game_assets


SOURCE = Path(__file__).with_name("coop_world_e2e.c")
# Screens that wait for a player's click, and the end of a level, go by the driver.
WRAPPED = ("jkGuiMain_Show", "jkGuiMultiTally_Show", "jkGuiMultiTally_ShowOf", "jkCredits_Show", "jkCredits_Tick", "jkCredits_Skip",
           "jkGuiDialog_ErrorDialog", "jkGuiRend_DisplayAndReturnClicked", "sithMessage_ProcessMessages", "jkCoop_OnEndLevel",
           "jkMain_EndLevel", "sithMulti_Update", "stdReleaseCheck_Start")
GAMES = {"jk": ("JK1", ("jk1.gob",)), "mots": ("JKM", ("jkm.goo", "jkm.gob"))}
GAMEPLAY, MENU, CREDITS = 5, 3, 13


def log(text: str) -> None:
    print(text, flush=True)


# ---- The game -------------------------------------------------------------------------------

class Game:
    """One copy of the game, in a folder of its own."""

    def __init__(self, driver: Path, folder: Path, libs: str, game: str, name: str):
        self.name, self.folder = name, folder
        env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", ALSOFT_DRIVERS="null")
        env["LD_LIBRARY_PATH"] = ":".join(filter(None, (libs, env.get("LD_LIBRARY_PATH"))))
        for key in ("DATA", "CONFIG", "CACHE", "STATE"):
            env[f"XDG_{key}_HOME"] = str(folder / "xdg" / key.lower())
            (folder / "xdg" / key.lower()).mkdir(parents=True, exist_ok=True)
        orders, self.orders = os.pipe()
        self.answers, answers = os.pipe()
        self.pending = b""
        self.log = open(folder / f"{name}.log", "ab")
        self.process = subprocess.Popen([str(driver), game, name, str(orders), str(answers)], cwd=folder, env=env,
                                        stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log, pass_fds=(orders, answers))
        os.close(orders)
        os.close(answers)
        first = self._answer(60)
        if first != ["ok"]:
            raise RuntimeError(f"{name} didn't start: {first}; {self.tail()}")

    def tail(self) -> str:
        said = (self.folder / f"{self.name}.log").read_text(errors="replace").replace("\r", "\n").split("\n")
        return " | ".join([line.strip() for line in said if line.strip(" >") and "seconds to parse" not in line][-8:])

    def _answer(self, seconds: float) -> list[str]:
        until = time.monotonic() + seconds
        while b"\n.\n" not in b"\n" + self.pending:
            left = until - time.monotonic()
            if left <= 0 or not select.select([self.answers], [], [], left)[0]:
                raise RuntimeError(f"{self.name} doesn't answer; {self.tail()}")
            got = os.read(self.answers, 1 << 16)
            if not got:
                raise RuntimeError(f"{self.name} is gone (exit {self.process.poll()}); {self.tail()}")
            self.pending += got
        whole = b"\n" + self.pending
        end = whole.index(b"\n.\n")
        self.pending = whole[end + 3:]
        return whole[1:end].decode("utf-8", "replace").split("\n") if end else []

    def ask(self, line: str, seconds: float = 60) -> list[str]:
        try:
            os.write(self.orders, line.encode() + b"\n")
        except OSError:
            raise RuntimeError(f"{self.name} is gone (exit {self.process.poll()}); {self.tail()}") from None
        return self._answer(seconds)

    def do(self, line: str, seconds: float = 60) -> None:
        answer = self.ask(line, seconds)
        if answer != ["ok"]:
            raise RuntimeError(f"{self.name}: {line}: {answer}")

    def state(self) -> dict:
        return json.loads(self.ask("state")[0])

    def until(self, what: str, ready, seconds: float = 40) -> dict:
        end = time.monotonic() + seconds
        while True:
            state = self.state()
            if ready(state):
                return state
            if time.monotonic() > end:
                raise RuntimeError(f"{self.name}: not {what} within {seconds:g} s: {brief(state)}")
            time.sleep(0.05)

    def close(self, at_once: bool = False) -> None:
        if self.process.poll() is None and not at_once:
            try:
                os.write(self.orders, b"quit\n")
                self.process.wait(10)
            except (OSError, subprocess.TimeoutExpired):
                pass
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()
        if self.answers is not None:
            self.log.close()
            os.close(self.orders)
            os.close(self.answers)
            self.answers = None


def brief(state: dict) -> str:
    return (f"{state['level'] or 'no level'}, screen {state['gui']}{' (menu)' if state['menu'] else ''}{'' if state['multi'] else ', not in a game'}, "
            f"players {'+'.join(p['name'] for p in state['players']) or '-'}, ready {state['ready']:b}/{state['conn']:b}{' ' + state['error'] if state['error'] else ''}")


def after_scene(*games: Game, seconds: float = 35) -> None:
    """A scene that a level begins with is each game's own, and starts when that game does.

    Going everywhere can start the one that a level ends with, which goes on for good while the level may not end."""
    until = time.monotonic() + seconds
    while time.monotonic() < until and any(game.state()["scene"] for game in games):
        time.sleep(0.5)


def in_level(state: dict) -> bool:
    return state["gui"] == GAMEPLAY and not state["menu"] and bool(state["level"]) and bool(state["players"])


# ---- What two games make of a level -----------------------------------------------------------

TYPES = {2: "actor", 3: "weapon", 4: "debris", 5: "item", 6: "explosion", 7: "cog", 8: "ghost", 9: "corpse", 10: "player", 11: "particle", 12: "polyline"}
OWN = {3, 4, 6, 11, 12}  # every game puts out its own shots, splinters and sparks


def things(game: Game) -> dict:
    out = {}
    for line in game.ask("things"):
        f = line.split("\t")
        if len(f) < 17 or int(f[1]) in OWN:
            continue
        kind, flags = int(f[1]), int(f[6])
        # A body that the host already counts as one can still be a dead enemy for a guest who has just come.
        if kind == 2 and flags & 0x200:
            kind = 9
        out[int(f[2])] = {"type": kind, "template": f[3], "at": tuple(map(float, f[4].split())), "health": 0 if kind == 9 else float(f[5]), "flags": flags & 0x80202,
                          "sector": int(f[7]), "light": float(f[8]), "stops": f[9], "way": tuple(map(float, f[10].split())) if f[10] != "-" else None,
                          "solid": f[11], "drawn": f[12], "model": f[13], "jk": f[14] if kind != 10 else "", "keys": f[15].strip(), "speed": abs(float(f[16])), "on": int(f[17])}
    return out


def turned(a: dict, b: dict) -> float:
    """How far apart two things point, in degrees. People, bodies and what lies there to be taken turn all the time."""
    if a["type"] in (2, 5, 9, 10) or not a["way"] or not b["way"]:
        return 0
    return max(2 * math.degrees(math.asin(min(1, math.dist(a["way"][k:k + 3], b["way"][k:k + 3]) / 2))) for k in (0, 3))


def unlike(a: dict, b: dict, near: float) -> dict:
    """What two copies of a thing differ in, and how."""
    out = {}
    for key in ("type", "template", "stops", "solid", "drawn", "model", "jk", "flags", "keys", "on"):
        if a[key] != b[key]:
            out[key] = f"{key} {a[key]} / {b[key]}"
    # The guest hears of each way a moment later.
    apart = math.dist(a["at"], b["at"])
    if apart > near * (1 + max(a["speed"], b["speed"])):
        out["at"] = f"{apart:.2f} apart" + (f" at a speed of {a['speed']} / {b['speed']}" if a["speed"] or b["speed"] else "")
    if turned(a, b) > 4:
        out["way"] = f"turned {turned(a, b):.0f} degrees"
    if abs(a["light"] - b["light"]) > 0.05:
        out["light"] = f"light {a['light']} / {b['light']}"
    # How well somebody is, only the player's own game knows, or the host's for an enemy.
    if (a["health"] > 0) != (b["health"] > 0):
        out["health"] = f"health {a['health']} / {b['health']}"
    return out


def moving(game: Game) -> Counter:
    """How many ways each wall, light, picture and sky moves or changes by itself."""
    return Counter(" ".join(line.split("\t")[:2]) for line in game.ask("anims") if line.count("\t") == 3)


def minds(game: Game) -> dict:
    """Of every enemy: whether it's awake, and which thing it goes for (-1 for none)."""
    return {int(f[0]): (f[1] == "1", int(f[2])) for f in (line.split("\t") for line in game.ask("minds"))}


def local_monitor(a: str, b: str) -> bool:
    """Both games must identify the same local switch. Only its on/off picture may differ."""
    x, y = a.split("\t"), b.split("\t")
    return (len(x) == len(y) == 9 and x[8] == y[8] == "viewswitch" and {x[4], y[4]} == {"0", "1"}
            and x[:4] == y[:4] and x[5:] == y[5:])


def compare(host: Game, guest: Game, looks: int = 7, gap: float = 1.1) -> tuple[str, list[str]]:
    """Look at both several times. What moves is somewhere else each time, and only what stays apart counts."""
    seen = []
    with ThreadPoolExecutor(2) as pool:
        for n in range(looks):
            if n:
                time.sleep(gap)
            seen.append([list(pool.map(f, (host, guest))) for f in (things, lambda g: g.ask("walls"), lambda g: g.ask("rooms"), moving)])
        # A new drop can be created between the two reads in the last
        # sample. Earlier frames with neither copy cannot prove a mismatch.
        last = seen[-1][0]
        fresh = last[0].keys() ^ last[1].keys()
        for look in seen[:-1]:
            for side in look[0]:
                fresh.difference_update(side)
        if fresh:
            time.sleep(gap)
            check = list(pool.map(things, (host, guest)))

    out = []
    awake = {guid for guid, (is_awake, _) in minds(host).items() if is_awake}
    for guid in sorted(set(last[0]) | set(last[1])):
        pairs = [(look[0][0].get(guid), look[0][1].get(guid)) for look in seen]
        if guid in fresh:
            follow = check[0].get(guid), check[1].get(guid)
            if follow == (None, None):
                continue
            pairs.append(follow)
        pairs = [(a, b) for a, b in pairs if a or b]
        if all((a is None) != (b is None) for a, b in pairs):
            whose = "host" if pairs[-1][0] else "guest"
            t = pairs[-1][0] or pairs[-1][1]
            if t["type"] == 9:  # bodies vanish by each game's own time, and stay while they're looked at
                continue
            out.append(f"only the {whose} has {TYPES.get(t['type'], t['type'])} {t['template']}#{guid} at {t['at']}")
            continue
        # Whoever walks or runs is a step behind in the guest's game. An enemy that nobody has seen yet can have been
        # pushed aside in one of the two, and is told of again once somebody sees it.
        ours = [a for a, _ in pairs if a and a["type"] == 2]
        near = 0.6 if ours and (guid not in awake or any(math.dist(a["at"], b["at"]) > 0.02 for a, b in zip(ours, ours[1:]))) else 0.15
        differ = [unlike(a, b, near) if a and b else {"there": "there / gone"} for a, b in pairs]
        lights = [{p[k]["light"] for p in pairs if p[k]} for k in (0, 1)]
        for d in differ:
            if all(len(v) > 1 for v in lights):  # it flickers in both
                d.pop("light", None)
            if guid >> 16:  # made at a fan that each game spins by itself, such as the one that stands still there now
                d.pop("way", None)
        if all(differ):
            t = last[0].get(guid) or last[1][guid]
            out.append(f"{TYPES.get(t['type'], t['type'])} {t['template']}#{guid}: {', '.join(differ[-1].values())}")

    counts = [len([g for g in last[0] if g in last[1]])]
    for kind, name in ((1, "wall"), (2, "room")):
        counts.append(len(seen[0][kind][0]))
        for i in range(counts[-1]):
            values = [[look[kind][k][i] for look in seen] for k in (0, 1)]
            if all(a == b or (kind == 1 and local_monitor(a, b)) for a, b in zip(*values)):
                continue
            h, g = set(values[0]), set(values[1])
            if looks < 6 and (all(f"{name} {i}" in moves for moves in seen[-1][3]) or len(h) > 1 and len(g) > 1):
                # A few looks don't show every picture of a row (a wall's fifth field), or how bright a room gets (its second).
                field = 4 if kind == 1 else 1
                h, g = ({tuple(v.split("\t")[:field] + v.split("\t")[field + 1:]) for v in values[k]} for k in (0, 1))
            # Pictures and lights that change by themselves are the same if they look alike at some time, and do so in
            # both. Some do it seldom, so that takes a longer look, and one that only changed in one of the two once or
            # twice says nothing.
            times = [sum(a != b for a, b in zip(v, v[1:])) for v in values]
            if h & g and (looks < 6 or min(times) > 0 or max(times) < 3):
                continue
            out.append(f"{name} {i}: {values[0][-1]!r} / {values[1][-1]!r}" + (f" ({len(h)} and {len(g)} looks)" if len(h) + len(g) > 2 else ""))

    # What moves by itself. A light that fades is done a moment later in one of the two.
    for key in sorted(set(seen[-1][3][0]) | set(seen[-1][3][1])):
        kind, _, about = key.partition(" ")
        if kind == "thing" and not (int(about) in last[0] and int(about) in last[1]):
            continue  # every game's own sparks and explosions
        pairs = [(look[3][0][key], look[3][1][key]) for look in seen]
        if all(a != b for a, b in pairs):
            out.append(f"moving by itself: {key}: {pairs[-1][0]} / {pairs[-1][1]}")
    return f"{counts[0]} things, {counts[1]} walls, {counts[2]} rooms, {sum(seen[-1][3][0].values())} that move by themselves", out


# ---- The tests --------------------------------------------------------------------------------

class Party:
    """A place to play in: the two games' folders, and a port."""

    def __init__(self, options, stage: Path, folder: Path, game: str, port: int):
        self.options, self.stage, self.folder, self.game, self.port = options, stage, folder, game, port
        self.episode = GAMES[game][0]
        self.games: list[Game] = []

    def start(self, name: str) -> Game:
        folder = self.folder / name
        if not folder.exists():
            clone_staged_dir(self.stage, folder)
        game = Game(self.options.driver, folder, self.options.libs, self.game, name)
        self.games.append(game)
        return game

    def host(self, level: str, difficulty: int = 1, save: str | None = None, game: Game | None = None) -> Game:
        host = game or self.start("Host")
        host.do(f"resume {self.port} {self.episode} {level} {difficulty} {save}" if save else f"host {self.port} {self.episode} {level} {difficulty}")
        host.until("in the level", lambda s: in_level(s) and s["level"].lower() == level.lower() and s["server"])
        host.do("invulnerable 1")
        return host

    def join(self, host: Game, game: Game | None = None) -> Game:
        guest = game or self.start("Guest")
        guest.do(f"join {self.port}", 90)
        self.together(host, guest)
        return guest

    def together(self, host: Game, guest: Game, seconds: float = 40) -> None:
        guest.until("in the level", in_level, seconds)
        host.until("joined", lambda s: len(s["players"]) == 2 and not s["joining"], seconds)
        guest.until("with the host", lambda s: len(s["players"]) == 2, seconds)
        guest.do("invulnerable 1")

    def close(self) -> None:
        for game in reversed(self.games):
            game.close()


def everywhere(game: Game, host: Game) -> None:
    host.do("noend 1")
    host.do("keys")
    for what in ("everywhere", "everything"):
        game.do(what)
        time.sleep(0.3)


def cancel(party: Party, levels: list[str]) -> tuple[str, list[str]]:
    # Both maps give the rejoin a substantial world to check after cancelling.
    level = "02narshadda.jkl" if party.game == "jk" else "s1l1_rebelbase.jkl"
    host = party.host(level)
    time.sleep(1)
    after_scene(host)
    everywhere(host, host)
    time.sleep(party.options.wait)
    guest = party.start("Guest")
    host.do("holdjoin 1")
    guest.do("cancel 1200")
    with ThreadPoolExecutor(1) as pool:
        first = pool.submit(guest.do, f"join {party.port}", 90)
        host.until("still sending the first level", lambda s: s["joining"], 8)
        first.result()
    guest.until("back in the menu after Cancel", lambda s: s["menu"], 20)
    # The disconnect must clear the pending slot without completing a sync.
    host.until("pending join cleared", lambda s: not s["joining"] and len(s["players"]) == 1, 10)
    host.do("holdjoin 0")
    # Reuse the same process and connection slot immediately.
    party.join(host, guest)
    time.sleep(2.5)
    after_scene(host, guest)
    what, out = compare(host, guest)
    return f"{level}, cancelled during sync and rejoined, {what}", out


def late(party: Party, level: str) -> tuple[str, list[str]]:
    host = party.host(level)
    time.sleep(1)
    after_scene(host)
    everywhere(host, host)
    time.sleep(party.options.wait)
    marks = host.state()["marks"]
    host.do("churn 1")
    start = time.monotonic()
    guest = party.join(host)
    took = time.monotonic() - start
    time.sleep(0.5)
    host.do("churn 0")
    time.sleep(2.5)
    after_scene(host, guest)
    what, out = compare(host, guest)
    return f"{what}; {marks[0]} walls and {marks[1]} rooms marked, joined in {took:.1f} s", out


def together(party: Party, level: str) -> tuple[str, list[str]]:
    host = party.host(level)
    guest = party.join(host)
    time.sleep(1)
    after_scene(host, guest)
    everywhere(guest, host)
    time.sleep(party.options.wait + 3)
    after_scene(host, guest)
    return compare(host, guest)


def saved(party: Party, level: str) -> tuple[str, list[str]]:
    def starts(world):
        return {guid: t["template"] for guid, t in world.items() if t["type"] == 10}

    out, said = [], []
    fresh, restored = {}, {}
    for coop in (0, 1):
        host = party.start("Host")
        if coop:
            party.host(level, game=host)
        else:
            host.do(f"single {party.episode} {level} 1")
            host.until("in the level", in_level)
            host.do("invulnerable 1")
        time.sleep(1)
        after_scene(host)
        host.do("noend 1")
        for what in ("everywhere", "everything"):
            host.do(what)
            time.sleep(0.3)
        time.sleep(party.options.wait)
        before = things(host), host.ask("walls"), host.ask("rooms")
        if coop:
            fresh = starts(before[0])
        host.do("save world.jks")
        host.do("menu")
        host.until("in the menu", lambda s: s["menu"])
        party.host(level, save="world.jks", game=host)
        after = things(host), host.ask("walls"), host.ask("rooms")
        lost = [f"{name} {i}: {a!r} / {b!r}" for name, k in (("wall", 1), ("room", 2)) for i, (a, b) in enumerate(zip(before[k], after[k])) if a != b]
        guest = party.join(host)
        time.sleep(3)
        after_scene(host, guest)
        what, differ = compare(host, guest)
        whose = "Co-op's" if coop else "single player's"
        restored[whose] = starts(after[0])
        said.append(f"{whose} save: {what}, {len(restored[whose])} player starts, {len(lost)} walls and rooms unlike before it")
        out += [f"{whose} save: {line}" for line in differ]
        guest.close()
        host.close()
        party.games.clear()
    # Both peers can agree after the host has deleted every extra player
    # start. Compare both restores with the fresh co-op world as well.
    for whose, places in restored.items():
        if places != fresh:
            changed = sorted(g for g in places.keys() | fresh.keys() if places.get(g) != fresh.get(g))
            out.append(f"{whose} save: player starts differ from fresh co-op at {changed}")
    return "; ".join(said), out


def onward(party: Party, host: Game, guest: Game) -> tuple[str, float]:
    """The level ends, and both go on to the next. After the last there is none."""
    was = host.state()["level"]
    host.do("noend 0")
    start = time.monotonic()
    host.do("endlevel 1")
    state = host.until("in the next level", lambda s: in_level(s) and s["level"] != was or s["gui"] == CREDITS, 60)
    if state["gui"] == CREDITS:
        guest.until("at the end, too", lambda s: s["gui"] == CREDITS)
        return "", time.monotonic() - start
    party.together(host, guest)
    if guest.state()["level"] != state["level"]:
        raise RuntimeError(f"in two levels: {state['level']} and {guest.state()['level']}")
    host.do("invulnerable 1")
    return state["level"].lower(), time.monotonic() - start


def journey(party: Party, levels: list[str]) -> tuple[str, list[str]]:
    """From level to level as the campaign goes, and then the same from the first one that isn't on that way."""
    out, said, left = [], [], list(levels)
    while left:
        level = left[0]
        host = party.host(level)
        guest = party.join(host)
        while level in levels:
            if level in left:
                left.remove(level)
            time.sleep(2)
            after_scene(host, guest)
            what, differ = compare(host, guest, 4, 0.8)
            out += [f"{level}: {line}" for line in differ]
            if not left:
                break
            level, took = onward(party, host, guest)
            said.append(f"{level or 'the end'} in {took:.1f} s")
        party.close()
        party.games.clear()
    return ", ".join(said), out


def leaving(party: Party, level: str) -> tuple[str, list[str]]:
    out, said = [], []

    def note(what: str, took: float, most: float) -> None:
        said.append(f"{what} {took:.1f} s")
        if took > most:
            out.append(f"{what} took {took:.1f} s, not {most:g}")

    host = party.host(level)
    for how in ("by the menu", "for good"):
        # In a level: the host hears of it, and plays on.
        guest = party.join(host)
        time.sleep(1)
        start = time.monotonic()
        if how == "by the menu":
            guest.do("menu")
            state = guest.until("in the menu", lambda s: s["menu"])
            if state["multi"] or state["coop"]:
                out.append(f"still in the game from the menu: {brief(state)}")
            guest.close()
        else:
            guest.close(at_once=True)
        host.until("alone", lambda s: len(s["players"]) == 1)
        note(f"a guest who leaves {how} is gone after", time.monotonic() - start, 15)
        # Just as it ends: the host goes on without them.
        guest = party.join(host)
        time.sleep(1)
        host.do("noend 0")
        start = time.monotonic()
        was = host.state()["level"]
        host.do("endlevel 1")
        if how == "by the menu":
            guest.do("menu")
        else:
            guest.close(at_once=True)
        state = host.until("in the next level", lambda s: in_level(s) and s["level"] != was, 60)
        note(f"and as {was} ends the host is in {state['level']} after", time.monotonic() - start, 12)
        if how == "by the menu":
            guest.until("in the menu", lambda s: s["menu"])
            guest.close()
        if len(host.state()["players"]) != 1:
            host.until("alone", lambda s: len(s["players"]) == 1)
        host.do("invulnerable 1")
    # And the host.
    guest = party.join(host)
    time.sleep(1)
    start = time.monotonic()
    host.do("menu")
    host.until("in the menu", lambda s: s["menu"])
    state = guest.until("back in the menu", lambda s: s["menu"] and not s["multi"], 30)
    note("a guest whose host leaves is in the menu after", time.monotonic() - start, 15)
    if state["coop"]:
        out.append("the guest's game still thinks it's Co-op")
    return "; ".join(said), out


def ending(party: Party, levels: list[str]) -> tuple[str, list[str]]:
    out = []
    host = party.host(levels[-1])
    guest = party.join(host)
    time.sleep(1)
    host.do("noend 0")
    start = time.monotonic()
    host.do("endlevel 1")
    # The credits, and the game is closed during them.
    for game in (guest, host):
        game.until("out of the game", lambda s: not s["multi"], 60)
        state = game.state()
        if state["gui"] != CREDITS or state["coop"]:
            out.append(f"{game.name}: {brief(state)}")
    took = time.monotonic() - start
    for game in (guest, host):
        game.do("menu")
        game.until("in the menu", lambda s: s["menu"])
    party.host(levels[0], game=host)
    party.join(host, guest)
    time.sleep(2)
    after_scene(host, guest)
    what, differ = compare(host, guest, 4, 0.8)
    return f"closed {took:.1f} s after {levels[-1]}, and a new campaign has {what}", out + differ


def gear(party: Party, level: str) -> tuple[str, list[str]]:
    def bins(game: Game) -> dict:
        return dict(x.split(":") for x in game.ask("gear")[0].split())

    def secrets(game: Game) -> str:
        return " of ".join(bins(game).get(k, "0").rstrip("+") for k in ("70", "71"))

    out = []
    host = party.host(level, difficulty=2)
    time.sleep(1)
    ours = bins(host)
    # The level's script counts its secrets. The host finds the first two before the guest comes, then each one more.
    found = [n for n in range(2) if float(ours.get("71", "0").rstrip("+")) >= 4 and host.ask(f"secret {n}") == ["ok"]]
    guest = party.start("Guest")
    guest.do("difficulty 0")
    party.join(host, guest)
    # A guest can watch the party for up to ten seconds while the host is
    # fighting. The starting weapon is pending until the guest actually enters.
    guest.until("in play after watching a teammate", lambda state: not state["waiting"], seconds=13)
    time.sleep(1.5)
    theirs, now = bins(guest), bins(host)
    for key in sorted(set(ours) | set(theirs), key=lambda k: (len(k), k)):
        if ours.get(key) != theirs.get(key) and now.get(key) != theirs.get(key):
            out.append(f"bin {key}: {ours.get(key)} / {theirs.get(key)}")
    if found:
        early = secrets(host), secrets(guest)
        host.do("secret 2")
        guest.do("secret 3")
        guest.do("secret 0")
        time.sleep(1)
        both = secrets(host), secrets(guest)
        if early[0] != early[1] or both[0] != both[1] or not early[0].startswith("2 ") or not both[0].startswith("4 "):
            out.append(f"secrets {early[0]} / {early[1]}, then {both[0]} / {both[1]}")
    states = [g.state() for g in (host, guest)]
    if [s["diff"] for s in states] != [2, 2]:
        out.append(f"difficulty {states[0]['diff']} / {states[1]['diff']}")
    guest.do("menu")
    state = guest.until("in the menu", lambda s: s["menu"])
    if state["diff"] != 0:
        out.append(f"the guest's own difficulty is {state['diff']} afterwards, not 0")
    return f"{len(theirs)} kinds of gear" + (f", {secrets(host)} secrets" if found else ""), out


def alone(party: Party, level: str) -> tuple[str, list[str]]:
    """Beside up to eight enemies whom nobody has seen yet, one after the other: who goes for a player? That is the one
    beside them, except where a boss has the whole party in one room."""
    def meet(game: Game, host: Game, only=None) -> tuple[set, set]:
        players = {p["idx"] for p in game.state()["players"]}
        there = {int(f[2]): (int(f[0]), f[3]) for f in (line.split("\t") for line in game.ask("things")) if f[1] == "2" and float(f[5]) > 0}
        asleep = sorted(guid for guid, (awake, _) in minds(host).items() if not awake and guid in there and (only is None or guid in only))
        met, fought = set(), set()
        for guid in asleep[::max(1, len(asleep) // 8)] if only is None else asleep:
            if game.ask(f"goto {there[guid][0]} 1.2") != ["ok"]:
                continue
            time.sleep(0.4)  # until the host has the guest there, too
            game.do(f"see {there[guid][0]}")
            met.add(guid)
            until = time.monotonic() + 3
            while time.monotonic() < until and guid not in fought:
                time.sleep(0.2)
                if minds(host).get(guid, (0, -1))[1] in players:
                    fought.add(guid)
            if len(met) >= 8 and only is None:
                break
        return met, fought

    single = party.start("Host")
    single.do(f"single {party.episode} {level} 1")
    single.until("in the level", in_level)
    single.do("invulnerable 1")
    single.do("noend 1")
    time.sleep(1)
    after_scene(single)
    met, fought = meet(single, single)
    single.do("menu")
    single.until("in the menu", lambda s: s["menu"])
    host = party.host(level, game=single)
    host.do("noend 1")
    guest = party.join(host)
    time.sleep(1)
    after_scene(host, guest)
    met_too, fought_too = meet(guest, host, met)
    out = [f"{len(fought_too)} of {len(met_too)} go for the guest, {len(fought)} of {len(met)} for a single player"] if len(fought_too) < len(fought) * 0.7 else []
    return f"{len(met)} enemies met, {len(fought)} go for a single player and {len(fought_too)} once the guest comes", out


def bodies(party: Party, level: str) -> tuple[str, list[str]]:
    """Up to eight enemies die in a blast that throws them about in the host's game alone. Where do they lie?"""
    host = party.host(level)
    host.do("noend 1")
    guest = party.join(host)
    time.sleep(1)
    after_scene(host, guest)
    alive = [f for f in (line.split("\t") for line in host.ask("things")) if f[1] == "2" and float(f[5]) > 0]
    thrown = {}
    for n, f in enumerate(alive[::max(1, len(alive) // 8)][:8]):
        if host.ask(f"throw {f[0]} {1.5 * math.cos(2.4 * n):.2f} {1.5 * math.sin(2.4 * n):.2f} 2") == ["ok"]:
            thrown[int(f[2])] = tuple(map(float, f[4].split()))
    time.sleep(6)
    ours, theirs = things(host), things(guest)
    what, out = compare(host, guest, 4, 0.8)
    lie = {guid: math.dist(ours[guid]["at"], theirs[guid]["at"]) for guid in thrown if guid in ours and guid in theirs}
    flew = [math.dist(thrown[guid], ours[guid]["at"]) for guid in lie]
    out += [f"body {ours[guid]['template']}#{guid} lies {far:.2f} apart" for guid, far in lie.items() if far > 0.02]
    if thrown and max(flew, default=0) < 0.2:  # a boss doesn't die of it, though
        out.append(f"nobody was thrown far: {flew}")
    return f"{len(lie)} of {len(thrown)} bodies there, thrown up to {max(flew, default=0):.1f} and at most {max(lie.values(), default=0):.2f} apart; {what}", out


LEVEL_TESTS = {"late": late, "together": together, "saved": saved, "gear": gear, "alone": alone, "bodies": bodies}
PARTY_TESTS = {"cancel": cancel, "journey": journey, "leaving": lambda party, levels: leaving(party, levels[0]), "ending": ending}


def campaign_levels(stage: Path, game: str) -> list[str]:
    """The campaign's levels in its episode's order, each once."""
    names = GAMES[game][1]
    path = next((p for name in names for p in (stage / "episode").iterdir() if p.name.lower() == name), None)
    if not path:
        raise RuntimeError(f"no {' or '.join(names)} in episode/")
    data = path.read_bytes()
    if data[:4] != b"GOB ":
        raise RuntimeError(f"{path.name} is no GOB")
    at = struct.unpack_from("<I", data, 8)[0]
    levels = []
    for i in range(struct.unpack_from("<I", data, at)[0]):
        offset, size = struct.unpack_from("<II", data, at + 4 + 136 * i)
        if data[at + 12 + 136 * i:at + 140 + 136 * i].split(b"\0")[0].lower() != b"episode.jk":
            continue
        for line in data[offset:offset + size].decode("latin-1").splitlines():
            f = line.split("#")[0].split()
            if len(f) > 4 and f[0].rstrip(":").isdigit() and f[3].lower() == "level" and f[4].lower() not in levels:
                levels.append(f[4].lower())
    if not levels:
        raise RuntimeError(f"no episode.jk in {path.name}")
    return levels


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD_DIR)
    parser.add_argument("--driver", type=Path, help="a driver that was built before")
    parser.add_argument("--build-only", type=Path, metavar="FOLDER", help="build the driver into a folder, with the library it needs, and stop")
    parser.add_argument("--jk1-root", type=Path, default=DEFAULT_JK1_ROOT)
    parser.add_argument("--mots-root", type=Path, default=DEFAULT_MOTS_ROOT)
    parser.add_argument("--game", choices=[*GAMES, "both"], default="both")
    parser.add_argument("--tests", default=",".join([*LEVEL_TESTS, *PARTY_TESTS]), help="which, with commas between")
    parser.add_argument("--levels", default="", help="which of the campaign's levels, by their place in it, as 1-3,8 (all of them without this)")
    parser.add_argument("--wait", type=float, default=9, help="seconds that the scripts get after somebody has been everywhere")
    parser.add_argument("--jobs", type=int, default=1, help="how many pairs of games at once")
    parser.add_argument("--port", type=int, default=27200)
    parser.add_argument("--work-dir", type=Path, help="where to put the copies of the game's files, which are deleted afterwards")
    parser.add_argument("--stage", type=Path, help="keep one copy of them here instead, for the next run")
    options = parser.parse_args()

    tests = options.tests.split(",")
    if unknown := [t for t in tests if t not in LEVEL_TESTS and t not in PARTY_TESTS]:
        parser.error(f"no test {', '.join(unknown)}")
    link = tuple(f"-Wl,--wrap={name}" for name in WRAPPED)
    if options.build_only:
        options.build_only.mkdir(parents=True, exist_ok=True)
        driver = build_driver(options.build_dir, options.build_only, SOURCE.stem, SOURCE.read_text(encoding="utf-8"), link)
        for library in (options.build_dir / "GameNetworkingSockets" / "lib").glob("*.so*"):
            shutil.copy2(library, options.build_only)
        log(f"built {driver}")
        return 0

    failed = 0
    with tempfile.TemporaryDirectory(prefix="openjkdf2-coop-world-", dir=options.work_dir) as tmp:
        work = Path(tmp)
        if options.driver:
            options.driver = options.driver.resolve()
            options.libs = str(options.driver.parent)
        else:
            log("Building the driver...")
            options.driver = build_driver(options.build_dir, work, SOURCE.stem, SOURCE.read_text(encoding="utf-8"), link)
            options.libs = f"{options.build_dir.resolve()}:{options.build_dir.resolve() / 'GameNetworkingSockets' / 'lib'}"

        runs = []
        for game in GAMES if options.game == "both" else (options.game,):
            stage = (options.stage or work) / f"stage_{game}"
            if not stage.exists():
                stage_game_assets(options.jk1_root if game == "jk" else options.mots_root, stage, is_mots=game == "mots")
            levels = campaign_levels(stage, game)
            wanted = []
            for part in filter(None, options.levels.split(",")):
                a, _, b = part.partition("-")
                wanted += levels[int(a) - 1:int(b or a)]
            wanted = wanted or levels
            for test in tests:
                for level in wanted if test in LEVEL_TESTS else (None,):
                    runs.append((game, stage, test, level, levels if test == "ending" else wanted))

        speak = threading.Lock()

        def run(job) -> bool:
            number, (game, stage, test, level, levels) = job
            party = Party(options, stage, work / f"run{number}", game, options.port + number)
            start = time.monotonic()
            name = f"{game} {test}" + (f" {level}" if level else "")
            try:
                said, out = LEVEL_TESTS[test](party, level) if level else PARTY_TESTS[test](party, levels)
            except (RuntimeError, OSError, ValueError, KeyError, IndexError) as error:
                said, out = "didn't finish", [f"{type(error).__name__}: {error}"]
            finally:
                party.close()
                shutil.rmtree(party.folder, ignore_errors=True)
            with speak:
                log(f"{'FAIL' if out else 'PASS'} {name} ({time.monotonic() - start:.0f} s): {said}")
                for line in out[:40]:
                    log(f"     {line}")
                if len(out) > 40:
                    log(f"     and {len(out) - 40} more")
            return not out

        with ThreadPoolExecutor(options.jobs) as pool:
            failed = sum(not ok for ok in pool.map(run, enumerate(runs)))
    log(f"{'FAIL' if failed else 'PASS'}: {len(runs) - failed} of {len(runs)}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
