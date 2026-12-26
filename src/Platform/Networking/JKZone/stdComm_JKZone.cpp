#include "stdComm_JKZone.h"

#ifdef PLATFORM_JKZONE

#include "jkzone_net.h"
#include "jkzone_feed.h"
#include "jkzone_rtc.h"
#include "jkzone_util.h"
#include "jkzone_content.h"
#include "jkzone_xfer.h"
#include "jkzone_netcode.h"

#include "Win95/stdComm.h"
#include "Dss/sithMulti.h"
#include "Platform/Networking/jkCoopJoin.h"
#include "General/stdString.h"
extern "C" {
#include "Platform/wuRegistry.h" // no extern "C" of its own
}
#include "Platform/Common/stdEmbeddedRes.h"
extern "C" {
#include "Devices/sithConsole.h" // no extern "C" of its own
#include "General/stdMath.h"
#include "General/stdPalEffects.h"
#include "Gui/jkGUITitle.h" // no extern "C" of their own
#include "Gui/jkGUIRend.h"
#include "Main/jkHud.h"
#include "Main/jkRes.h"
#include "World/sithWorld.h"
#include "Win95/Window.h"
}
#include "Main/Main.h"
#include "stdPlatform.h"
#include "version.h"
#include "jk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <thread>
#include <vector>

extern "C" {
extern char16_t jkGuiMultiplayer_ipText[256];
int stdComm_JKZone_bActive = 0;

// The network side's log lines (jkzone_net.cpp, jkzone_rtc.cpp).
void jkzone_LogLine(const char* pLine)
{
    stdPlatform_Printf("OpenJKDF2: %s\n", pLine);
    fflush(stdout);
}
}

using namespace jkzone;

#define JKZONE_MAX_LISTED (32)
#define JKZONE_CONNECT_MS (5000)
#define JKZONE_REPLY_MS (5000)
#define JKZONE_LIST_MS (500)
// How long a joiner with no direct link to the host waits for a lost lobby
// to come back before it gives up on the host (the browser build's
// WSRELAY_LOBBY_GRACE_MS).
#define JKZONE_LOBBY_GRACE_MS (20000)
#define JKZONE_MAX_PACKET (4096)

static const char16_t* kDefaultLobby = u"jediknight.zone";

// Why the lobby turned our join down.
enum
{
    JOINERR_NONE = 0,
    JOINERR_OTHER = 1,
    JOINERR_FULL = 2,
    JOINERR_NEWER = 3,
    JOINERR_OLDER = 4,
    JOINERR_PASSWORD = 5,
    JOINERR_PASSWORD_WAIT = 6,
    JOINERR_NO_ROOM = 7,
};

static struct
{
    bool started = false;
    bool coopMode = false;   // Co-op shortcut and its lobby, independent of the selected room.
    bool closingLobby = false;
    char16_t lobbyW[256] = {0};
    char16_t coopLobbyW[256] = {0};

    // The lobby's latest list, and the rooms behind the entries the join
    // screen shows now (jkGuiMultiplayer_aEntries).
    int numListed = 0;
    int listRooms[JKZONE_MAX_LISTED];
    jkMultiEntry listEntries[JKZONE_MAX_LISTED];
    std::string listTails[JKZONE_MAX_LISTED];
    bool listPw[JKZONE_MAX_LISTED];
    int listHits[JKZONE_MAX_LISTED];
    bool listHasCoop[JKZONE_MAX_LISTED];
    jkCoopSessionConfig listCoop[JKZONE_MAX_LISTED];
    bool listIsDemo[JKZONE_MAX_LISTED];
    int numShown = 0;
    int shownRooms[JKZONE_MAX_LISTED];
    std::string shownTails[JKZONE_MAX_LISTED];
    bool shownPw[JKZONE_MAX_LISTED];
    int shownHits[JKZONE_MAX_LISTED];
    bool shownHasCoop[JKZONE_MAX_LISTED];
    jkCoopSessionConfig shownCoop[JKZONE_MAX_LISTED];
    bool listAsked = false, listReceived = false, listGaveUp = false, listUnshown = false;
    bool listDropped = false, listMots = false, listCoopMode = false, listDemo = false;
    bool shownIsDemo[JKZONE_MAX_LISTED];
    int demoModeOverride = -1;
    uint32_t listAskedAt = 0;
    int pendingRoom = -1;

    // The session.
    bool hosting = false, hostPending = false, joining = false, joined = false;
    bool hostLeft = false, seatLost = false;
    uint32_t relayLostAt = 0;
    int joinError = JOINERR_NONE;
    std::string joinErrorText;
    int room = -1;
    uint32_t id = 0xFFFFFFFF;
    std::deque<int> disconnected;
    std::vector<int> leftPending;
    std::vector<int> welcomed;

    jkMultiEntry storedEntry;       // the game we host
    jkMultiEntry storedEntryEnum;   // the game we joined
    std::string hostTail;           // our mod, as we host (hex)
    std::string storedTailEnum;     // the joined game's mod (hex, stripped of "JKCP")
    bool joinedHasCoop = false;
    jkCoopSessionConfig joinedCoop;

    // The game packet the engine is handling: whether it came on a fast lane,
    // with that number (stdComm_JKZone_RecvSeq).
    bool recvHasSeq = false;
    uint32_t recvSeq = 0;

    // Spectator feed keyframe state (host).
    bool keyframing = false;
    char feedKeyLevel[176] = {0};

    // Spectator first-person POV feed state (host and joiners; 'J' 'P' 0x504A).
    uint8_t povSent[36] = {0};
    bool povHasSent = false;
    uint32_t povSentMs = 0;
    uint8_t palSent[52] = {0};
    bool palHasSent = false;
    uint32_t palSentMs = 0;
    stdPalEffect palLast = {0};
    bool tracksHasSent = false;
    uint32_t tracksSentMs = 0;

    uint8_t sendBuf[JKZONE_MAX_PACKET];
} J;

// The clocks of the players Hit what you see asks for (stdComm_JKZone_SyncClock),
// as this game's pings measure them (ClockTick, TakeNs below).
namespace {
struct ClockSync
{
    double since = 0.0;     // when this game started asking for it, 0: not
    double nextAt = 0.0;
    uint32_t seq = 0;
    std::deque<std::pair<uint32_t, double>> sent;   // pings out: seq, sent
    std::deque<std::pair<double, double>> samples;  // rtt, offset
};
std::map<int, ClockSync> s_clocks;
}

static void Logf(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    stdPlatform_Printf("OpenJKDF2: %s\n", buf);
}

#define JKZ_VERBOSE(...) do { if (Main_bVerboseNetworking) Logf(__VA_ARGS__); } while (0)

// ---------------------------------------------------------------------------
// Entries

// The hit rules an entry says its host plays by (rules | reach ms << 8), or
// -1 for a host that doesn't say, which plays Classic.
#define JKZONE_HITS_ENTRY_MAGIC (0x4A4B4852) // "JKHR", as the browser build lists it

static int EntryHits(const jkMultiEntry* pEntry)
{
    if (pEntry->guidInstance.c != JKZONE_HITS_ENTRY_MAGIC)
        return -1;
    return (int)pEntry->guidInstance.d;
}

// The rules a joined game's entry says its host plays by, for the match until
// the host's hello says so again: Classic if it doesn't say.
static void TakeEntryHits(const jkMultiEntry* pEntry)
{
    int hits = EntryHits(pEntry);
    if (hits < 0)
        stdComm_JKZone_SetHitRules(STDCOMM_JKZONE_HITS_CLASSIC, STDCOMM_JKZONE_REACH_DEFAULT);
    else
        stdComm_JKZone_SetHitRules((hits & 0xFF) == STDCOMM_JKZONE_HITS_HWYS ? STDCOMM_JKZONE_HITS_HWYS : STDCOMM_JKZONE_HITS_CLASSIC,
                                   stdComm_JKZone_ClampReach(hits >> 8));
}

// A complete JKMD descriptor is an ordinary room, even when its name or
// fingerprint ends in the bytes of a JKCP record. Only consume JKCP at a
// record boundary. A campaign with a mod, or with an incompatible header,
// must never fall through to ordinary multiplayer's content transfers.
static bool SplitCoopTail(const std::string& tail, std::string& mod, bool& campaign, jkCoopSessionConfig& cfg)
{
    mod.clear();
    campaign = false;
    cfg = {};
    if (tail.empty())
        return true;

    uint8_t header[7];
    if (tail.size() >= 14 && FromHex(tail.c_str(), header, sizeof(header)) && !memcmp(header, "JKMD", 4))
    {
        const int flags = header[5];
        const size_t bytes = 7 + ((flags & 1) ? 32 : 0) + ((flags & 2) ? 16 : 0) + header[6];
        if (header[4] != 2 || !flags || (flags & ~3) || header[6] > 63 ||
            !!(flags & 1) != !!header[6] || tail.size() != bytes * 2 || tail.size() > JKZONE_MAX_TAIL_HEX)
            return false;
        mod = tail;
        return true;
    }

    uint8_t raw[JK_COOP_META_WIRE_SIZE];
    if (tail.size() != JK_COOP_META_HEX_SIZE || !FromHex(tail.c_str(), raw, sizeof(raw)) || memcmp(raw, "JKCP", 4))
        return false;
    campaign = true;
    // Keep an unsupported campaign identifiable in the lobby, with a config
    // that cannot pass jkCoop_CanJoin. The welcome is checked separately.
    if (!jkCoop_DecodeMeta(raw, sizeof(raw), &cfg))
        cfg = {};
    return true;
}

static bool CampaignRoom(const jkMultiEntry& entry, const jkCoopSessionConfig& cfg, bool mots)
{
    const char* ep = entry.episodeGobName;
    const char* map = entry.mapJklFname;
    const char* ext = strrchr(map, '.');
    return (entry.multiModeFlags & MULTIMODEFLAG_COOP) && jkCoop_CanJoin(&cfg, mots)
        && entry.field_E0 == 10 && entry.maxPlayers >= 2 && entry.maxPlayers <= JKPLAYER_NUM_INFOS
        && !(entry.sessionFlags & SESSIONFLAG_20)
        && (!__strcmpi(ep, mots ? "jkm" : "jk1") || !__strcmpi(ep, mots ? "jkm.goo" : "jk1.gob"))
        && ext && ext != map && !__strcmpi(ext, ".jkl") && !strpbrk(map, "/\\:");
}

// An entry, then the hex of an optional "JKMD" mod tail and/or "JKCP" Co-op tail.
static bool EntryFromHex(const std::string& hex, jkMultiEntry* pOut, std::string& modTail, bool& hasCoop, jkCoopSessionConfig& coopOut)
{
    const size_t entryHex = sizeof(jkMultiEntry) * 2;
    const size_t maxTailHex = JKZONE_MAX_TAIL_HEX + JK_COOP_META_HEX_SIZE;
    if (hex.size() < entryHex || hex.size() > entryHex + maxTailHex || (hex.size() - entryHex) % 2)
        return false;
    std::string rawTail = hex.substr(entryHex);
    if (!IsHex(rawTail))
        return false;
    if (!FromHex(hex.c_str(), pOut, sizeof(jkMultiEntry)))
        return false;
    if (!memchr(pOut->episodeGobName, 0, sizeof(pOut->episodeGobName))
        || !memchr(pOut->mapJklFname, 0, sizeof(pOut->mapJklFname))
        || pOut->serverName[31] || pOut->wPassword[31])
        return false;
    return SplitCoopTail(rawTail, modTail, hasCoop, coopOut)
        && (!hasCoop || (pOut->multiModeFlags & MULTIMODEFLAG_COOP));
}

