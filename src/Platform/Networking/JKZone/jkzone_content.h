#ifndef _PLATFORM_NETWORKING_JKZONE_CONTENT_H
#define _PLATFORM_NETWORKING_JKZONE_CONTENT_H

// What a JK Zone game needs besides its packets: the host's mod and level.
// (The rules its hits play by are jkzone_hits.c's.)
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

// The free multiplayer demo's episode (jk1mpdem.gob): verified size, SHA-256,
// and HTTP download path relative to the lobby's HTTP(S) origin.
constexpr uint64_t kDemoEpisodeSize = 674061;
extern const char* const kDemoEpisodeSha256;
extern const char* const kDemoEpisodeHttpPath;

bool IsDemoEpisode(const char* pGobName);

// HTTP settings shared with the lobby (CA bundle PEM + User-Agent) for
// verified demo-episode downloads.
void SetHttpConfig(const std::string& caBundlePem, const std::string& userAgent);
// Converts a JKZone lobby URL (wss://host[:port]/..., ws://..., or bare host)
// to its HTTP(S) origin ("https://host[:port]" or "http://host[:port]").
std::string LobbyHttpOrigin(const std::string& lobbyUrl);
// Ensures episode/jk1mpdem.gob exists and matches exact size & SHA-256,
// downloading from <lobby-http-origin>/levels/demo/jk1mpdem.b7bab76a6552.gob
// if absent or mismatched. Never falls back to retail JK1MP.gob.
bool EnsureDemoEpisode(std::string& errText, const std::string& lobbyUrlOverride = "", bool bRefreshEpisodes = true);

// Demo res1demo.gob player look allowlist (10 models, 6 sounds) and session clamp.
bool IsDemoModel(const char* pModel);
bool IsDemoSound(const char* pSound);
bool ClampDemoLook(char* pModel, size_t modelCap, char* pSound, size_t soundCap);
void ApplyDemoSkinClamp(bool bDemoRoom, bool bModded);
void RestoreDemoSkinClamp();
bool IsUnmoddedDemoSession();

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
void HostMap(const char* pEpisodeGob);
void HostNext(const char* pEpisodeGob);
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

} // namespace content
} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_CONTENT_H
