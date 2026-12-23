#!/usr/bin/env python3
"""The campaign pilot's tools, without a game: a made-up level and made-up logs."""
import contextlib
import io
from pathlib import Path
import re
import struct
import sys
import tempfile
import types
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools" / "campaign-pilot"
sys.path.insert(0, str(TOOLS))
import campaign_pilot
import jk_levels
import level_rules

LEVEL = """
SECTION: GEORESOURCE
World vertices 4
0: 0.0 0.0 0.0
1: 1.0 0.0 0.0
2: 1.0 1.0 0.0
3: 0.0 1.0 0.0
World surfaces 2
0: 1 0x4 0x4 4 3 0 -1 0.0 4 0,0 1,1 2,2 3,3 1.0 1.0 1.0 1.0
1: 1 0x4 0x4 4 3 0 -1 0.0 3 0,0 1,1 2,2 1.0 1.0 1.0
0: 0.0 0.0 1.0
1: 1.0 0.0 0.0
SECTION: SECTORS
World sectors 1
SECTOR 0
FLAGS 0x0
SURFACES 0 2
SECTION: COGS
World cogs 5
0: 00_elev_switch.cog 1 1 -1 4.0
1: 00_doorkey.cog 2 1
2: 00_doorswitch.cog 2 1
3: 00_deathfloor.cog 0 1
4: 00_sectordamage.cog 0 10.0 1.0
SECTION: TEMPLATES
World templates 3
_actor none type=actor
troop _actor health=60
lift none type=cog
SECTION: THINGS
World things 3
0: troop troop 0.5 0.5 0.1 0.0 0.0 0.0 0
1: lift lift 0.0 0.0 0.0 0.0 0.0 0.0 0 numframes=2 frame=(0.0/0.0/0.0:0.0/0.0/0.0) frame=(0.0/0.0/2.0:0.0/0.0/0.0)
2: lift lift 1.0 0.0 0.0 0.0 0.0 0.0 0
"""
SCRIPTS = {
    "00_elev_switch.cog": "symbols\nmessage activated\nthing elevator\nsurface button\nsurface lower_adjoin0\nflex speed=4.0\nint i local\nend\ncode\nend\n",
    "00_doorkey.cog": "symbols\nthing door\nint key=0\nend\ncode\nend\n",
    "00_doorswitch.cog": "symbols\nthing door0\nsurface switch0\nend\ncode\nend\n",
    "00_deathfloor.cog": "symbols\nsurface floor0\nsurface floor1\nend\ncode\nend\n",
    "00_sectordamage.cog": "symbols\nsector sector0\nflex damage=10\nflex damageinterval=1\nend\ncode\nend\n",
}


def archive(contents):
    """A GOB file with these members."""
    table, body, at = b"", b"", 16 + 136 * len(contents)
    for name, text in contents.items():
        data = text.encode("latin1")
        table += struct.pack("<II128s", at + len(body), len(data), name.replace("/", "\\").encode("latin1"))
        body += data
    return b"GOB " + struct.pack("<III", 0x14, 12, len(contents)) + table + body


def log(levels, *more):
    lines = []
    for name in levels:
        lines += [f"0.020 level {name} things 10 difficulty 0", "0.020 step 0 sector 1 | hp 100 at 0.00 0.00 0.00 sector 0", "61.500 step 1 end | hp 100"]
    return "\n".join([*lines, *more]) + "\n"


PLANS = Path(jk_levels.__file__).parent / "plans"
# Mysteries of the Sith: the levels that have a plan so far
EVERY_LEVEL = [*jk_levels.CAMPAIGN, *jk_levels.DARK.values(), *(level for level in jk_levels.MOTS if (PLANS / f"{level}.plan").exists())]


