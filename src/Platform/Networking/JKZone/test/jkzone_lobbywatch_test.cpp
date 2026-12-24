// When JK Zone's network thread gives up on a lobby that has stopped answering
// (../jkzone_lobbywatch.h). Built as jkzone_lobbywatch_test (CMakeLists.txt), or:
//   c++ -std=c++11 -Wall -Wextra -o t src/Platform/Networking/JKZone/test/jkzone_lobbywatch_test.cpp

#include "../jkzone_lobbywatch.h"

#include <stdio.h>

// Plain console binary: Windows builds define main=SDL_main for the game.
#undef main

using jkzone::LobbyWatch;

static int checks, failed;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main(void)
{
    // An answer in time, or anything else that comes, settles it.
    LobbyWatch w;
    w.answers = true;
    w.Pinged(1000, 0);
    CHECK(w.Look(8999, 0, true) == LobbyWatch::Fine);
    w.Heard();
    CHECK(w.Look(500000, 0, true) == LobbyWatch::Fine);

    // Nothing for eight seconds: dead, and said once. A second ping doesn't start the wait over.
    w.Pinged(20000, 0);
    w.Pinged(27000, 0);
    CHECK(w.Look(27999, 0, true) == LobbyWatch::Fine);
    CHECK(w.Look(28000, 0, true) == LobbyWatch::Dead);
    CHECK(w.Look(60000, 0, true) == LobbyWatch::Fine);

    // Outside a match a dead lobby can wait for the system to notice.
    w.Pinged(100000, 0);
    CHECK(w.Look(200000, 0, false) == LobbyWatch::Fine);
    w.Heard();

    // A relay that has never answered a ping isn't dead for not answering.
    LobbyWatch old;
    old.Pinged(1000, 0);
    CHECK(old.Look(100000, 0, true) == LobbyWatch::Fine);

    // A map on its way over a slow line: what's queued gets less, so ask again.
    w.Pinged(300000, 900000);
    CHECK(w.Look(308000, 500000, true) == LobbyWatch::AskAgain);
    w.Pinged(308000, 500000);
    CHECK(w.Look(316000, 500000, true) == LobbyWatch::Dead); // nothing of it has gone
    w.Pinged(400000, 900);
    CHECK(w.Look(408000, 0, true) == LobbyWatch::Dead);      // the odd packet proves nothing

    // The clock may be read before the ping's own time (two threads' clocks aren't, but be safe).
    w.Pinged(500000, 0);
    CHECK(w.Look(499999, 0, true) == LobbyWatch::Fine);

    printf("%s: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}
