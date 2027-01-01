#!/usr/bin/env python3
"""Draw the same Jedi Knight views with two builds and report what changed.

Each picture is a posed capture (docs/HIDDEN_RENDERED_CAPTURE.md) in a private copy
of the game folder, with SDL's offscreen backend and software rendering. A small
preloaded library makes the game's own clock repeat, so an unchanged renderer gives
the same bytes every time. Linux only. No game data is written outside --output.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
CLOCK = ROOT / "src/Tests/capture_clock.c"
PLAYER, OTHERS = "player", ("trooper", "rodian", "gran", "tusk", "rifle", "shield", "bacta", "energycell", "powercell")
SINGLE_PLAYER = 1
FILTERING = {"openjkdf2.json": "texturefiltering", "openjkdf2_cvars.json": "r_enableTextureFilter"}


class Gob:
    """Reads files out of a GOB archive."""

    def __init__(self, path):
        self.path, self.files = Path(path), {}
        with self.path.open("rb") as stream:
            magic, _, table = struct.unpack("<4sII", stream.read(12))
            if magic != b"GOB ":
                raise ValueError(f"{path} is not a GOB archive")
            stream.seek(table)
            for _ in range(struct.unpack("<I", stream.read(4))[0]):
                offset, size, name = struct.unpack("<II128s", stream.read(136))
                self.files[name.split(b"\0")[0].decode("latin-1").lower()] = (offset, size)

    def text(self, name):
        offset, size = self.files[name.lower()]
        with self.path.open("rb") as stream:
            stream.seek(offset)
            return stream.read(size).decode("latin-1")


def find_level(data_root, level):
    """The episode that holds a level, whether it is single player, and the level's text."""
    for path in sorted((data_root / "episode").iterdir()):
        if path.suffix.lower() != ".gob":
            continue
        gob = Gob(path)
        if f"jkl\\{level}.jkl" in gob.files:
            kind = re.search(r"(?im)^\s*type\s+(\d+)", gob.text("episode.jk")) if "episode.jk" in gob.files else None
            return path, not kind or int(kind.group(1)) == SINGLE_PLAYER, gob.text(f"jkl\\{level}.jkl")
    raise SystemExit(f"no episode in {data_root} has the level {level}")


