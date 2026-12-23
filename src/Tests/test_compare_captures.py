#!/usr/bin/env python3
"""Tests for scripts/compare_captures.py with a made-up level and stand-in engines."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("compare_captures", ROOT / "scripts/compare_captures.py")
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

LEVEL = """SECTION: JK
Version 1
Section: THINGS
World things 5
0: crate crate 9 9 9 0 0 0 7
1: walkplayer walkplayer 1.5 -2 0.25 0 90 0 3
2: stormtrooper stormtrooper 4 5 6 0 10 0 12
3: walkplayer walkplayer 8 8 8 0 0 0 4
4: powercell powercell 7 7 7 0 200 0 13
end
"""

# Draws a picture from the request, the level's name and its own profile.
ENGINE = """#!{python}
import json, os, pathlib, sys, time
size, place, output = open(os.environ["OPENJKDF2_CAPTURE_REQUEST"]).read().split("\\n")[1:4]
width, height, sector = map(int, size.split()[:3])
profile, cvars = (pathlib.Path("player/ServerDed", name) for name in ("openjkdf2.json", "openjkdf2_cvars.json"))
if not profile.exists():
    profile.parent.mkdir(parents=True)
    profile.write_text('{{"texturefiltering": false, "kept": 1}}')
    cvars.write_text('{{"r_enableTextureFilter": false}}')
settings = json.loads(profile.read_text())
# the second file wins, as in the game
filtering = settings["texturefiltering"] = json.loads(cvars.read_text())["r_enableTextureFilter"]
profile.write_text(json.dumps(settings))
tick = pathlib.Path("tick")
run = int(tick.read_text()) if tick.exists() else 0
tick.write_text(str(run + 1))
pixels = bytearray([sector, 200 if filtering else 100, len(sys.argv)]) * (width * height)
{extra}
with open(output, "xb") as stream:
    stream.write(b"P6\\n%d %d\\n255\\n" % (width, height) + pixels)
"""


def gob(path, files):
    table, body = [], b""
    for name, text in files.items():
        data = text.encode("latin-1")
        table.append(struct.pack("<II128s", 12 + len(body), len(data), name.encode("latin-1")))
        body += data
    path.write_bytes(struct.pack("<4sII", b"GOB ", 0x14, 12 + len(body)) + body
                     + struct.pack("<I", len(table)) + b"".join(table))


class CompareCaptures(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.data = self.folder / "game"
        for part in ("resource", "episode"):
            (self.data / part).mkdir(parents=True)
        (self.data / "resource/JK_.CD").write_bytes(b"1234")
        gob(self.data / "episode/ONE.GOB", {"episode.jk": "TITLE\nTYPE\t1\t# single\n", "jkl\\One.jkl": LEVEL})
        gob(self.data / "episode/MANY.gob", {"episode.jk": "TITLE\nTYPE 2\n", "jkl\\many.jkl": LEVEL})

    def engine(self, name, extra=""):
        path = self.folder / name
        path.write_text(ENGINE.format(python=sys.executable, extra=extra), encoding="utf-8")
        path.chmod(0o755)
        return str(path)

    def run_tool(self, before, after, *extra):
        output = self.folder / f"out{len(list(self.folder.glob('out*')))}"
        with contextlib.redirect_stdout(io.StringIO()):
            code = tool.main(["--before", before, "--after", after, "--data-root", str(self.data), "--output", str(output),
                              "--size", "64x64", *extra])
        return code, json.loads((output / "report.json").read_text())["views"], output

    def test_level_and_views(self):
        self.assertEqual(tool.find_level(self.data, "one")[:2], (self.data / "episode/ONE.GOB", True))
        episode, single, text = tool.find_level(self.data, "many")
        self.assertEqual((episode.stem, single), ("MANY", False))
        views = tool.pick_views(text, 5)
        self.assertEqual([view[0] for view in views], ["walkplayer", "stormtrooper", "powercell"])
        self.assertEqual(views[0][1:], (1.5, -2.0, 0.25 + .04, 90.0, 3))
        self.assertEqual([view[5] for view in views], [3, 12, 13])
        with self.assertRaises(SystemExit):
            tool.find_level(self.data, "none")

    def test_one_program_twice_is_refused(self):
        with self.assertRaises(SystemExit):
            self.run_tool(self.engine("plain"), self.engine("copy"), "--level", "one")

    def test_same_and_changed(self):
        stamps = {path: path.stat().st_mtime_ns for path in self.data.rglob("*")}
        plain = self.engine("plain")
        code, views, _ = self.run_tool(plain, self.engine("other", "# built again"), "--level", "one", "--level", "many")
        self.assertEqual((code, len(views), {view["changed_percent"] for view in views}), (0, 6, {0.0}))
        # one pixel of 4096, in the trooper's view only
        code, views, output = self.run_tool(plain, self.engine("other", "if sector == 12: pixels[4] += 9"),
                                            "--level", "one", "--tries", "2")
        self.assertEqual((code, [view["changed_percent"] for view in views]), (1, [0.0, round(100 / 4096, 3), 0.0]))
        self.assertEqual([path.name for path in (output / "before/episode").iterdir()], ["ONE.GOB"])
        self.assertEqual((views[1]["largest_step"], views[1]["tries"]), (9, 2))
        self.assertTrue((output / views[1]["after"]).exists())
        self.assertEqual(stamps, {path: path.stat().st_mtime_ns for path in self.data.rglob("*")})

    def test_flicker_is_not_a_change(self):
        flicker = "pixels[0] = 50 + run % 2"
        after = self.engine("late", "run += 1\n" + flicker)
        code, views, _ = self.run_tool(self.engine("early", flicker), after, "--level", "many", "--views", "1")
        self.assertEqual((code, views[0]["tries"]), (0, 2))

    def test_filtering(self):
        plain = self.engine("plain")
        code, _, output = self.run_tool(plain, self.engine("other", "# built again"), "--level", "one", "--views", "1", "--filter")
        self.assertEqual(code, 0)
        self.assertEqual((output / "one-0-before-0.ppm").read_bytes()[-2], 200)
        self.assertEqual(json.loads((output / "after/player/ServerDed/openjkdf2.json").read_text()),
                         {"texturefiltering": True, "kept": 1})

    def test_failed_capture_is_an_error(self):
        with self.assertRaises(SystemExit):
            self.run_tool(self.engine("plain"), self.engine("broken", "sys.exit(6)"), "--level", "one")

    def test_clock_repeats(self):
        source, program, clock = self.folder / "ask.c", self.folder / "ask", self.folder / "clock.so"
        source.write_text("#include <stdio.h>\n#include <time.h>\nint main(void) { struct timespec t; for (int i = 0; i < 3; i++) {"
                          " clock_gettime(CLOCK_MONOTONIC, &t); printf(\"%ld.%09ld \", (long)t.tv_sec, t.tv_nsec); }"
                          " printf(\"%ld\\n\", (long)time(NULL)); return 0; }\n", encoding="utf-8")
        subprocess.run(["cc", str(source), "-o", str(program)], check=True)
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC", str(tool.CLOCK), "-o", str(clock)], check=True)
        ask = lambda **extra: subprocess.run([str(program)], env=dict(os.environ, **extra), capture_output=True,
                                             text=True, check=True).stdout
        self.assertEqual(ask(LD_PRELOAD=str(clock)), "1000.002000000 1000.004000000 1000.006000000 1760000000\n")
        self.assertNotEqual(ask(), ask())


if __name__ == "__main__":
    unittest.main()
