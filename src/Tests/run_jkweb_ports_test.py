#!/usr/bin/env python3
"""Test what this fork took over from JKWeb's pull requests, without game assets.

Numbers and kinds of message from another player's game, and starting places that
more players share than a level has.
"""

import sys

sys.dont_write_bytecode = True
from run_coop_world_test import main

SUITES = {
    "message_bounds_test": ((), "message-bounds-code.inc", [
        ("Dss/sithMulti.c", "int sithMulti_ProcessChat("),
        ("Dss/jkDSS.c", "int jkDSS_ProcessSetSaberInfo2("),
        ("Devices/sithComm.c", "static int sithComm_IsSaveOnly("),
    ]),
    "shared_starts_test": ((), "starts.inc", [
        ("World/sithThing.c", "static void sithThing_AddSharedStarts("),
        ("Gameplay/sithPlayer.c", "void sithPlayer_PlacePlayers("),
        ("Dss/sithMulti.c", "int sithMulti_GetSpawnIdx("),
    ]),
}

if __name__ == "__main__":
    sys.exit(main(SUITES, __doc__))