def pick_views(text, count):
    """Camera places from the level itself: the first start, then things spread over the map."""
    section = re.search(r"(?im)^\s*section:\s*things", text)
    things = []
    for line in text[section.start():].splitlines() if section else ():
        words = line.split()
        if len(words) < 10 or not re.fullmatch(r"\d+:", words[0]):
            continue
        try:
            x, y, z, _, yaw, _ = map(float, words[3:9])
            things.append((words[1].lower(), x, y, z + .04, yaw, int(words[9])))
        except ValueError:
            continue
    starts = [thing for thing in things if PLAYER in thing[0]][:1]
    rest = [thing for thing in things if any(name in thing[0] for name in OTHERS)]
    views = (starts + rest[::max(1, len(rest) // max(1, count - len(starts)))])[:count]
    # turn away from the way each thing faces, which is often a wall
    return [(name, x, y, z, yaw + (70 + 50 * index if index else 0), sector)
            for index, (name, x, y, z, yaw, sector) in enumerate(views)]


class Session:
    """A private game folder for one build."""

    def __init__(self, folder, binary, data_root, episodes, clock, size):
        self.folder, self.binary, self.clock, self.size = folder, binary, clock, size
        resources = [path for path in (data_root / "resource").iterdir() if path.suffix.lower() in (".gob", ".cd")]
        for part, sources in (("resource", resources), ("episode", episodes)):
            (folder / part).mkdir(parents=True)
            for source in sources:
                name = "jk_.cd" if source.name.lower() == "jk_.cd" else source.name
                shutil.copyfile(source, folder / part / name)
        (folder / "run").mkdir(mode=0o700)
        (folder / ".openjkdf2-capture-session").touch()

    def capture(self, level, episode, single, view, output):
        name, x, y, z, yaw, sector = view
        request = self.folder / "request.txt"
        request.write_text(f"sed-engine-capture-v1\n{self.size[0]} {self.size[1]} {sector} 3 50000\n"
                           f"{x} {y} {z} 0 {yaw % 360} 0 100\n{output}\n", encoding="ascii")
        environment = dict(os.environ, OPENJKDF2_CAPTURE_REQUEST=str(request), OPENJKDF2_CAPTURE_BACKEND="sdl-offscreen",
                           SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy", LIBGL_ALWAYS_SOFTWARE="1",
                           GALLIUM_DRIVER="llvmpipe", LP_NUM_THREADS="1", MESA_SHADER_CACHE_DISABLE="true",
                           HOME=str(self.folder), XDG_RUNTIME_DIR=str(self.folder / "run"), LD_PRELOAD=str(self.clock))
        for display in ("DISPLAY", "WAYLAND_DISPLAY"):
            environment.pop(display, None)
        result = subprocess.run([str(self.binary), "-capture", "-autostart", "-sp" if single else "-mp", "-noHUD",
                                 "-episode", episode.stem, "-map", level + ".jkl"], cwd=self.folder, env=environment,
                                capture_output=True, text=True, errors="replace", timeout=120)
        if result.returncode or not output.exists():
            raise SystemExit(f"{self.binary} drew no picture of {level} ({name}), exit {result.returncode}:\n"
                             + (result.stdout + result.stderr)[-1200:])

    def use_filtering(self, *first):
        """The first run makes the profile. Later ones read the setting, which it keeps in two files."""
        self.capture(*first, self.folder / "first.ppm")
        saved = [(path, name) for name in FILTERING for path in self.folder.glob("player/*/" + name)]
        for path, name in saved:
            settings = json.loads(path.read_text(encoding="utf-8"))
            settings[FILTERING[name]] = True
            path.write_text(json.dumps(settings), encoding="utf-8")
        self.capture(*first, self.folder / "again.ppm")
        if len(saved) < 2 or not all(json.loads(path.read_text(encoding="utf-8")).get(FILTERING[name]) for path, name in saved):
            raise SystemExit("texture filtering did not stay on")


def difference(first, second):
    """Percent of pixels that differ and the largest step in one channel."""
    first, second = first.read_bytes(), second.read_bytes()
    if first == second:
        return 0.0, 0
    header = re.compile(rb"P6\s+(\d+)\s+(\d+)\s+255\s")
    one, two = header.match(first), header.match(second)
    if not one or not two or one.groups() != two.groups():
        raise SystemExit("the two builds wrote pictures of different sizes")
    a, b = first[one.end():], second[two.end():]
    steps = [abs(p - q) for p, q in zip(a, b)]
    changed = sum(1 for red, green, blue in zip(steps[::3], steps[1::3], steps[2::3]) if red or green or blue)
    return 100.0 * changed / (len(steps) // 3), max(steps)


def compare(options):
    data_root, output = Path(options.data_root).resolve(), Path(options.output).resolve()
    if Path(options.before).read_bytes() == Path(options.after).read_bytes():
        raise SystemExit("--before and --after are the same program")
    levels = [(level, *find_level(data_root, level.lower())) for level in options.level]
    output.mkdir(parents=True)
    clock = output / "clock.so"
    subprocess.run([options.cc, "-O2", "-Wall", "-Werror", "-shared", "-fPIC", str(CLOCK), "-o", str(clock)], check=True)
    episodes = {episode for _, episode, _, _ in levels}
    sessions = {name: Session(output / name, Path(binary).resolve(), data_root, episodes, clock, options.size)
                for name, binary in (("before", options.before), ("after", options.after))}
    rows = []
    for level, episode, single, text in levels:
        for index, view in enumerate(pick_views(text, options.views)):
            if options.filter and not rows:
                for session in sessions.values():
                    session.use_filtering(level, episode, single, view)
            best, taken = None, {"before": [], "after": []}
            # A multiplayer level starts behind a network thread, so a pulsing light can be caught
            # at another moment. Taking a view again tells that apart from a changed renderer.
            for attempt in range(options.tries):
                for name, session in sessions.items():
                    picture = output / f"{level}-{index}-{name}-{attempt}.ppm"
                    session.capture(level, episode, single, view, picture)
                    taken[name].append(picture)
                for first in taken["before"]:
                    for second in taken["after"]:
                        if best is None or best[0] > 0:
                            found = difference(first, second)
                            best = (*found, first, second) if best is None or found < best[:2] else best
                if best[0] == 0:
                    break
            rows.append({"level": level, "view": index, "at": view[0], "changed_percent": round(best[0], 3),
                         "largest_step": best[1], "before": best[2].name, "after": best[3].name, "tries": attempt + 1})
            print(f"{level} {index} ({view[0]}): " + ("same" if best[0] == 0 else
                  f"{best[0]:.2f}% of pixels differ, largest step {best[1]}: {best[2].name} {best[3].name}"), flush=True)
    changed = [row for row in rows if row["changed_percent"]]
    (output / "report.json").write_text(json.dumps({"filtering": options.filter, "views": rows}, indent=2) + "\n",
                                        encoding="utf-8")
    print(f"{len(rows)} views, {len(rows) - len(changed)} the same, {len(changed)} changed")
    return 1 if changed else 0


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--before", required=True, help="the engine built from the old source")
    parser.add_argument("--after", required=True, help="the engine built from the new source")
    parser.add_argument("--data-root", required=True, help="a game folder with resource/ and episode/; it is only read")
    parser.add_argument("--output", required=True, help="a new folder for the sessions, pictures and report.json")
    parser.add_argument("--level", action="append", required=True, help="a level name such as 01narshadda; repeatable")
    parser.add_argument("--views", type=int, default=5, help="camera places in each level (default 5)")
    parser.add_argument("--tries", type=int, default=4, help="how often to retake a view that differs (default 4)")
    parser.add_argument("--size", type=lambda text: tuple(map(int, text.split("x"))), default=(640, 480), help="WIDTHxHEIGHT")
    parser.add_argument("--filter", action="store_true", help="draw with texture filtering on")
    parser.add_argument("--cc", default="cc", help="C compiler for the clock library")
    return compare(parser.parse_args(arguments))


if __name__ == "__main__":
    sys.exit(main())