static std::string EntryHex(const jkMultiEntry* pEntry)
{
    jkMultiEntry entry = *pEntry;
    // The hit rules the host plays by, as the browser build's entries say
    // them: every game in the match plays by them. PvE Co-op always uses Classic.
    int reachMs = STDCOMM_JKZONE_REACH_DEFAULT;
    int rules = STDCOMM_JKZONE_HITS_CLASSIC;
    if (!(entry.multiModeFlags & MULTIMODEFLAG_COOP))
        rules = stdComm_JKZone_GetHitRules(&reachMs);
    entry.guidInstance.c = JKZONE_HITS_ENTRY_MAGIC;
    entry.guidInstance.d = (uint32_t)rules | ((uint32_t)reachMs << 8);
    std::string hex = ToHex(&entry, sizeof(entry)) + J.hostTail;
    if (entry.multiModeFlags & MULTIMODEFLAG_COOP)
    {
        jkCoopSessionConfig cfg;
        jkCoop_GetSessionConfig(&cfg);
        char coopHex[JK_COOP_META_HEX_SIZE + 1];
        if (jkCoop_EncodeMetaHex(&cfg, coopHex, sizeof(coopHex)) == JK_COOP_META_HEX_SIZE)
            hex += coopHex;
    }
    return hex;
}

static void SendEntry(const char* pOp, int id, const jkMultiEntry* pEntry)
{
    std::string hex = EntryHex(pEntry);
    if (id >= 0)
        Net::Get().SendText(std::string(pOp) + " " + std::to_string(id) + " " + hex);
    else
        Net::Get().SendText(std::string(pOp) + " " + hex);
    if (!strcmp(pOp, "host") || !strcmp(pOp, "update"))
        Net::Get().SetHostEntry(hex);
}

// ---------------------------------------------------------------------------
// Session bookkeeping

static void ResetSession()
{
    J.hosting = J.hostPending = J.joining = J.joined = false;
    J.hostLeft = J.seatLost = false;
    J.relayLostAt = 0;
    J.joinError = JOINERR_NONE;
    J.room = -1;
    J.id = 0xFFFFFFFF;
    J.disconnected.clear();
    J.leftPending.clear();
    J.welcomed.clear();
    J.recvHasSeq = false;
    J.recvSeq = 0;
    J.joinedHasCoop = false;
    memset(&J.joinedCoop, 0, sizeof(J.joinedCoop));
    J.keyframing = false;
    J.feedKeyLevel[0] = 0;
    J.povHasSent = false;
    J.povSentMs = 0;
    J.palHasSent = false;
    J.palSentMs = 0;
    memset(&J.palLast, 0, sizeof(J.palLast));
    J.tracksHasSent = false;
    J.tracksSentMs = 0;
    s_clocks.clear();
    stdComm_JKZone_ResetHits();
    stdComm_JKZone_ResetMotion();
    stdComm_JKZone_ResetSwings();
    content::ResetSession();
    Net::Get().EndSession();
}

// PlacePlayers owns jkPlayer_maxPlayers (the map's walkplayer/spawn count).
// CTF needs spawn indices 16..31 (respawnMask 0x0000FFFF) even when the room
// player limit (J.storedEntry.maxPlayers) is smaller, so never truncate
// jkPlayer_maxPlayers; cap session admission separately here and in
// sithMulti_ProcessJoinRequest.
static uint32_t SessionSlotLimit()
{
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > JKPLAYER_NUM_INFOS)
        limit = JKPLAYER_NUM_INFOS;
    if (J.storedEntry.maxPlayers > 0 && (uint32_t)J.storedEntry.maxPlayers < limit)
        limit = (uint32_t)J.storedEntry.maxPlayers;
    return limit;
}

// Same count GNSServer::RealConnectedPlayers reports to joining clients.
static int RealConnectedPlayers()
{
    int amt = 0;
    uint32_t limit = SessionSlotLimit();
    for (uint32_t i = 0; i < limit; i++)
    {
        if (!i && jkGuiNetHost_bIsDedicated)
            continue;
        if ((jkPlayer_playerInfos[i].flags & 2) && !jkPlayer_playerInfos[i].playerNetId)
            continue;
        amt++;
    }
    return amt;
}

static void Unwelcome(int id)
{
    J.welcomed.erase(std::remove(J.welcomed.begin(), J.welcomed.end(), id), J.welcomed.end());
}

// Whether a player welcomed now would get a slot: sithMulti only answers
// "too many players" once a joiner has loaded the level.
static bool HasFreeSlot()
{
    uint32_t limit = SessionSlotLimit();
    for (size_t i = 0; i < J.welcomed.size();)
    {
        bool seated = false;
        for (uint32_t j = 0; j < limit; j++)
        {
            if ((jkPlayer_playerInfos[j].flags & 2) && jkPlayer_playerInfos[j].playerNetId == (uint32_t)J.welcomed[i])
            {
                seated = true;
                break;
            }
        }
        if (seated)
            J.welcomed.erase(J.welcomed.begin() + i);
        else
            i++;
    }
    int numFree = 0;
    for (uint32_t j = 0; j < limit; j++)
        if ((jkPlayer_playerInfos[j].flags & 2) && !jkPlayer_playerInfos[j].playerNetId)
            numFree++;
    return numFree > (int)J.welcomed.size();
}

static void UpdateLobby()
{
    if (!J.hosting)
        return;
    // A peer can arrive with "hosted", before sithMulti_CreatePlayer commits
    // the campaign flags. As in WelcomePeer, ignore the previous mode's rules.
    if (((J.storedEntry.multiModeFlags ^ sithMulti_multiModeFlags) & MULTIMODEFLAG_COOP) == 0)
        J.storedEntry.multiModeFlags = sithMulti_multiModeFlags;
    SendEntry("update", -1, &J.storedEntry);
}

// What GNSServer does when a connection comes in: give the client its id and
// the session description (with how many play now).
static void WelcomePeer(int id)
{
    JKZ_VERBOSE("JKZone: assigning ID %x", id);
    if (((J.storedEntry.multiModeFlags ^ sithMulti_multiModeFlags) & MULTIMODEFLAG_COOP) == 0)
        J.storedEntry.multiModeFlags = sithMulti_multiModeFlags;
    jkMultiEntry entry = J.storedEntry;
    entry.numPlayers = RealConnectedPlayers();
    entry.maxPlayers = J.storedEntry.maxPlayers;

    // Never truncate jkPlayer_maxPlayers to J.storedEntry.maxPlayers: CTF maps
    // require spawn points 16..31 (respawnMask 0x0000FFFF) to remain visible
    // to SyncPlayers and sithMulti_GetSpawnIdx on both host and joiners.

    // With no slot left, a player count at the limit, which the joiner
    // takes as full before loading anything.
    Unwelcome(id);
    if (!HasFreeSlot())
    {
        Logf("JKZone: no player slot left for client id %x; it's told the game is full.", id);
        entry.numPlayers = entry.maxPlayers;
    }
    else if (J.welcomed.size() < 64)
    {
        J.welcomed.push_back(id);
    }
    SendEntry("welcome", id, &entry);
}

static void PeerLeft(int id)
{
    Logf("JKZone: client id %x has left.", id);
    J.leftPending.erase(std::remove(J.leftPending.begin(), J.leftPending.end(), id), J.leftPending.end());
    Unwelcome(id);
    Net::Get().ClosePeer((uint32_t)id);
    content::PeerLeft(id);

    if (sithMulti_ShouldReportDisconnect((uint32_t)id))
        J.disconnected.push_back(id);
}

// The lobby says player id left. With their direct link still up they're
// still playing (their socket to the lobby dropped), so that waits until
// the link goes down.
static void PeerLeftOnRelay(int id)
{
    if (!Net::Get().DirectOpen((uint32_t)id))
    {
        PeerLeft(id);
        return;
    }
    if (std::find(J.leftPending.begin(), J.leftPending.end(), id) == J.leftPending.end())
        J.leftPending.push_back(id);
    Logf("JKZone: the lobby says client id %x left, but its direct link is up. Keeping it.", id);
}

static void CheckLeftPending()
{
    for (size_t i = 0; i < J.leftPending.size();)
    {
        int id = J.leftPending[i];
        if (Net::Get().DirectOpen((uint32_t)id))
            i++;
        else
            PeerLeft(id); // takes it off the list
    }
}

// ---------------------------------------------------------------------------
// The lobby's lines

static void HandleList(const std::string& args)
{
    bool lobbyPw = Net::Get().ListCheckedPasswords();
    int n = 0;
    size_t at = 0;
    auto next = [&](std::string& tok) -> bool {
        while (at < args.size() && args[at] == ' ')
            at++;
        if (at >= args.size())
            return false;
        size_t end = args.find(' ', at);
        tok = args.substr(at, end == std::string::npos ? std::string::npos : end - at);
        at = end == std::string::npos ? args.size() : end;
        return true;
    };
    std::string tRoom, tPlayers, tHex;
    while (next(tRoom) && next(tPlayers) && next(tHex))
    {
        if (n >= JKZONE_MAX_LISTED)
            break;
        jkMultiEntry* pEntry = &J.listEntries[n];
        if (!EntryFromHex(tHex, pEntry, J.listTails[n], J.listHasCoop[n], J.listCoop[n]))
            continue;
        // Filter before counting the shortcut's 32 slots. A busy shared lobby
        // may list competitive rooms ahead of the first campaign.
        // Experimental co-op sets the flag too, but has no campaign metadata.
        if (J.coopMode && !J.listHasCoop[n])
            continue;
        // Never show JK1 Demo rooms in MotS mode. In JK1 mode: when demo-only
        // mode (-jkzoneDemo / OPENJKDF2_JKZONE_DEMO=1) is active, list ONLY
        // demo rooms (matching JKWeb Module.jkDemo); otherwise list both
        // retail and [Demo] rooms.
        bool isDemo = content::IsDemoEpisode(pEntry->episodeGobName);
        if (Main_bMotsCompat)
        {
            if (isDemo)
                continue;
        }
        else if (stdComm_JKZone_IsDemoMode())
        {
            if (!isDemo)
                continue;
        }
        int room = atoi(tRoom.c_str());
        J.listRooms[n] = room;
        pEntry->numPlayers = atoi(tPlayers.c_str());
        J.listHits[n] = EntryHits(pEntry);
        J.listPw[n] = lobbyPw;
        J.listIsDemo[n] = isDemo;
        // The join screen keeps its selection by guidInstance, so each room
        // needs its own.
        memset(&pEntry->guidInstance, 0, sizeof(pEntry->guidInstance));
        pEntry->guidInstance.a = 0x4A4B5753; // "JKWS"
        pEntry->guidInstance.b = (uint32_t)room;
        // The join screen checks this is 10 (the version).
        if (!J.listHasCoop[n])
            pEntry->field_E0 = 10;
        n++;
    }
    J.numListed = n;
    J.listReceived = true;
    J.listUnshown = true;
}

