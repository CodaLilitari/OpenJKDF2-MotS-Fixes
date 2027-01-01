#ifndef _PLATFORM_NETWORKING_JKZONE_LOBBYWATCH_H
#define _PLATFORM_NETWORKING_JKZONE_LOBBYWATCH_H

// Whether the lobby still answers. A socket can be open in name only (a router
// restarted, a NAT forgot it), and the system may not say so for minutes. The
// game kept sending into it until then, and if the direct link to the host
// dropped as well, the offer for a new one went the same way. In a match, a
// lobby that has answered pings before and then says nothing for DeadMs after
// one is given up on, as if it had closed, and the reconnect takes the seat
// back (net.checkLobby in the browser build).

#include <stddef.h>
#include <stdint.h>

namespace jkzone {

struct LobbyWatch
{
    enum { DeadMs = 8000 };
    // With more than this still to go out, a map is on its way over a slow line.
    // The odd packet doesn't count: the system takes that at once, even when it
    // goes nowhere.
    enum { Upload = 65536 };
    enum Verdict { Fine, AskAgain, Dead };

    bool answers = false;   // this lobby answers pings; not every relay does
    bool asked = false;     // a ping has gone out, and nothing came since
    uint64_t askedAt = 0;
    size_t waiting = 0;     // the bytes still to go out then

    // A socket was opened, or something came over it.
    void Heard() { asked = false; }

    void Pinged(uint64_t now, size_t pending)
    {
        if (asked)
            return; // the first one without an answer counts
        asked = true;
        askedAt = now;
        waiting = pending;
    }

    // Call it after reading what has come.
    Verdict Look(uint64_t now, size_t pending, bool inMatch)
    {
        if (!inMatch || !answers || !asked || now < askedAt || now - askedAt < DeadMs)
            return Fine;
        asked = false;
        return waiting > Upload && pending < waiting ? AskAgain : Dead;
    }
};

} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_LOBBYWATCH_H