class Levels(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        here = Path(self.folder.name)
        (here / "a.gob").write_bytes(archive({"jkl/Test.jkl": "old", "../evil.cog": "x", "cog/../../evil.cog": "x", "mat/skip.mat": "x"}))
        (here / "b.gob").write_bytes(archive({"jkl/Test.jkl": LEVEL, **{"cog/" + name: text for name, text in SCRIPTS.items()}}))
        self.assertEqual(jk_levels.unpack([here / "a.gob", here / "b.gob"], here / "files"), 1 + 1 + len(SCRIPTS))
        self.assertEqual(sorted(path.name for path in here.iterdir()), ["a.gob", "b.gob", "files"])
        jk_levels.files = here / "files"
        self.level = jk_levels.load("test")

    def test_reads_the_level(self):
        level = self.level
        self.assertEqual([surface.vertices for surface in level.surfaces], [[0, 1, 2, 3], [0, 1, 2]])
        self.assertEqual([surface.normal[2] for surface in level.surfaces], [1.0, 0.0])
        self.assertEqual([thing.type for thing in level.things], ["actor", "cog", "cog"])
        self.assertEqual(len(level.things[1].frames), 2)
        self.assertEqual(level_rules.seeds(level), ["0.5000 0.5000 0.1000"])

    def test_rules_from_the_scripts(self):
        # 2 units at 0.4 a second, and a moment to get going
        self.assertEqual(level_rules.lifts(self.level), ["call 1 0", "call 1 1 1", "go 1 0 1 6.0 1", "go 1 1 0 8.0"])
        self.assertEqual(level_rules.doors(self.level), ["2 1", "key 2 47"])
        # the wall is no floor to die on, and ten a second hurts without killing at once
        self.assertEqual(level_rules.avoid(self.level), ["h0 s0"])


class Plans(unittest.TestCase):
    def test_every_level_has_a_plan_the_pilot_can_read(self):
        source = (ROOT / "src/Main/stdAgentPilot.c").read_text()
        verbs = set(re.findall(r'"(\w+)"', re.search(r"VERBS\[\] = \{(.*?)NULL", source, re.S)[1]))
        table = re.search(r"int type, args; \} K\[\] = \{(.*?)\};", source, re.S)[1]
        conditions = {name: int(number) for name, number in re.findall(r'\{"(\w+)", C_\w+, (\d)\}', table)}
        self.assertGreater(len(verbs), 30)
        self.assertGreater(len(conditions), 15)
        self.assertEqual(sorted(path.stem for path in (TOOLS / "plans").glob("*.plan")), sorted(EVERY_LEVEL))
        for path in (TOOLS / "plans").glob("*.plan"):
            steps = [line for line in campaign_pilot.notes(path) if line]
            self.assertTrue(steps[-1].startswith("end"), path.name)
            for line in steps:
                words = line.split()
                if words[0] in ("h:", "c:", "h+:", "c+:"):
                    words = words[1:]
                self.assertIn(words[0], verbs, f"{path.name}: {line}")
                asked = words.index("until") + 1 if "until" in words else 1 if words[0] in ("need", "skip", "behind") else 0
                if asked:
                    self.assertIn(words[asked], conditions, f"{path.name}: {line}")
                    self.assertGreaterEqual(len(words) - asked - 1, conditions[words[asked]], f"{path.name}: {line}")

    def test_notes_for_the_survey(self):
        for path in (TOOLS / "maps").glob("*.after"):
            self.assertIn(path.stem, EVERY_LEVEL)
            for line in filter(None, campaign_pilot.notes(path)):
                self.assertRegex(line, r"^(?:(?:pass|wet|dry|calm|still|gone|perch) \d+|try \d+ \d+)$")


class Proof(unittest.TestCase):
    def verdict(self, host, client):
        with tempfile.TemporaryDirectory() as folder:
            run = Path(folder)
            (run / "host.log").write_text(host)
            (run / "client.log").write_text(client)
            (run / "host.keys").write_text("0.1 key 26 1\n0.2 key 26 0\n0.2 mouse 3 -1\n")
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                code = campaign_pilot.check(types.SimpleNamespace(run_folder=run))
            return code, said.getvalue(), campaign_pilot.summary(run)

    def test_what_counts_as_a_playthrough(self):
        whole = log(jk_levels.CAMPAIGN, "70.000 allowance bin 12 40 -> 400", "80.000 screen gui 13 menu 0")
        code, said, result = self.verdict(whole, whole)
        self.assertEqual(code, 0, said)
        self.assertEqual(result["game_seconds"]["host"], round(61.5 * 20 + 80))
        self.assertEqual(result["allowance"], {"12": 2})
        self.assertEqual(result["events"]["host"], {"key": 2, "mouse": 1})
        for name, host in {
            "a level short": log(jk_levels.CAMPAIGN[:-1], "80.000 screen gui 13 menu 0"),
            "a level twice": log(jk_levels.CAMPAIGN[:3] + jk_levels.CAMPAIGN[2:], "80.000 screen gui 13 menu 0"),
            "no credits": log(jk_levels.CAMPAIGN),
            "put somewhere": whole + "1.000 TEST START at step 4. This is not a playthrough.\n",
            "given a key": whole + "1.000 allowance bin 46 0 -> 1\n",
            "given the lightsaber": whole + "3.000 lightsaber given, since this did not start at the first level\n",
        }.items():
            with self.subTest(name):
                self.assertEqual(self.verdict(host, whole)[0], 1)
        self.assertEqual(self.verdict(whole, "")[0], 1)

    def test_either_side(self):
        light, dark, mots = (log(order, "80.000 screen gui 13 menu 0") for order in jk_levels.WAYS.values())
        self.assertIn("on the light side", self.verdict(light, light)[1])
        self.assertIn("Mysteries of the Sith", self.verdict(mots, mots)[1])
        code, said, _ = self.verdict(dark, dark)
        self.assertEqual(code, 0, said)
        self.assertIn("on the dark side", said)
        self.assertEqual(self.verdict(light, dark)[0], 1)
        order = jk_levels.WAYS["dark"]
        mixed = log([*order[:-1], "21ajerec"], "80.000 screen gui 13 menu 0")
        self.assertEqual(self.verdict(mixed, mixed)[0], 1)


if __name__ == "__main__":
    unittest.main()