static void HandleText(const std::string& text)
{
    JKZ_VERBOSE("JKZone >> %.100s", text.c_str());
    size_t sp = text.find(' ');
    std::string op = text.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : text.substr(sp + 1);
    std::string arg1 = rest.substr(0, rest.find(' '));

    if (op == "list")
    {
        HandleList(rest);
    }
    else if (op == "hosted")
    {
        if (J.hostPending && !arg1.empty())
        {
            J.room = atoi(arg1.c_str());
            J.hostPending = false;
            J.hosting = true;
            Logf("JKZone: hosting room %d on the lobby", J.room);
        }
    }
    else if (op == "peer-joined")
    {
        if (J.hosting && !arg1.empty())
        {
            int id = atoi(arg1.c_str());
            // The lobby gave this id to someone new, so whoever had it is gone.
            if (std::find(J.leftPending.begin(), J.leftPending.end(), id) != J.leftPending.end())
                PeerLeft(id);
            WelcomePeer(id);
            UpdateLobby();
        }
    }
    else if (op == "peer-left")
    {
        if (J.hosting && !arg1.empty())
        {
            PeerLeftOnRelay(atoi(arg1.c_str()));
            UpdateLobby();
        }
    }
    else if (op == "peer-lost" || op == "peer-back")
    {
        if (J.hosting && !arg1.empty())
        {
            int id = atoi(arg1.c_str());
            if (op == "peer-lost")
                Logf("JKZone: client id %x lost the lobby; its seat is held (direct link %s).", id, Net::Get().DirectOpen(id) ? "up" : "down");
            else
                Logf("JKZone: client id %x is back on the lobby.", id);
        }
    }
    else if (op == "host-lost" || op == "host-back")
    {
        if (J.joined)
        {
            if (op == "host-lost")
                Logf("JKZone: the host lost the lobby; its seat is held (direct link %s).", Net::Get().DirectOpen(1) ? "up" : "down");
            else
            {
                Logf("JKZone: the host is back on the lobby.");
                J.hostLeft = false;
            }
        }
    }
    else if (op == "rejoined" || op == "rehosted")
    {
        if (J.joined || J.hosting)
        {
            J.seatLost = false;
            Logf("JKZone: back in room %d on the lobby.", J.room);
        }
    }
    else if (op == "welcome")
    {
        size_t sp2 = rest.find(' ');
        std::string hex = sp2 == std::string::npos ? "" : rest.substr(sp2 + 1);
        jkMultiEntry entry;
        std::string tail;
        bool hasCoop = false;
        jkCoopSessionConfig coopCfg;
        if (J.joining && !arg1.empty() && EntryFromHex(hex, &entry, tail, hasCoop, coopCfg))
        {
            // Same as GNSClient receiving its GNSInfoPacket.
            J.id = (uint32_t)atoi(arg1.c_str());
            JKZ_VERBOSE("JKZone: we are ID %x", J.id);
            J.storedEntryEnum = entry;
            if (!hasCoop)
                J.storedEntryEnum.field_E0 = 10;
            J.storedTailEnum = tail;
            J.joinedHasCoop = hasCoop;
            J.joinedCoop = coopCfg;
            J.joining = false;
            J.joined = true;
        }
    }
    else if (op == "host-left")
    {
        if (J.joined)
        {
            Logf("JKZone: the host has disconnected%s.", Net::Get().DirectOpen(1) ? ", says the lobby, but its direct link is up" : "");
            J.hostLeft = true;
        }
    }
    else if (op == "error")
    {
        size_t sp2 = rest.find(' ');
        std::string code = arg1;
        std::string detail = sp2 == std::string::npos ? "" : rest.substr(sp2 + 1);
        Logf("JKZone: lobby error: %s%s%s", code.c_str(), detail.empty() ? "" : " ", detail.c_str());
        if (J.joining)
        {
            if (code == "full")
                J.joinError = JOINERR_FULL;
            else if (code == "version")
                J.joinError = detail == "older" ? JOINERR_OLDER : JOINERR_NEWER;
            else if (code == "password")
                J.joinError = detail == "wait" ? JOINERR_PASSWORD_WAIT : JOINERR_PASSWORD;
            else if (code == "no-room")
                J.joinError = JOINERR_NO_ROOM;
            else
                J.joinError = JOINERR_OTHER;
        }
        if (J.hostPending)
            J.hostPending = false;
        // Our seat wasn't held, so the lobby can't reach the room for us.
        if ((J.joined || J.hosting) && code == "no-seat")
            J.seatLost = true;
    }
}

// Handles queued lobby lines. Game packets only mean something inside a
// session, which Receive handles, so outside one they're dropped.
static void PumpControl()
{
    InItem item;
    while (Net::Get().PopInbound(item))
    {
        if (item.isText)
            HandleText(item.text);
        else if (J.hosting || J.joined)
            content::OnPacket(item);
    }
}

