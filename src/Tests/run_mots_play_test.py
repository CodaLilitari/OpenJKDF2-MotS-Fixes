#!/usr/bin/env python3
"""Test things that turn and the end of a match in both games, without game assets.

What Mysteries of the Sith does otherwise than Jedi Knight there, and what it doesn't.
"""

import sys

sys.dont_write_bytecode = True
from run_coop_world_test import MATH, main

SUITES = {
    "mots_turning_test": (("src/World/sithTrackThing.c", *MATH), None, []),
    "match_scores_test": ((), "end-level.inc", [("Main/jkMain.c", "void jkMain_EndLevelScreenShow(")]),
}

if __name__ == "__main__":
    sys.exit(main(SUITES, __doc__))
