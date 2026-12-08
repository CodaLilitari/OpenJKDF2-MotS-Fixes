#ifndef _PLATFORM_NETWORKING_JKZONE_CONTENT_H
#define _PLATFORM_NETWORKING_JKZONE_CONTENT_H

// What a JK Zone game needs besides its packets: the host's mod and level,
// and the rules its hits play by.
//
// Mods: a host's lobby entry carries a tail naming its mod, as the browser
// build's mods.js writes it:
//   "JKMD" <version u8 = 2> <flags u8> <name length u8>
//   [<mod fingerprint: 32 bytes>] [<pack fingerprint: 16 bytes>] <name>
// flags: 1 a mod (the SHA-256 of the mod packed into one GOB the browser's
// way), 2 the MotS Remastered pack (the first 16 bytes of its SHA-256).
//
// Levels and mods a joiner lacks come from the host as "JKMT" frames (the
// browser build's maps.js), over the "jk-map" data channel or the lobby,
// with every part that's a copy of a retail file sent as a reference the
// joiner fills in from its own game files (jkzone_xfer.cpp).

#include <stdint.h>
#include <string>

#include "jkzone_net.h"
#include "types.h"

namespace jkzone {
namespace content {

#define JKZONE_MAX_TAIL_HEX (256)

enum
{
    CONTENT_READY = 0,
    CONTENT_FAILED = 1,
    CONTENT_RESTART = 2,  // the engine restarts into the host's mod first
};

void Startup();
void Shutdown();
void ResetSession();

// The free multiplayer demo's episode (jk1mpdem.gob): its games run other
// files, so they're listed only to demo players.
bool IsDemoEpisode(const char* pGobName);

// The mod tail for our lobby entry as host ("" for none), hex.
std::string HostModTail();
// A tail's mod in words for the join screen ("" for none).
std::string DescribeTail(const std::string& tailHex);

// Before joining: makes sure this game runs the host's mod and has its
// level, getting them from the host if it can. CONTENT_READY to go on;
// CONTENT_RESTART after setting up the restart into the mod (the player then
// joins again); CONTENT_FAILED with why in errText.
int JoinReady(const jkMultiEntry& entry, const std::string& tailHex, int room, std::string& errText);

// How a blocking download shows how far along it is (what, bytes done and
// the total, 0 while asking), and keeps the window alive (false: the player
// cancelled).
typedef void (*ProgressUiFn)(const char* pWhat, uint64_t done, uint64_t total);
typedef bool (*PumpUiFn)();
void SetUi(ProgressUiFn progress, PumpUiFn pump);

// Hosting: we serve our level and mod to joiners who lack them.
void BeginHosting(const char* pEpisodeGob);
void EndHosting();

// The next level the host named (netcode 2): getting its GOB starts now if
// this game may not have the host's copy.
void NextNamed(const char* pGob);
// Before loading it: waits for that download. false with why in errText.
bool NextReady(const char* pGob, std::string& errText);
void HostFrame();
void PeerLeft(int id);

// A packet from the lobby or a link: true if it was a transfer frame (taken
// here) rather than a game packet.
bool OnPacket(const InItem& item);
// A game packet the engine is about to get.
void NoteReceived(const InItem& item);

// Hit rules: what our entry lists as host (rules | reach ms << 8; 0 is
// Classic), and what the host we joined lists (-1: it doesn't say).
int HostHitRules();
void SetJoinedHitRules(int rules);

} // namespace content
} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_CONTENT_H