// The lobby's address (a URL or a bare host), as typed or saved.
static std::string LobbyUrl()
{
    char buf[512];
    if (J.coopMode)
    {
        const char* pCoopEnv = getenv("OPENJKDF2_COOP_RELAY");
        if (pCoopEnv && pCoopEnv[0])
            return pCoopEnv;
        if (J.coopLobbyW[0])
        {
            stdString_WcharToChar(buf, J.coopLobbyW, sizeof(buf) - 1);
            buf[sizeof(buf) - 1] = 0;
            std::string url = buf;
            while (!url.empty() && url.back() == ' ')
                url.pop_back();
            while (!url.empty() && url[0] == ' ')
                url.erase(0, 1);
            if (!url.empty())
                return url;
        }
    }
    const char* pEnv = getenv("OPENJKDF2_JKZONE");
    if (pEnv && pEnv[0])
        return pEnv;
    stdString_WcharToChar(buf, J.lobbyW[0] ? J.lobbyW : kDefaultLobby, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    std::string url = buf;
    while (!url.empty() && url.back() == ' ')
        url.pop_back();
    while (!url.empty() && url[0] == ' ')
        url.erase(0, 1);
    return url.empty() ? std::string("jediknight.zone") : url;
}

static void ClearRoomList()
{
    J.numListed = J.numShown = 0;
    J.listAsked = J.listReceived = J.listGaveUp = J.listDropped = false;
    J.listUnshown = false;
    if (stdComm_JKZone_bActive)
        dplay_dword_55D618 = 0;
}

// Net::Disconnect requests closure on the network thread. Reconnecting
// immediately can cancel that request and send a join to the previous lobby.
static bool ConfigureLobby()
{
    Net& net = Net::Get();
    const std::string url = LobbyUrl();
    if (url != net.Url() || J.coopMode != net.CoopChannel())
    {
        ClearRoomList();
        J.pendingRoom = -1;
        net.Disconnect();
        net.SetUrl(url);
        net.SetCoopChannel(J.coopMode);
        J.closingLobby = true;
    }
    if (J.closingLobby)
    {
        if (net.State() != NET_CLOSED)
            return false;
        net.ClearInbound();
        J.closingLobby = false;
    }
    return true;
}

static void SetPresence()
{
    Net::Get().SetPresence(!!Main_bMotsCompat, Utf16ToUtf8((const uint16_t*)jkPlayer_playerShortName, 32));
}

static bool EnsureOpen(int timeoutMs)
{
    Net& net = Net::Get();
    const uint32_t started = stdPlatform_GetTimeMsec();
    while (!ConfigureLobby())
    {
        if (stdPlatform_GetTimeMsec() - started >= (uint32_t)timeoutMs)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    SetPresence();
    net.Connect();
    const uint32_t elapsed = stdPlatform_GetTimeMsec() - started;
    if (elapsed < (uint32_t)timeoutMs && net.WaitOpen(timeoutMs - (int)elapsed))
        return true;
    Logf("JKZone: can't reach the lobby at %s: %s", net.Url().c_str(), net.LastError().c_str());
    return false;
}

// A download the join waits on (a level or a mod from the host): on the
// loading screen, with the window kept alive.
static bool s_loadingShown = false;

static void UiProgress(const char* pWhat, uint64_t done, uint64_t total)
{
    if (!s_loadingShown)
    {
        static char16_t title[160];
        char buf[160];
        snprintf(buf, sizeof(buf), "Getting %s from the host...", pWhat);
        stdString_CharToWchar(title, buf, 159);
        title[159] = 0;
        static char empty[2] = "";
        jkGuiTitle_ShowLoading(empty, title);
        s_loadingShown = true;
    }
    jkGuiTitle_WorldLoadCallback(total ? (flex_t)((double)done * 100.0 / (double)total) : (flex_t)0);
}

// After a download: give back what jkGuiTitle_ShowLoading took, the GUI's
// window handler and the load progress callback, as the end of
// jkGuiTitle_LoadingFinalize does. Kept, the handler painted the GUI in the
// middle of the game, with no menu to paint, at the first WM_PAINT.
static void UiProgressDone()
{
    if (!s_loadingShown)
        return;
    s_loadingShown = false;
    sithWorld_SetLoadProgressCallback(NULL);
    jkGuiRend_sub_50FDB0();
}

static bool UiPump()
{
    Window_MessageLoop();
    return !g_should_exit;
}

// ---------------------------------------------------------------------------
// The browser build's netstats.js frames, which other games' Hit what you
// see needs from this one: clock pings, answered at once, and receipts for
// the hits on this game's player (stdComm_JKZone_SendReceipt). Each starts
// like a game packet, idFrom and idTo (u32), then 'J' 'N' and two zero
// bytes, which an engine reads as message 0x4E4A, past DSS_MAX, without a
// resend id, so engines without it ignore them. Then a type byte, a version
// byte (1) and two zero bytes:
//   PING     seq u32, sent f64
//   PONG     seq u32, sent f64 (the ping's), got f64 (the other game's clock)
//   RECEIPT  kind u8, outcome u8, flags u8, why u8, damage f32, at f64,
//            attack u32, distance f32
// This game pings only the players whose clocks Hit what you see asks for
// (stdComm_JKZone_SyncClock): every second for 10 s, then every 5 s, and
// gives their clock less this one's from the ping with the shortest round
// trip of the last 16, the way NTP picks (netstats.js's sync and
// clockOffset).

#define JKZONE_NS_HEADER (16)
#define JKZONE_NS_VERSION (1)
#define JKZONE_NS_PING (1)
#define JKZONE_NS_PONG (2)
#define JKZONE_NS_RECEIPT (3)
#define JKZONE_SYNC_FIRST_MS (10000.0)
#define JKZONE_SYNC_FIRST_PING_MS (1000.0)
#define JKZONE_SYNC_PING_MS (5000.0)
#define JKZONE_SYNC_SAMPLES (16)
#define JKZONE_SYNC_PINGS (40)


static bool IsNsFrame(const std::string& b)
{
    return b.size() >= JKZONE_NS_HEADER && b[8] == 'J' && b[9] == 'N' && b[10] == 0 && b[11] == 0;
}

static uint32_t MyNetId()
{
    return stdComm_bIsServer ? 1u : J.id;
}

static void SendNs(int to, uint8_t type, const uint8_t* pBody, size_t bodyLen)
{
    uint8_t f[JKZONE_NS_HEADER + 32];
    if (bodyLen > sizeof(f) - JKZONE_NS_HEADER || to <= 0)
        return;
    uint32_t from = MyNetId(), idTo = (uint32_t)to;
    memcpy(f, &from, 4);
    memcpy(f + 4, &idTo, 4);
    f[8] = 'J';
    f[9] = 'N';
    f[10] = f[11] = 0;
    f[12] = type;
    f[13] = JKZONE_NS_VERSION;
    f[14] = f[15] = 0;
    memcpy(f + JKZONE_NS_HEADER, pBody, bodyLen);
    Net::Get().SendPacket(f, JKZONE_NS_HEADER + bodyLen, idTo, false);
}

static void TakeNs(uint32_t idFrom, const std::string& b)
{
    if ((uint8_t)b[13] != JKZONE_NS_VERSION)
        return;
    const uint8_t* d = (const uint8_t*)b.data();
    uint8_t type = d[12];
    if (type == JKZONE_NS_PING && b.size() >= JKZONE_NS_HEADER + 12)
    {
        // Answered at once, with this game's clock.
        uint8_t body[20];
        memcpy(body, d + 16, 12);
        double got = NowMsPrecise();
        memcpy(body + 12, &got, 8);
        SendNs((int)idFrom, JKZONE_NS_PONG, body, sizeof(body));
    }
    else if (type == JKZONE_NS_PONG && b.size() >= JKZONE_NS_HEADER + 20)
    {
        auto it = s_clocks.find((int)idFrom);
        if (it == s_clocks.end() || !it->second.since)
            return;
        ClockSync& c = it->second;
        uint32_t seq;
        double sent, got;
        memcpy(&seq, d + 16, 4);
        memcpy(&sent, d + 20, 8);
        memcpy(&got, d + 28, 8);
        auto ping = std::find_if(c.sent.begin(), c.sent.end(), [&](const std::pair<uint32_t, double>& p) { return p.first == seq; });
        if (ping == c.sent.end() || ping->second != sent)
            return;
        c.sent.erase(ping);
        double now = NowMsPrecise();
        // Their clock less ours, the way NTP reckons it.
        c.samples.emplace_back(now - sent, got - (sent + now) / 2.0);
        while (c.samples.size() > JKZONE_SYNC_SAMPLES)
            c.samples.pop_front();
    }
    // RECEIPT: for the browser build's hit ledger, which this build doesn't
    // keep.
}

static void ClockTick()
{
    double now = NowMsPrecise();
    for (auto& it : s_clocks)
    {
        ClockSync& c = it.second;
        if (!c.since || now < c.nextAt)
            continue;
        c.nextAt = now + (now - c.since < JKZONE_SYNC_FIRST_MS ? JKZONE_SYNC_FIRST_PING_MS : JKZONE_SYNC_PING_MS);
        uint8_t body[12];
        uint32_t seq = ++c.seq;
        memcpy(body, &seq, 4);
        memcpy(body + 4, &now, 8);
        c.sent.emplace_back(seq, now);
        while (c.sent.size() > JKZONE_SYNC_PINGS)
            c.sent.pop_front();
        SendNs(it.first, JKZONE_NS_PING, body, sizeof(body));
    }
}

// ---------------------------------------------------------------------------

extern "C" {

void stdComm_JKZone_ResetClients()
{
    DirectPlay_numPlayers = 32;
    for (int i = 0; i < 32; i++)
    {
        DirectPlay_aPlayers[i].dpId = i + 1;
        jk_snwprintf(DirectPlay_aPlayers[i].waName, 32, u"asdf");
    }
    if (stdComm_bIsServer)
        stdComm_dplayIdSelf = 1;
    else
        stdComm_dplayIdSelf = (int)J.id;
}

void stdComm_JKZone_Startup()
{
    // After Valve GNS (jkGuiMultiplayer_aConnections[0]).
    if (jkGuiMultiplayer_numConnections < STDCOMM_JKZONE_CONNECTION + 1)
        jkGuiMultiplayer_numConnections = STDCOMM_JKZONE_CONNECTION + 1;
    jk_snwprintf(jkGuiMultiplayer_aConnections[STDCOMM_JKZONE_CONNECTION].name, 0x80, u"JK Zone (jediknight.zone)");

    if (!J.started)
    {
        J.started = true;
        wuRegistry_GetWString((LPCSTR)"jkzoneLobby", J.lobbyW, 256, kDefaultLobby);
        wuRegistry_GetWString((LPCSTR)"jkzoneCoopLobby", J.coopLobbyW, 256, kDefaultLobby);
        Net& net = Net::Get();
        net.SetNetcode(STDCOMM_JKZONE_NETCODE);
        std::string ua = std::string("OpenJKDF2-MotS-Fixes/") + openjkdf2_aReleaseVersion + " (JK Zone; " + openjkdf2_aReleaseCommitShort + ")";
        net.SetUserAgent(ua);
        std::string caPem;
#ifndef PLATFORM_NO_CACERT_BLOB
        char* pCa = stdEmbeddedRes_Load("ssl/cacert.pem", NULL);
        if (pCa)
        {
            caPem = pCa;
            net.SetCaBundle(pCa);
            free(pCa);
        }
#endif
        content::SetHttpConfig(caPem, ua);
        net.SetVerbose(!!Main_bVerboseNetworking);
        const char* pDirect = getenv("OPENJKDF2_JKZONE_DIRECT");
        net.SetDirectLinks(!(pDirect && !strcmp(pDirect, "0")));
        content::Startup();
        content::SetUi(UiProgress, UiPump);
    }
    stdComm_JKZone_bActive = 0;
    ResetSession();
}

void stdComm_JKZone_Shutdown()
{
    if (!J.started)
        return;
    Net::Get().Shutdown();
    content::Shutdown();
    J.started = false;
}

void stdComm_JKZone_SetLobby(const char16_t* pwUrl)
{
    if (!pwUrl)
        return;
    stdString_SafeWStrCopy(J.lobbyW, pwUrl, 256);
    wuRegistry_SetWString((LPCSTR)"jkzoneLobby", J.lobbyW);
    ConfigureLobby();
}

void stdComm_JKZone_GetLobby(char16_t* pwOut, int maxChars)
{
    stdString_SafeWStrCopy(pwOut, J.lobbyW[0] ? J.lobbyW : kDefaultLobby, maxChars);
}

void stdComm_JKZone_SetCoopMode(int bCoop)
{
    bool want = !!bCoop;
    if (J.coopMode == want)
        return;
    J.coopMode = want;
    ConfigureLobby();
}

int stdComm_JKZone_IsCoopMode(void)
{
    return J.coopMode ? 1 : 0;
}

void stdComm_JKZone_SetCoopLobby(const char16_t* pwUrl)
{
    if (!pwUrl)
        return;
    stdString_SafeWStrCopy(J.coopLobbyW, pwUrl, 256);
    wuRegistry_SetWString((LPCSTR)"jkzoneCoopLobby", J.coopLobbyW);
    if (J.coopMode)
        ConfigureLobby();
}

void stdComm_JKZone_GetCoopLobby(char16_t* pwOut, int maxChars)
{
    stdString_SafeWStrCopy(pwOut, J.coopLobbyW[0] ? J.coopLobbyW : kDefaultLobby, maxChars);
}

int stdComm_JKZone_IsCampaign(int idx)
{
    return idx >= 0 && idx < J.numShown && J.shownHasCoop[idx];
}

int stdComm_JKZone_GetEntryCoopMeta(int idx, struct jkCoopSessionConfig* pOut)
{
    if (!pOut || !stdComm_JKZone_IsCampaign(idx) ||
        !CampaignRoom(jkGuiMultiplayer_aEntries[idx], J.shownCoop[idx], !!Main_bMotsCompat))
        return 0;
    *pOut = J.shownCoop[idx];
    return 1;
}

int stdComm_JKZone_GetJoinedCoopMeta(struct jkCoopSessionConfig* pOut)
{
    if (!pOut || !J.joinedHasCoop)
        return 0;
    *pOut = J.joinedCoop;
    return 1;
}

#ifdef OPENJKDF2_AGENT_HOOKS
int stdComm_JKZone_RoomId(void)
{
    return (J.hosting || J.joined) ? J.room : -1;
}

int stdComm_JKZone_AgentReady(void)
{
    Net& net = Net::Get();
    if (!stdComm_JKZone_bActive || net.DirectLinksWanted() ||
        LobbyUrl() != "wss://jediknight.zone/relay" || !EnsureOpen(JKZONE_CONNECT_MS))
        return 0;
    // The lobby announces capabilities after the WebSocket opens. Never
    // advertise a test room before the relay promises to check passwords.
    const uint32_t start = stdPlatform_GetTimeMsec();
    while (net.State() == NET_OPEN && !net.LobbyCan("pw") &&
           stdPlatform_GetTimeMsec() - start < JKZONE_REPLY_MS)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return net.State() == NET_OPEN && net.LobbyCan("pw");
}
#endif

int stdComm_JKZone_OpenConnection()
{
    stdComm_dword_8321DC = 1;
    // The address box holds the lobby while this connection is picked.
    if (J.coopMode)
        stdComm_JKZone_GetCoopLobby(jkGuiMultiplayer_ipText, 256);
    else
        stdComm_JKZone_GetLobby(jkGuiMultiplayer_ipText, 256);
    ClearRoomList();
    if (ConfigureLobby())
    {
        SetPresence();
        Net::Get().Connect();
    }
    return 0;
}

void stdComm_JKZone_CloseConnection()
{
    ClearRoomList();
    // The address box is Valve GNS's again.
    wuRegistry_GetWString((LPCSTR)"lastConnectedHost", jkGuiMultiplayer_ipText, 256, u"127.0.0.1");
    if (stdComm_dword_8321DC)
    {
        if (stdComm_dword_8321E0)
        {
            stdComm_JKZone_Close();
            stdComm_dword_8321E0 = 0;
            stdComm_bIsServer = 0;
            stdComm_dplayIdSelf = 0;
        }
        stdComm_dword_8321DC = 0;
    }
    // Back to the menus: the socket stays for the live counts.
}

void stdComm_JKZone_Idle()
{
    if (!J.started)
        return;
    if (J.closingLobby)
    {
        if (!stdComm_JKZone_bActive || !ConfigureLobby())
            return;
        Net::Get().Connect();
    }
    SetPresence();
}

int stdComm_JKZone_EnumSessions2()
{
    // The join screen is done with the list it asked for.
    if (J.listAsked)
        J.listDropped = true;
    J.listAsked = false;
    return 0;
}

// Keep every column aligned with the real provider index. Multiplayer
// can filter its mixed list by mapping visible rows to those indices.
static void ShowList()
{
    int n = J.numListed;
    if (Net::Get().State() != NET_OPEN)
        n = J.numListed = 0;

    memset(jkGuiMultiplayer_aEntries, 0, sizeof(jkMultiEntry) * 32);
    int shown = 0;
    for (int i = 0; i < n && shown < JKZONE_MAX_LISTED; i++)
    {
        jkGuiMultiplayer_aEntries[shown] = J.listEntries[i];
        J.shownRooms[shown] = J.listRooms[i];
        J.shownTails[shown] = J.listTails[i];
        J.shownHits[shown] = J.listHits[i];
        J.shownPw[shown] = J.listPw[i];
        J.shownHasCoop[shown] = J.listHasCoop[i];
        J.shownCoop[shown] = J.listCoop[i];
        J.shownIsDemo[shown] = J.listIsDemo[i];
        // Back from restarting into this game's mod: select it again.
        if (J.shownRooms[shown] == J.pendingRoom)
        {
            jkGui_guid_556040 = jkGuiMultiplayer_aEntries[shown].guidInstance;
            J.pendingRoom = -1;
        }
        shown++;
    }
    J.numShown = shown;
    dplay_dword_55D618 = shown;
    J.listUnshown = false;
}

int stdComm_JKZone_EnumSessions()
{
    stdComm_JKZone_ResetClients();

    // Ask again soon instead of every 5 seconds.
    jkGuiMultiplayer_dword_5564E8 -= 3000;

    Net& net = Net::Get();
    if (!ConfigureLobby())
        return 0;

    J.listAsked = false;
    if (net.State() != NET_OPEN)
    {
        // Don't hold the menu up for a connect; the next poll picks it up.
        SetPresence();
        net.Connect();
    }
    else
    {
        if (J.listDropped)
            PumpControl();
        J.listDropped = false;
        bool wantDemo = !!stdComm_JKZone_IsDemoMode();
        if (J.listMots != !!Main_bMotsCompat || J.listCoopMode != J.coopMode || J.listDemo != wantDemo)
        {
            ClearRoomList();
        }
        J.listMots = !!Main_bMotsCompat;
        J.listCoopMode = J.coopMode;
        J.listDemo = wantDemo;

        // Both screens use the game's shared list. Only the Co-op shortcut
        // asks for an isolated list when the relay advertises one.
        J.listReceived = false;
        if (J.coopMode && net.LobbyCan("coop"))
            net.SendText(Main_bMotsCompat ? "list mots-coop" : "list jk1-coop");
        else
            net.SendText(Main_bMotsCompat ? "list mots" : "list jk1");
        PumpControl();
        if (!J.listReceived && net.State() == NET_OPEN)
        {
            J.listAsked = true;
            J.listGaveUp = false;
            J.listAskedAt = stdPlatform_GetTimeMsec();
            return 0;
        }
    }

    ShowList();
    return 0;
}

int stdComm_JKZone_ListReady()
{
    if (!J.listAsked)
        return 0;
    PumpControl();
    if (!J.listReceived && Net::Get().State() == NET_OPEN)
    {
        if (J.listGaveUp || stdPlatform_GetTimeMsec() - J.listAskedAt < JKZONE_LIST_MS)
            return 0;
        J.listGaveUp = true;
        if (!J.listUnshown && J.numShown > 0 && dplay_dword_55D618 == J.numShown)
            return 0;
        ShowList();
        return 1;
    }
    J.listAsked = false;
    ShowList();
    return 1;
}

int stdComm_JKZone_Open(int idx, char16_t* pwPassword)
{
    stdComm_JKZone_EnumSessions2();
    J.joinErrorText.clear();

    // Room IDs belong to one endpoint and game. The shortcut only admits
    // campaigns, while Multiplayer can join either mode on this same socket.
    if (!ConfigureLobby() || idx < 0 || idx >= J.numShown ||
        J.listMots != !!Main_bMotsCompat || J.listCoopMode != J.coopMode ||
        J.listDemo != !!stdComm_JKZone_IsDemoMode())
        return 0x80004005;
    const int room = J.shownRooms[idx];
    const jkMultiEntry& listed = jkGuiMultiplayer_aEntries[idx];
    const bool expectedCoop = J.shownHasCoop[idx];
    const int listedFlag = listed.multiModeFlags & MULTIMODEFLAG_COOP;
    if ((J.coopMode && !expectedCoop) ||
        (expectedCoop && !CampaignRoom(listed, J.shownCoop[idx], !!Main_bMotsCompat)))
        return STDCOMM_JKZONE_COOP_VERSION;
    if (listed.sessionFlags & SESSIONFLAG_20)
        return 0x80004005;
    const bool sendPassword = J.shownPw[idx] && (listed.sessionFlags & SESSIONFLAG_PASSWORD);

    if (!EnsureOpen(JKZONE_CONNECT_MS) || idx >= J.numShown || J.shownRooms[idx] != room)
        return 0x80004005;

    stdComm_dword_8321E8 = 0;
    // A refusal or a stale listing must not mark the session as joined.
    stdComm_dword_8321E0 = 0;
    stdComm_dplayIdSelf = 0;
    stdComm_bIsServer = 0;
    ResetSession();
    Net& net = Net::Get();
    net.BeginSession(false);
    J.joining = true;

    // A lobby that checks passwords gets the one typed, as the hex of its
    // UTF-16LE units, for a game it listed with the password box.
    std::string joinLine = "join " + std::to_string(room);
    if (sendPassword && pwPassword && pwPassword[0])
    {
        std::string pwHex;
        int n = 0;
        for (; n < 31 && pwPassword[n]; n++)
        {
            uint16_t u = (uint16_t)pwPassword[n];
            uint8_t le[2] = {(uint8_t)(u & 0xFF), (uint8_t)(u >> 8)};
            pwHex += ToHex(le, 2);
        }
        joinLine += " " + pwHex;
    }
    net.SendText(joinLine);

    uint32_t until = stdPlatform_GetTimeMsec() + JKZONE_REPLY_MS;
    while (!J.joined && !J.joinError && stdPlatform_GetTimeMsec() < until)
    {
        PumpControl();
        if (net.State() != NET_OPEN)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (!J.joined)
    {
        int err = J.joinError;
        net.SendText("leave");
        ResetSession();
        if (err == JOINERR_NEWER)
            return STDCOMM_JKZONE_NEWER;
        if (err == JOINERR_OLDER)
            return STDCOMM_JKZONE_OLDER;
        if (err == JOINERR_PASSWORD)
            return 0x88770154; // GUINET_WRONGPASSWORD
        if (err == JOINERR_PASSWORD_WAIT)
            return STDCOMM_JKZONE_PASSWORD_WAIT;
        return (err == JOINERR_FULL) ? 0x8877014A : 0x80004005; // GUINET_GAMEFULL / GUINET_NOGAMECONNECT
    }

    // A room can change between the listing and the welcome. Do not
    // start content transfer or change gameplay settings on a mismatch.
    const bool isCoop = J.joinedHasCoop;
    if (content::IsDemoEpisode(J.storedEntryEnum.episodeGobName) != J.shownIsDemo[idx])
    {
        Logf("JKZone: room %d changed demo mode.", room);
        net.SendText("leave");
        ResetSession();
        return 0x80004005;
    }
    if (isCoop != expectedCoop || (J.storedEntryEnum.multiModeFlags & MULTIMODEFLAG_COOP) != listedFlag ||
        (isCoop && !CampaignRoom(J.storedEntryEnum, J.joinedCoop, !!Main_bMotsCompat)))
    {
        Logf("JKZone: room %d changed mode or has incompatible Co-op settings.", room);
        net.SendText("leave");
        ResetSession();
        return STDCOMM_JKZONE_COOP_VERSION;
    }

    if (J.storedEntryEnum.sessionFlags & SESSIONFLAG_20)
    {
        net.SendText("leave");
        ResetSession();
        return 0x80004005;
    }

    // The host has no player slot for us: told now, before the level loads.
    if (J.storedEntryEnum.maxPlayers > 0 && J.storedEntryEnum.numPlayers >= J.storedEntryEnum.maxPlayers)
    {
        Logf("JKZone: room %d is full.", room);
        net.SendText("leave");
        ResetSession();
        return 0x8877014A; // GUINET_GAMEFULL
    }

    J.room = room;
    rtc::Begin(false, J.id);
    rtc::OfferHost();

    // The host's mod, then its level: on another mod the engine restarts
    // before any level matters; the direct link they can both come over is
    // starting up meanwhile.
    UiProgressDone();
    int ready = isCoop ? content::CampaignReady(J.joinErrorText)
                       : content::JoinReady(J.storedEntryEnum, J.storedTailEnum, J.room, J.joinErrorText);
    UiProgressDone();
    if (ready == content::CONTENT_RESTART)
    {
        J.pendingRoom = J.room;
        net.SendText("leave");
        ResetSession();
        return STDCOMM_JKZONE_RESTART;
    }
    if (ready != content::CONTENT_READY)
    {
        net.SendText("leave");
        ResetSession();
        return STDCOMM_JKZONE_NEEDS_CONTENT;
    }

    if (isCoop)
    {
        stdComm_JKZone_SetHitRules(STDCOMM_JKZONE_HITS_CLASSIC, STDCOMM_JKZONE_REACH_DEFAULT);
        sithMulti_SetCoopMode(1);
        jkCoop_ApplySessionConfig(&J.joinedCoop);
    }
    else
    {
        sithMulti_SetCoopMode(0);
        TakeEntryHits(&J.storedEntryEnum);
    }

    // The menu loads the map and tick rate from this slot. Commit the
    // validated welcome only after the host's content is ready.
    stdComm_dword_8321E0 = 1;
    jkGuiMultiplayer_aEntries[idx] = J.storedEntryEnum;
    jkGuiMultiplayer_checksumSeed = J.storedEntryEnum.checksumSeed;
    sithMulti_multiModeFlags = J.storedEntryEnum.multiModeFlags;
    sithNet_MultiModeFlags = J.storedEntryEnum.multiModeFlags;
    stdComm_JKZone_ResetClients();
    return 0;
}

void stdComm_JKZone_Close()
{
    if (J.hosting || J.hostPending || J.joined || J.joining)
        Net::Get().SendText("leave");
    if (J.hosting)
        content::EndHosting();
    rtc::End();
    ResetSession();
}

void stdComm_JKZone_HostNextLevel(const char* pGob)
{
    if (J.hosting && stdComm_bIsServer && !sithMulti_IsCampaign() && pGob && pGob[0])
        content::HostNext(pGob);
}

void stdComm_JKZone_NextLevelNamed(const char* pGob)
{
    if (J.joined && !stdComm_bIsServer && !J.joinedHasCoop)
        content::NextNamed(pGob);
}

int stdComm_JKZone_NextLevelReady(const char* pGob, char16_t* pErr, int maxChars)
{
    if (sithMulti_IsCampaign())
        return 1; // the complete retail episode is installed on both sides
    // On host, the level is already local (except demo jk1mpdem, which we
    // verify/fetch so cross-episode playlists into Demo never fall back).
    if (stdComm_bIsServer)
    {
        if (pGob && content::IsDemoEpisode(pGob))
        {
            std::string err;
            UiProgressDone();
            bool ok = content::EnsureDemoEpisode(err);
            UiProgressDone();
            if (!ok)
            {
                if (pErr && maxChars > 0)
                    Utf8ToUtf16(err, (uint16_t*)pErr, (size_t)maxChars);
                return 0;
            }
        }
        return 1;
    }
    std::string err;
    UiProgressDone();
    bool ok = content::NextReady(pGob, err);
    UiProgressDone();
    if (!ok && pErr && maxChars > 0)
        Utf8ToUtf16(err, (uint16_t*)pErr, (size_t)maxChars);
    return ok ? 1 : 0;
}

int stdComm_JKZone_IsDemoMode(void)
{
    if (Main_bMotsCompat)
        return 0;
    if (J.demoModeOverride >= 0)
        return J.demoModeOverride ? 1 : 0;
    if (Main_bJKZoneDemo)
        return 1;
    const char* pEnv = getenv("OPENJKDF2_JKZONE_DEMO");
    if (pEnv && pEnv[0] && strcmp(pEnv, "0") != 0 && __strcmpi(pEnv, "false") != 0 && __strcmpi(pEnv, "no") != 0 && __strcmpi(pEnv, "off") != 0)
        return 1;
    return 0;
}

void stdComm_JKZone_SetDemoMode(int bDemo)
{
    J.demoModeOverride = bDemo ? 1 : 0;
}

void stdComm_JKZone_DescribeLine(char* pOut, int maxLen)
{
    char hits[512];
    stdComm_JKZone_DescribeHits(hits, sizeof(hits));
    // With direct links off, the WebRTC library isn't loaded just to say so.
    std::string links = Net::Get().DirectLinksWanted() ? rtc::Describe() : "direct links off (OPENJKDF2_JKZONE_DIRECT=0)";
    std::string s = "links: " + links + "; transfers: " + xfer::Describe() + "; " + hits;
    snprintf(pOut, maxLen, "%s", s.c_str());
}

int stdComm_JKZone_OpenHost(jkMultiEntry* pEntry)
{
    J.storedEntry = *pEntry;
    jkPlayer_maxPlayers = pEntry->maxPlayers; // Hack?
    stdComm_bIsServer = 1;

    ResetSession();

    // The host's choice of hit rules, which its entry lists and every game in
    // its match plays by. PvE Co-op always forces Classic hit rules.
    const bool isCoop = (pEntry->multiModeFlags & MULTIMODEFLAG_COOP) != 0;
    if (isCoop)
    {
        jkCoopSessionConfig cfg;
        jkCoop_GetSessionConfig(&cfg);
        if (!CampaignRoom(*pEntry, cfg, !!Main_bMotsCompat) || content::CampaignReady(J.joinErrorText) != content::CONTENT_READY)
        {
            Logf("JKZone: campaigns require a local, unmodified JK1 or JKM episode.");
            stdComm_bIsServer = 0;
            return STDCOMM_JKZONE_NEEDS_CONTENT;
        }
        stdComm_JKZone_SetHitRules(STDCOMM_JKZONE_HITS_CLASSIC, STDCOMM_JKZONE_REACH_DEFAULT);
    }
    else
    {
        stdComm_JKZone_SetHitRules(stdComm_JKZone_bClassicHits ? STDCOMM_JKZONE_HITS_CLASSIC : STDCOMM_JKZONE_HITS_HWYS,
                                   stdComm_JKZone_hitReachMs);
    }

    // Only ordinary multiplayer allows an offline start. A co-op campaign
    // must wait for the lobby to confirm it actually opened the room.
    bool lobbyOpen = EnsureOpen(JKZONE_CONNECT_MS);

    // Hosting the free Demo episode from a retail install: verify/fetch
    // episode/jk1mpdem.gob (exact SHA-256) so we never fall back to JK1MP.gob.
    if (content::IsDemoEpisode(J.storedEntry.episodeGobName))
    {
        if (Main_bMotsCompat || isCoop)
        {
            Logf("JKZone: cannot host JK1 Demo episode in MotS or co-op mode.");
            stdComm_bIsServer = 0;
            return 0x80004005;
        }
        std::string demoErr;
        UiProgressDone();
        bool demoOk = content::EnsureDemoEpisode(demoErr);
        UiProgressDone();
        if (!demoOk)
        {
            Logf("JKZone: cannot host demo room: %s", demoErr.c_str());
            stdComm_bIsServer = 0;
            return 0x80004005;
        }
    }

    if (!lobbyOpen)
    {
        if (isCoop)
        {
            stdComm_bIsServer = 0;
            return 0x80004005;
        }
        Logf("JKZone: no lobby reachable, hosting offline.");
        return 0;
    }

    Net& net = Net::Get();
    net.BeginSession(true);
    J.hostPending = true;
    J.pendingRoom = -1;
    // sithMulti_CreatePlayer commits the campaign flags only after we return.
    if (!isCoop)
        J.storedEntry.multiModeFlags = sithMulti_multiModeFlags;
    J.hostTail = isCoop ? "" : content::HostModTail();
    SendEntry("host", -1, &J.storedEntry);

    uint32_t until = stdPlatform_GetTimeMsec() + JKZONE_REPLY_MS;
    while (J.hostPending && stdPlatform_GetTimeMsec() < until)
    {
        PumpControl();
        if (net.State() != NET_OPEN)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (!J.hosting)
    {
        if (isCoop)
        {
            Logf("JKZone: the lobby didn't confirm the co-op room.");
            stdComm_JKZone_Close(); // Leave a pending room even if its reply was late.
            stdComm_bIsServer = 0;
            return 0x80004005;
        }
        Logf("JKZone: the lobby didn't open a room, hosting offline.");
        J.hostPending = false;
        net.EndSession();
    }
    else
    {
        rtc::Begin(true, 1);
        if (!isCoop)
            content::BeginHosting(J.storedEntry.episodeGobName);
    }
    return 0;
}

int stdComm_JKZone_GetSession_passwordidk(jkMultiEntry* pEntry)
{
    J.storedEntry = *pEntry;
    jkPlayer_maxPlayers = pEntry->maxPlayers; // Hack?
    return 1;
}

void stdComm_JKZone_SetSessionDesc(const char* pJklFname, DWORD maxPlayers)
{
    const char* pJkl = (pJklFname && pJklFname[0]) ? pJklFname : jkMain_aLevelJklFname;
    stdString_SafeStrCopy(J.storedEntry.mapJklFname, pJkl, sizeof(J.storedEntry.mapJklFname));
    bool episodeChanged = false;
    if (jkRes_episodeGobName[0])
    {
        episodeChanged = __strcmpi(J.storedEntry.episodeGobName, jkRes_episodeGobName) != 0;
        stdString_SafeStrCopy(J.storedEntry.episodeGobName, jkRes_episodeGobName, sizeof(J.storedEntry.episodeGobName));
    }
    // jkMain passes the smaller of the host's limit and the level's player
    // starts; with shared starts (sithThing_AddSharedStarts) that's the
    // host's limit unless the level has none.
    if (maxPlayers > 0 && maxPlayers <= JKPLAYER_NUM_INFOS)
        J.storedEntry.maxPlayers = maxPlayers;
    if (J.hosting && episodeChanged && !(J.storedEntry.multiModeFlags & MULTIMODEFLAG_COOP))
    {
        content::HostMap(J.storedEntry.episodeGobName);
    }
    UpdateLobby();
}

BOOL stdComm_JKZone_SetSessionFlagidk(int bJoinable)
{
    return 1;
}

DPID stdComm_JKZone_CreatePlayer(char16_t* pwName)
{
    return 1;
}

void stdComm_JKZone_EnumPlayers()
{
    stdComm_JKZone_ResetClients();
}

int stdComm_JKZone_IdkSessionDesc(jkMultiEntry* pEntry)
{
    return 1;
}

// In a game, notes when the lobby goes and when it's back. The network side
// reconnects and takes our seat back; game packets keep going over the direct
// links meanwhile.
static void WatchRelay()
{
    if (!J.joined && !J.hosting)
        return;
    if (Net::Get().State() == NET_OPEN)
    {
        if (J.relayLostAt)
            Logf("JKZone: the lobby is back after %u ms.", stdPlatform_GetTimeMsec() - J.relayLostAt);
        J.relayLostAt = 0;
        return;
    }
    if (!J.relayLostAt)
    {
        J.relayLostAt = stdPlatform_GetTimeMsec();
        if (!J.relayLostAt)
            J.relayLostAt = 1;
        if (stdComm_bIsServer)
            Logf("JKZone: lost contact with the lobby. Still hosting, reconnecting.");
        else if (Net::Get().DirectOpen(1))
            Logf("JKZone: lost contact with the lobby. Still playing over the direct link to the host, reconnecting.");
        else
            Logf("JKZone: lost contact with the lobby, and there's no direct link to the host. Reconnecting.");
    }
}

// Why a joiner gives up on the host now, or NULL to keep playing. While the
// direct link to the host is up, the host is still there whatever the lobby
// says; sithMulti_CheckPlayers still ends a match whose host goes quiet.
static const char* HostGoneReason()
{
    if (stdComm_bIsServer || !J.joined || Net::Get().DirectOpen(1))
        return NULL;
    if (J.hostLeft)
        return "the lobby says the host left";
    if (J.seatLost)
        return "the lobby wouldn't take this player back into the room, and there's no direct link to the host";
    if (J.relayLostAt && stdPlatform_GetTimeMsec() - J.relayLostAt >= JKZONE_LOBBY_GRACE_MS)
        return "lost contact with the lobby, and there's no direct link to the host";
    return NULL;
}

int stdComm_JKZone_Receive(int* pIdOut, int* pMsgIdOut, int* pLenOut)
{
    int maxLen = *pLenOut;
    *pIdOut = 0;
    *pLenOut = 0;

    stdComm_JKZone_ResetClients();
    WatchRelay();
    if (stdComm_bIsServer)
    {
        CheckLeftPending();
        content::HostFrame();
    }
    J.recvHasSeq = false;
    J.recvSeq = 0;
    if (J.hosting || J.joined)
        ClockTick();

    Net& net = Net::Get();
    for (;;)
    {
        if (stdComm_bIsServer && !J.disconnected.empty())
        {
            *pIdOut = J.disconnected.front();
            J.disconnected.pop_front();
            return 2;
        }

        const char* pHostGone = HostGoneReason();
        if (pHostGone)
        {
            Logf("JKZone: leaving the game: %s.", pHostGone);
            J.hostLeft = false;
            J.joined = false;
            *pIdOut = 1;
            return 2;
        }

        InItem item;
        if (!net.PopInbound(item))
            break;
        if (item.isText)
        {
            HandleText(item.text);
            continue;
        }
        if (!J.hosting && !J.joined)
            continue;
        // Map and mod transfer frames, and anything else of the transport's.
        if (content::OnPacket(item))
            continue;

        const std::string& b = item.packet;
        if (b.size() < 8)
            continue;
        uint32_t idFrom, idTo;
        memcpy(&idFrom, b.data(), 4);
        memcpy(&idTo, b.data() + 4, 4);

        // Not meant for us.
        if (idTo && idTo != (stdComm_bIsServer ? 1u : J.id))
            continue;

        // Clock pings and receipts: not the engine's.
        if (IsNsFrame(b))
        {
            TakeNs(idFrom, b);
            continue;
        }

        // The packet the engine handles next, and whether it came on a fast
        // lane, which Hit what you see's claims say (stdComm_JKZone_RecvSeq).
        J.recvHasSeq = item.hasSeq;
        J.recvSeq = item.seq;

        int outsize = maxLen;
        if (outsize > (int)b.size() - 8)
            outsize = (int)b.size() - 8;
        memcpy(pMsgIdOut, b.data() + 8, outsize);
        *pIdOut = (int)idFrom;
        *pLenOut = outsize;
        content::NoteReceived(item);
        return 0;
    }
    return -1;
}

// This player's own position update, which sithMulti_CheckPlayers sends to
// each player about 50 times a second: DSS_THINGPOS for its own thing
// without a resend id, 52 or 64 bytes (a player's has the head pitch), or 60
// or 72 with its time (Hit what you see's motion).
static bool IsOwnPosition(const void* pData, uint32_t size)
{
    const uint8_t* p = (const uint8_t*)pData;
    if (size != 4 + 52 && size != 4 + 64 && size != 4 + 60 && size != 4 + 72)
        return false;
    uint16_t type, msgId;
    memcpy(&type, p, 2);
    memcpy(&msgId, p + 2, 2);
    if (type != DSS_THINGPOS || msgId != 0)
        return false;
    int32_t guid;
    memcpy(&guid, p + 4, 4);
    return sithPlayer_g_pLocalPlayerThing && (uint32_t)guid == (uint32_t)sithPlayer_g_pLocalPlayerThing->guid;
}

BOOL stdComm_JKZone_Send(DPID idFrom, DPID idTo, void* lpData, DWORD dwDataSize)
{
    // A keyframe's messages go to the room's feed, never to the network
    // (stdComm_JKZone_FeedFrame).
    if (idTo == JKZONE_FEED_KEY_ID)
    {
        if (J.keyframing)
            feed::KeyPacket(lpData, (size_t)dwDataSize);
        return 1;
    }

    stdComm_JKZone_ResetClients();

    if (!J.hosting && !J.joined)
        return stdComm_bIsServer ? 1 : 0;

    // A host's sends to everyone include itself (slot 0); it has no link to
    // itself, and the lobby would drop them but count each one.
    if (stdComm_bIsServer && (idTo == 0 || idTo == 1))
        return 1;

    if (dwDataSize > JKZONE_MAX_PACKET - 8)
        dwDataSize = JKZONE_MAX_PACKET - 8;
    uint32_t from = (uint32_t)idFrom, to = (uint32_t)idTo;
    memcpy(&J.sendBuf[0], &from, 4);
    memcpy(&J.sendBuf[4], &to, 4);
    memcpy(&J.sendBuf[8], lpData, dwDataSize);

    JKZ_VERBOSE("JKZone: sent %x bytes to %x (%s)", dwDataSize + 8, idTo, sithDSS_IdToStr(*(uint16_t*)lpData & 0xFF));

    bool ok = Net::Get().SendPacket(J.sendBuf, dwDataSize + 8, to, IsOwnPosition(lpData, dwDataSize));
    // A host reports success even with nobody to send to, like GNSServer::Send.
    if (stdComm_bIsServer)
        return 1;
    return ok ? 1 : 0;
}

// The host's wait after each thing of the level that it sends a joiner (stdComm_GNS_JoinerIntervalMs).
int stdComm_JKZone_JoinerIntervalMs(int id)
{
    if (Net::Get().DirectOpen((uint32_t)id) && rtc::Backlog((uint32_t)id) <= 16384)
        return 8;
    return MULTI_BIG_UPDATE_INTERVAL_MS;
}

void stdComm_JKZone_FeedCopy(const void* pData, uint32_t size)
{
    if (!stdComm_JKZone_bActive || (!J.hosting && !J.joined) || !pData || !size)
        return;
    if (!feed::IsOpen())
        return;
    // Own-player position updates get an 8-byte MotionFeedTail so browser
    // spectators smooth player motion on the sender's physics timeline.
    if ((size == 4 + 52 || size == 4 + 64) && IsOwnPosition(pData, size))
    {
        uint8_t buf[4 + 64 + 8];
        memcpy(buf, pData, size);
        if (stdComm_JKZone_MotionFeedTail(buf + size))
        {
            feed::CopyPacket(buf, (size_t)size + 8);
            return;
        }
    }
    feed::CopyPacket(pData, (size_t)size);
}

void stdComm_JKZone_FeedFrame()
{
    if (!stdComm_JKZone_bActive || !J.hosting || !stdComm_bIsServer || !sithWorld_g_pCurrentWorld)
        return;

    // Spectators' messages ("<name> (watching): <text>") injected into match
    // chat locally and broadcast to all players (and back to the feed).
    std::string said;
    while (feed::TakeSay(said))
    {
        if (said.empty())
            continue;
        if (said.size() > 126)
            said.resize(126);
        static char16_t saidWStr[256];
        jk_snwprintf(saidWStr, 256, u"%S", said.c_str());
        Logf("JKZone: feed say: %s", said.c_str());
        sithConsole_AlertSound();
        sithConsole_PrintWString(saidWStr);
        sithMulti_SendChat(said.c_str(), -1, -1);
    }

    char level[176];
    snprintf(level, sizeof(level), "%s/%s", jkRes_episodeGobName, jkMain_aLevelJklFname);
    if (!feed::KeyWanted(strcmp(level, J.feedKeyLevel) != 0))
        return;
    stdString_SafeStrCopy(J.feedKeyLevel, level, sizeof(J.feedKeyLevel));

    feed::KeyHeaderInfo hdr;
    hdr.mots = !!Main_bMotsCompat;
    hdr.episode = jkRes_episodeGobName;
    hdr.map = jkMain_aLevelJklFname;
    hdr.gameMs = (uint32_t)sithTime_g_msecGameTime;
    hdr.modeFlags = (int)sithNet_MultiModeFlags;
    hdr.checksum = (uint32_t)sithNet_checksum;
    hdr.tail = J.hostTail;
    hdr.sha = xfer::HostedMapSha(jkRes_episodeGobName, Main_bMotsCompat ? "goo" : "gob");

    feed::KeyBegin(hdr);
    J.keyframing = true;
    sithMulti_FeedKeyframe(JKZONE_FEED_KEY_ID);
    J.keyframing = false;
    feed::KeyEnd();
}

// ---- First-person POV spectator feed ('J' 'P' = STDCOMM_JKZONE_POV_MSG) ----
// Matches tristamus' OpenJKDF2 web-mp stdComm_WSRelay.c wire layout byte for
// byte so browser spectators following a native player or bot in first person
// render its POV gun/saber, raise/fire/swing tracks, sway, HUD, and flashes.
// Sent strictly to the room's feed (feed::CopyPacket), never to other players.
#define JKZONE_POV_EVERY_MS       (2000u)
#define JKZONE_POV_STATE_EVERY_MS (500u)
#define JKZONE_POV_MIN_MS         (100u)
#define JKZONE_POV_STATE_LEN      (36)
#define JKZONE_POV_PAL_LEN        (52)
#define JKZONE_POV_TRACKS_MS      (500u)
#define JKZONE_POV_TRACK_LEN      (28)
#define JKZONE_POV_TRACKS_LEN     (8 + 4 * JKZONE_POV_TRACK_LEN)

static int16_t PovClampS16(int v)
{
    return (int16_t)(v < -32768 ? -32768 : (v > 32767 ? 32767 : v));
}

static void ResetPovSent()
{
    J.povHasSent = false;
    J.palHasSent = false;
    J.tracksHasSent = false;
}

static bool PovSending()
{
    if (!stdComm_JKZone_bActive || (!J.hosting && !J.joined))
        return false;
    if (!sithPlayer_g_pLocalPlayerThing || !sithPlayer_g_pLocalPlayer
        || playerThingIdx < 0 || playerThingIdx >= JKPLAYER_NUM_INFOS || playerThingIdx > 255)
        return false;
    if (!feed::IsOpen())
    {
        ResetPovSent();
        return false;
    }
    return true;
}

static void PovSend(const uint8_t* pBody, int len)
{
    uint8_t buf[4 + 128];
    uint16_t msgId = (uint16_t)STDCOMM_JKZONE_POV_MSG;
    uint16_t resendId = 0;
    if (len <= 0 || len > 128)
        return;
    memcpy(buf, &msgId, 2);
    memcpy(buf + 2, &resendId, 2);
    memcpy(buf + 4, pBody, (size_t)len);
    feed::CopyPacket(buf, (size_t)len + 4);
}

static void PovPutEffect(uint8_t* p, const stdPalEffect* pEffect)
{
    if (!pEffect)
    {
        memset(p, 0, 24);
        return;
    }
    float f[3] = { (float)pEffect->tint.x, (float)pEffect->tint.y, (float)pEffect->tint.z };
    float fade = (float)pEffect->fade;
    memcpy(p, f, 12);
    p[12] = (uint8_t)stdMath_ClampInt(pEffect->add.x, 0, 255);
    p[13] = (uint8_t)stdMath_ClampInt(pEffect->add.y, 0, 255);
    p[14] = (uint8_t)stdMath_ClampInt(pEffect->add.z, 0, 255);
    p[15] = 0;
    memcpy(p + 16, &fade, 4);
    p[20] = pEffect->filter.x ? 1 : 0;
    p[21] = pEffect->filter.y ? 1 : 0;
    p[22] = pEffect->filter.z ? 1 : 0;
    p[23] = 0;
}

static void PovSendState()
{
    SithThing* pThing = sithPlayer_g_pLocalPlayerThing;
    jkPlayerInfo* pInfo = &playerThings[playerThingIdx];
    uint8_t body[JKZONE_POV_STATE_LEN];
    jkHudValues hud;
    memset(body, 0, sizeof(body));
    jkHud_LocalValues(pThing, &hud);
    int32_t modelId = pInfo->povModel.model3 ? (int32_t)pInfo->povModel.model3->id : -1;
    uint16_t flags16 = (uint16_t)hud.flags;
    float waggle[4] = {
        (float)jkPlayer_waggleVec.x,
        (float)jkPlayer_waggleVec.y,
        (float)jkPlayer_waggleVec.z,
        (float)jkPlayer_waggleMag
    };
    int16_t values[6] = {
        PovClampS16(hud.health),
        PovClampS16(hud.maxHealth),
        PovClampS16(hud.shields),
        PovClampS16(hud.force),
        PovClampS16(hud.battery),
        PovClampS16(hud.ammo)
    };
    body[0] = 1;
    body[1] = (uint8_t)playerThingIdx;
    memcpy(body + 2, &flags16, 2);
    memcpy(body + 4, &modelId, 4);
    memcpy(body + 8, waggle, 16);
    memcpy(body + 24, values, 12);

    uint32_t now = stdPlatform_GetTimeMsec();
    uint32_t elapsed = (J.povHasSent && now >= J.povSentMs) ? (now - J.povSentMs) : JKZONE_POV_STATE_EVERY_MS;
    bool changed = !J.povHasSent || memcmp(body, J.povSent, sizeof(body)) != 0;
    bool modelNow = !J.povHasSent || memcmp(body + 4, J.povSent + 4, 4) != 0;
    if (!modelNow && !(changed && elapsed >= JKZONE_POV_MIN_MS) && elapsed < JKZONE_POV_STATE_EVERY_MS)
        return;
    PovSend(body, sizeof(body));
    memcpy(J.povSent, body, sizeof(body));
    J.povHasSent = true;
    J.povSentMs = now;
}

static void PovSendPal()
{
    // NewRequest returns -1 on exhaustion. GetEffectPointer indexes directly.
    int first = sithPlayer_g_pLocalPlayer->palEffectsIdx1;
    int second = sithPlayer_g_pLocalPlayer->palEffectsIdx2;
    if ((unsigned)first >= 32 || (unsigned)second >= 32)
        return;
    stdPalEffect* p1 = stdPalEffects_GetEffectPointer(first);
    stdPalEffect* p2 = stdPalEffects_GetEffectPointer(second);
    if (!p1 || !p2)
        return;

    bool flash = p1->tint.x > J.palLast.tint.x + 0.001 || p1->tint.y > J.palLast.tint.y + 0.001
              || p1->tint.z > J.palLast.tint.z + 0.001 || p1->add.x > J.palLast.add.x
              || p1->add.y > J.palLast.add.y || p1->add.z > J.palLast.add.z;
    J.palLast = *p1;

    uint8_t body[JKZONE_POV_PAL_LEN];
    memset(body, 0, sizeof(body));
    body[0] = 4;
    body[1] = (uint8_t)playerThingIdx;
    PovPutEffect(body + 4, p1);
    PovPutEffect(body + 28, p2);

    uint32_t now = stdPlatform_GetTimeMsec();
    uint32_t elapsed = (J.palHasSent && now >= J.palSentMs) ? (now - J.palSentMs) : JKZONE_POV_EVERY_MS;
    bool changed = !J.palHasSent || memcmp(body + 28, J.palSent + 28, 24) != 0
                || memcmp(body + 4 + 16, J.palSent + 4 + 16, 8) != 0;
    if (!flash && !(changed && elapsed >= JKZONE_POV_MIN_MS) && elapsed < JKZONE_POV_EVERY_MS)
        return;
    PovSend(body, sizeof(body));
    memcpy(J.palSent, body, sizeof(body));
    J.palHasSent = true;
    J.palSentMs = now;
}

static void PovSendTracks()
{
    jkPlayerInfo* pInfo = &playerThings[playerThingIdx];
    rdModel3* pModel = pInfo->povModel.model3;
    rdPuppet* pPuppet = pInfo->povModel.puppet;
    uint32_t now = stdPlatform_GetTimeMsec();
    uint32_t elapsed = (J.tracksHasSent && now >= J.tracksSentMs) ? (now - J.tracksSentMs) : JKZONE_POV_TRACKS_MS;
    if (!pModel || !pPuppet || (J.tracksHasSent && elapsed < JKZONE_POV_TRACKS_MS))
        return;
    uint8_t body[JKZONE_POV_TRACKS_LEN];
    memset(body, 0, sizeof(body));
    int n = 0;
    for (int i = 0; i < 4; i++)
    {
        rdPuppetTrack* pTrack = &pPuppet->aTracks[i];
        if (!pTrack->status || !pTrack->keyframe || (pTrack->status & 8))
            continue;
        uint8_t* p = body + 8 + n * JKZONE_POV_TRACK_LEN;
        int16_t pri[2] = { PovClampS16(pTrack->lowPri), PovClampS16(pTrack->highPri) };
        int32_t vals[2] = { (int32_t)pTrack->keyframe->id, (int32_t)pTrack->status };
        // This engine has one frame clock. Populate both viewer clocks.
        float f[3] = { (float)pTrack->field_120, (float)pTrack->field_120, (float)pTrack->speed };
        p[0] = (uint8_t)i;
        memcpy(p + 2, pri, 4);
        memcpy(p + 8, vals, 8);
        memcpy(p + 16, f, 12);
        n++;
    }
    int32_t modelId = (int32_t)pModel->id;
    body[0] = 5;
    body[1] = (uint8_t)playerThingIdx;
    body[2] = (uint8_t)n;
    memcpy(body + 4, &modelId, 4);
    PovSend(body, 8 + n * JKZONE_POV_TRACK_LEN);
    J.tracksHasSent = true;
    J.tracksSentMs = now;
}

void stdComm_JKZone_FeedPovFrame()
{
    if (!PovSending())
        return;
    PovSendState();
    PovSendPal();
    PovSendTracks();
}

void stdComm_JKZone_FeedPovKey(int track, rdKeyframe* pKeyframe, int lowPri, int flags)
{
    if (!pKeyframe || track < 0 || track > 3 || !PovSending())
        return;
    rdModel3* pModel = playerThings[playerThingIdx].povModel.model3;
    if (!pModel)
        return;
    // Send STATE first if the POV model just changed (weapon raise plays right
    // after jkSetPOVModel so the viewer has the model before this PLAY arrives).
    PovSendState();
    uint8_t body[20];
    int32_t vals[4] = { (int32_t)pModel->id, (int32_t)pKeyframe->id, (int32_t)lowPri, (int32_t)flags };
    body[0] = 2;
    body[1] = (uint8_t)playerThingIdx;
    body[2] = (uint8_t)(int8_t)track;
    body[3] = 0;
    memcpy(body + 4, vals, 16);
    PovSend(body, sizeof(body));
}

void stdComm_JKZone_FeedPovStop(int track, flex_t fadeSecs)
{
    if (track < 0 || track > 3 || !PovSending())
        return;
    uint8_t body[8];
    float fade = (float)fadeSecs;
    body[0] = 3;
    body[1] = (uint8_t)playerThingIdx;
    body[2] = (uint8_t)(int8_t)track;
    body[3] = 0;
    memcpy(body + 4, &fade, 4);
    PovSend(body, sizeof(body));
}

int stdComm_JKZone_LobbyChecksPassword(int idx)
{
    return idx >= 0 && idx < J.numShown && J.shownPw[idx];
}

void stdComm_JKZone_DescribeEntry(int idx, char16_t* pOut, int maxChars)
{
    if (!pOut || maxChars <= 0)
        return;
    pOut[0] = 0;
    if (idx < 0 || idx >= J.numShown)
        return;
    std::string line;
    if (J.shownIsDemo[idx])
        line = "[Demo]";
    std::string tailDesc = content::DescribeTail(J.shownTails[idx]);
    if (!tailDesc.empty())
    {
        if (!line.empty())
            line += ", ";
        line += tailDesc;
    }
    int hits = J.shownHits[idx];
    if (hits >= 0 && (hits & 0xFF) == 1)
    {
        if (!line.empty())
            line += ", ";
        line += "Hit what you see (" + std::to_string(hits >> 8) + " ms)";
    }
    Utf8ToUtf16(line, (uint16_t*)pOut, (size_t)maxChars);
}

int stdComm_JKZone_JoinErrorText(char16_t* pOut, int maxChars)
{
    if (J.joinErrorText.empty())
        return 0;
    Utf8ToUtf16(J.joinErrorText, (uint16_t*)pOut, (size_t)maxChars);
    return 1;
}

void stdComm_JKZone_Describe(char* pOut, int maxLen)
{
    Net& net = Net::Get();
    NetStats s = net.Stats();
    const char* state = net.State() == NET_OPEN ? "connected" : net.State() == NET_CONNECTING ? "connecting" : "not connected";
    const char* role = J.hosting ? "hosting" : J.joined ? "in" : "not in";
    snprintf(pOut, maxLen, "JK Zone lobby %s (%s), %s room %d as id %u; direct links %s; packets: %llu/%llu relay, %llu/%llu direct, %llu/%llu fast",
             LobbyUrl().c_str(), state, role, J.room, (unsigned)net.MyId(),
             net.DirectLinksBuilt() ? "built" : "not in this build",
             (unsigned long long)s.relaySent, (unsigned long long)s.relayRecv,
             (unsigned long long)s.directSent, (unsigned long long)s.directRecv,
             (unsigned long long)s.fastSent, (unsigned long long)s.fastRecv);
}

// ---------------------------------------------------------------------------
// Hit what you see's side of the connection (jkzone_netcode.h)

int stdComm_JKZone_InMatch()
{
    if (!stdComm_JKZone_bActive || (!J.hosting && !J.joined) || !sithNet_isMulti || !sithWorld_g_pCurrentWorld
        || !sithPlayer_g_pLocalPlayerThing)
        return 0;

    // A joiner is in once the host has welcomed it into the level
    // (sithMulti_ProcessWelcome clears this). Before that, the host would
    // drop it for sending anything (sithMessage_ProcessMessages).
    return stdComm_bIsServer || !(g_submodeFlags & 8);
}

double stdComm_JKZone_Now()
{
    return NowMsPrecise();
}

int stdComm_JKZone_RecvSeq(uint32_t* pSeq)
{
    *pSeq = J.recvSeq;
    return J.recvHasSeq ? 1 : 0;
}

double stdComm_JKZone_SeqSentAt(int toId, uint32_t seq)
{
    return Net::Get().SeqSentAt((uint32_t)toId, seq);
}

void stdComm_JKZone_SyncClock(int netId, int bOn)
{
    if (!netId || (uint32_t)netId == MyNetId())
        return;
    if (bOn)
    {
        // Each start begins afresh: only pings from then count.
        ClockSync& c = s_clocks[netId];
        if (!c.since)
        {
            double now = NowMsPrecise();
            c.since = now ? now : 1e-3;
            c.samples.clear();
            c.sent.clear();
            c.nextAt = 0.0;
        }
    }
    else
    {
        s_clocks.erase(netId);
    }
}

double stdComm_JKZone_ClockOffset(int netId)
{
    auto it = s_clocks.find(netId);
    if (!netId || it == s_clocks.end() || !it->second.since || it->second.samples.empty())
        return NAN;
    // From the recent ping with the shortest round trip, which waited least.
    const std::pair<double, double>* pBest = nullptr;
    for (const auto& sample : it->second.samples)
    {
        if (!pBest || sample.first < pBest->first)
            pBest = &sample;
    }
    return pBest->second;
}

void stdComm_JKZone_SendReceipt(int otherId, int kind, int outcome, float damage, int flags, uint32_t attack, int why, float distance)
{
    if (!otherId || !(J.hosting || J.joined))
        return;
    uint8_t body[24];
    body[0] = (uint8_t)kind;
    body[1] = (uint8_t)outcome;
    body[2] = (uint8_t)flags;
    body[3] = (uint8_t)why;
    memcpy(body + 4, &damage, 4);
    double at = NowMsPrecise();
    memcpy(body + 8, &at, 8);
    memcpy(body + 16, &attack, 4);
    memcpy(body + 20, &distance, 4);
    SendNs(otherId, JKZONE_NS_RECEIPT, body, sizeof(body));
}

} // extern "C"

#endif // PLATFORM_JKZONE
