#!/usr/bin/env python3
"""Exercise the shared JK Zone provider, GUI filters and join checks offline.

python3 src/Tests/run_shared_lobby_test.py --cxx g++
The socket, engine content load and GUI drawing are simulated. No assets required.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from run_cog_locality_test import extract_block, unique_match
from run_coop_menu_test import TYPES

SRC = Path(__file__).resolve().parents[1]
ZONE = SRC / "Platform/Networking/JKZone"


def functions(source, names):
    return "\n".join(extract_block(source, rf"^[\w :*]+ {name}\([^;\n]*\)\s*\{{", name)
                     for name in names.split())


def production():
    net = (ZONE / "stdComm_JKZone.cpp").read_text()
    gui = (SRC / "Gui/jkGUIMultiplayer.c").read_text()
    types = (SRC / "types.h").read_text()
    enums = (SRC / "types_enums.h").read_text()
    constants = "\n".join(unique_match(rf"^\s*{name}\s*=\s*\w+", enums, name).group() + ","
                          for name in ("SESSIONFLAG_PASSWORD", "SESSIONFLAG_20", "MULTIMODEFLAG_COOP", "MULTIMODEFLAG_4"))
    return "\n".join([
        '#include <cassert>\n#include <cstring>\n#include <cstdint>\n#include <cstdlib>',
        '#include <algorithm>\n#include <thread>\n#include <vector>\n#include <deque>\n#include <string>',
        '#include "Platform/Networking/jkCoopJoin.h"',
        'enum {' + constants + '};',
        extract_block(types, r"^typedef struct GUID_idk$", "GUID") + " GUID_idk;",
        extract_block(types, r"^typedef struct jkMultiEntry$", "entry") + " jkMultiEntry;",
        unique_match(r"^enum \{ ROOM_ALL,.*;", gui, "filters").group(),
        unique_match(r"^#define JKZONE_MAX_TAIL_HEX.*", (ZONE / "jkzone_content.h").read_text(), "tail limit").group(),
        # This fixture never draws a POV or dereferences a keyframe.
        'struct stdPalEffect { int unused; }; struct rdKeyframe;',
        net[net.index("#define JKZONE_MAX_LISTED"):net.index("// The clocks of the players")],
        unique_match(r"^#define JKZONE_HITS_ENTRY_MAGIC.*", net, "hit rules").group(),
        '#define PLATFORM_JKZONE 1\n#include "Platform/Networking/JKZone/stdComm_JKZone.h"',
        functions((ZONE / "jkzone_util.cpp").read_text(), "ToHex HexNibble FromHex IsHex"),
        functions((SRC / "Gameplay/jkCoop.c").read_text(), "jkCoop_ReadLe16 jkCoop_ReadLe32 jkCoop_DecodeMeta "
                  "jkCoop_WriteLe16 jkCoop_WriteLe32 jkCoop_EncodeMeta jkCoop_EncodeMetaHex"),
        functions(net, "EntryHits SplitCoopTail EntryFromHex"),
        STUBS,
        functions(net, "CampaignRoom stdComm_JKZone_IsCampaign"),
        functions((SRC / "Dss/sithMulti.c").read_text(), "sithMulti_SetCoopMode"),
        functions(net, "EntryHex SendEntry Unwelcome UpdateLobby WelcomePeer HandleList HandleText stdComm_JKZone_OpenHost "
                  "ClearRoomList ConfigureLobby ShowList stdComm_JKZone_GetEntryCoopMeta "
                  "stdComm_JKZone_EnumSessions2 stdComm_JKZone_EnumSessions stdComm_JKZone_ListReady stdComm_JKZone_Open"),
        functions(gui, "jkGuiMultiplayer_IsCampaign jkGuiMultiplayer_ShowRooms jkGuiMultiplayer_FilterClicked"),
        CASES,
    ])


STUBS = r"""
#include <strings.h>
#define __strcmpi strcasecmp
#ifndef JKPLAYER_NUM_INFOS
#define JKPLAYER_NUM_INFOS 32
#endif
using GUID = GUID_idk;
int sithMulti_bCampaign;
int Main_bMotsCompat, stdComm_JKZone_bActive = 1, dplay_dword_55D618;
int stdComm_dword_8321E8, stdComm_dword_8321E0, stdComm_dplayIdSelf, stdComm_bIsServer;
int jkGuiMultiplayer_checksumSeed, sithMulti_multiModeFlags, sithNet_MultiModeFlags;
uint32_t jkGuiMultiplayer_dword_5564E8;
jkMultiEntry jkGuiMultiplayer_aEntries[32];
GUID jkGui_guid_556040;
std::string endpoint = "test", listing, welcome, request;
int loads, applies, leaves, clears;
uint32_t jkPlayer_maxPlayers;
int stdComm_JKZone_bClassicHits, stdComm_JKZone_hitReachMs;
std::string sentWelcome, hostEntry;
#define JKZ_VERBOSE(...) ((void)0)
enum { NET_OPEN = 1, NET_CLOSED, STDCOMM_JKZONE_HITS_HWYS, STDCOMM_JKZONE_HITS_CLASSIC, STDCOMM_JKZONE_REACH_DEFAULT };
struct Net {
    std::string url = endpoint;
    int state = NET_OPEN;
    bool shortcut = false, isolated = false;
    static Net& Get() { static Net n; return n; }
    bool ListCheckedPasswords() { return true; }
    int State() { return state; }
    bool CoopChannel() { return shortcut; }
    void SetCoopChannel(bool on) { shortcut = on; }
    std::string Url() { return url; }
    void SetUrl(std::string s) { url = s; }
    void Disconnect() {} // Closure is asynchronous.
    void ClearInbound() { ++clears; }
    void Connect() { state = NET_OPEN; }
    bool LobbyCan(std::string cap) { return isolated && cap == "coop"; }
    void BeginSession(bool) {}
    void EndSession() {}
    bool DirectOpen(int) { return false; }
    void SetHostEntry(std::string text) { hostEntry = text; }
    void SendText(std::string text) {
        if (text == "leave") ++leaves;
        else if (text.find("welcome 2 ") == 0) sentWelcome = text.substr(10);
        else request = text;
    }
};
namespace content {
    enum { CONTENT_READY, CONTENT_RESTART };
    std::string HostModTail() { return ""; }
    void BeginHosting(const char*) {}
    bool IsDemoEpisode(const char* gob) { return !strcmp(gob, "jk1mpdem"); }
    bool EnsureDemoEpisode(std::string&) { assert(false && "unexpected demo fetch"); return false; }
    int CampaignReady(std::string&) { ++loads; return CONTENT_READY; }
    int JoinReady(const jkMultiEntry&, std::string, int, std::string&) { ++loads; return CONTENT_READY; }
}
namespace rtc { void Begin(bool, int) {} void OfferHost() {} }
void Logf(const char*, ...) {}
void SetPresence() {}
std::string LobbyUrl() { return endpoint; }
int RealConnectedPlayers() { return 1; }
bool HasFreeSlot() { return true; }
void PeerLeft(int) {}
void PeerLeftOnRelay(int) {}
void jkCoop_GetSessionConfig(jkCoopSessionConfig* cfg) {
    *cfg = {};
    cfg->protocolVersion = JK_COOP_PROTOCOL_VERSION;
    cfg->difficulty = 2;
    cfg->rules = 28;
}
int stdComm_JKZone_IsDemoMode() { return 0; }
void stdComm_JKZone_Close() {}
int stdComm_JKZone_GetHitRules(int*) { return STDCOMM_JKZONE_HITS_HWYS; }
void stdComm_JKZone_ResetClients() {}
void stdComm_JKZone_SetHitRules(int, int) {}
void TakeEntryHits(const jkMultiEntry*) {}
void UiProgressDone() {}
bool EnsureOpen(int) { return true; }
void ResetSession() { J.hostPending = J.hosting = J.joining = J.joined = J.joinedHasCoop = false; }
void jkCoop_ApplySessionConfig(const jkCoopSessionConfig*) { ++applies; }
uint32_t stdPlatform_GetTimeMsec() { static uint32_t ms; return ms += 100; }
static void HandleText(const std::string&);
void PumpControl() {
    if (J.hostPending) {
        // One poll can deliver both before sithMulti_CreatePlayer commits the mode.
        HandleText("hosted 25");
        HandleText("peer-joined 2");
    } else if (J.joining) {
        HandleText("welcome 2 " + welcome);
    } else if (!listing.empty()) {
        HandleText("list " + listing);
        listing.clear();
    }
}
struct jkGuiElement { int enableHover, selectedTextEntry; };
using jkGuiMenu = int;
jkGuiElement jkGuiMultiplayer_aElements3[12];
enum { JKGUIMULTIPLAYER_FILTER_IDX = 6 };
int jkGuiMultiplayer_roomFilter, jkGuiMultiplayer_numShown, jkGuiMultiplayer_aEntryMap[32], detail;
int jkGuiMultiplayer_stru_5564A8, jkGuiMultiplayer_menu3;
void jkGuiRend_DarrayFreeEntry(int*) {}
bool jkGuiRend_DarrayReallocStr(int*, const char16_t*, int) { return true; }
void jkGuiRend_SetClickableString(jkGuiElement*, int*) {}
void jkGuiRend_UpdateAndDrawClickable(jkGuiElement*, int*, int) {}
void jkGuiMultiplayer_sub_413E50(int i) { detail = i; }
void jk_snwprintf(char16_t*, int, const char16_t*, ...) {}
const char16_t* jkStrings_GetUniStringWithFallback(const char*) { return u""; }
"""

CASES = r"""
static std::string entry(bool coop, int seed = 1) {
    jkMultiEntry e = {};
    e.multiModeFlags = coop ? MULTIMODEFLAG_COOP : 0;
    e.sessionFlags = coop ? SESSIONFLAG_PASSWORD : 0;
    e.maxPlayers = 4;
    e.field_E0 = 10;
    strcpy(e.episodeGobName, Main_bMotsCompat ? "jkm" : "jk1");
    strcpy(e.mapJklFname, "level.jkl");
    e.checksumSeed = seed;
    e.tickRateMs = seed + 10;
    return ToHex(&e, sizeof(e));
}

static void filter(int which) {
    jkGuiMultiplayer_FilterClicked(&jkGuiMultiplayer_aElements3[JKGUIMULTIPLAYER_FILTER_IDX + which],
                                  &jkGuiMultiplayer_menu3, 0, 0, 1);
}

static void earlyPeer(bool campaign) {
    jkMultiEntry room = {};
    room.maxPlayers = 4;
    room.field_E0 = 10;
    strcpy(room.episodeGobName, "jk1");
    strcpy(room.mapJklFname, "01narshadda.jkl");
    room.multiModeFlags = campaign ? MULTIMODEFLAG_COOP | 4 : 8;
    sithMulti_multiModeFlags = 8; // Previous competitive game.
    sentWelcome.clear();
    assert(!stdComm_JKZone_OpenHost(&room) && J.hosting);
    auto verify = [&](const std::string& hex, int flags) {
        jkMultiEntry decoded = {};
        jkCoopSessionConfig cfg = {};
        std::string mod;
        bool hasMeta = false;
        assert(EntryFromHex(hex, &decoded, mod, hasMeta, cfg));
        assert(decoded.multiModeFlags == flags && hasMeta == campaign);
        assert(!campaign || (cfg.rules == 28 && cfg.difficulty == 2));
    };
    verify(sentWelcome, room.multiModeFlags);
    verify(hostEntry, room.multiModeFlags);
    assert(request == "update " + hostEntry);
    // Once committed, both kinds of room still pick up live rule changes.
    sithMulti_multiModeFlags = room.multiModeFlags | 16;
    HandleText("peer-joined 2");
    verify(sentWelcome, sithMulti_multiModeFlags);
    verify(hostEntry, sithMulti_multiModeFlags);
    ResetSession();
}

int main() {
    static_assert(sizeof(jkMultiEntry) == 240, "room layout changed");
    const std::string meta = "4a4b4350020200001c00000000000000";
    earlyPeer(false);
    earlyPeer(true);
    assert(loads == 1);
    loads = 0;

    // A campaign must reject the JK demo episode before attempting a fetch.
    jkMultiEntry demoCampaign = {};
    demoCampaign.multiModeFlags = MULTIMODEFLAG_COOP;
    strcpy(demoCampaign.episodeGobName, "jk1mpdem");
    assert(stdComm_JKZone_OpenHost(&demoCampaign) != 0);
    assert(!J.hosting && !stdComm_bIsServer);

    const auto mp = entry(false), coop = entry(true) + meta;
    Net& net = Net::Get();
    net.isolated = true;
    stdComm_JKZone_EnumSessions();
    assert(request == "list jk1" && J.listAsked);
    listing = "14 1 " + mp + " 25 2 " + coop + " 36 1 " + mp + " 47 1 " + coop;
    assert(stdComm_JKZone_ListReady() && dplay_dword_55D618 == 4);
    jkCoopSessionConfig cfg = {};
    assert(!stdComm_JKZone_GetEntryCoopMeta(0, &cfg));
    assert(stdComm_JKZone_GetEntryCoopMeta(1, &cfg) && cfg.rules == 28 && cfg.difficulty == 2);
    jkGui_guid_556040 = jkGuiMultiplayer_aEntries[3].guidInstance;
    filter(ROOM_COOP);
    assert(jkGuiMultiplayer_numShown == 2 && detail == 3 && jkGuiMultiplayer_aElements3[3].selectedTextEntry == 1);
    assert(jkGuiMultiplayer_aEntryMap[0] == 1 && jkGuiMultiplayer_aEntryMap[1] == 3);
    filter(ROOM_COMPETITIVE);
    assert(jkGuiMultiplayer_numShown == 2 && detail == 0 && jkGuiMultiplayer_aEntryMap[1] == 2);
    filter(ROOM_ALL);
    assert(jkGuiMultiplayer_numShown == 4 && jkGuiMultiplayer_aEntryMap[3] == 3);
    char16_t pw[] = u"ab";
    welcome = mp;
    assert(stdComm_JKZone_Open(3, pw) == STDCOMM_JKZONE_COOP_VERSION && request == "join 47 61006200");
    welcome = coop;
    assert(stdComm_JKZone_Open(0, pw) == STDCOMM_JKZONE_COOP_VERSION && request == "join 14");
    assert(leaves == 2 && !applies && !loads && !stdComm_dword_8321E0);
    welcome = entry(true, 41) + meta;
    assert(!stdComm_JKZone_Open(1, pw) && applies == 1 && loads == 1);
    assert(jkGuiMultiplayer_checksumSeed == 41 && jkGuiMultiplayer_aEntries[1].tickRateMs == 51);
    welcome = entry(false, 9);
    assert(!stdComm_JKZone_Open(2, pw) && applies == 1 && loads == 2);
    assert(jkGuiMultiplayer_checksumSeed == 9 && jkGuiMultiplayer_aEntries[2].tickRateMs == 19);

    // A flag alone denotes an experimental MP room. Reject a changed flag
    // in its welcome, but let it through intact outside the shortcut.
    listing = "25 1 " + entry(true);
    stdComm_JKZone_EnumSessions();
    assert(!stdComm_JKZone_GetEntryCoopMeta(0, &cfg));
    assert(stdComm_JKZone_Open(0, pw) == STDCOMM_JKZONE_COOP_VERSION && request == "join 25 61006200");
    welcome = entry(true, 11);
    assert(!stdComm_JKZone_Open(0, pw) && applies == 1 && loads == 3);

    // A real campaign with an unsupported wire version must fail before joining.
    listing = "25 1 " + entry(true) + "4a4b4350010200001c00000000000000";
    stdComm_JKZone_EnumSessions();
    assert(stdComm_JKZone_Open(0, pw) == STDCOMM_JKZONE_COOP_VERSION && request == "list jk1");
    endpoint = "second";
    assert(stdComm_JKZone_Open(0, pw) && !J.numShown && J.closingLobby);
    net.state = NET_CLOSED;
    J.coopMode = true;
    stdComm_JKZone_EnumSessions();
    assert(clears == 1 && !J.closingLobby);
    net.isolated = false;
    listing = "25 1 " + entry(true) + " ";
    for (int i = 0; i < 32; ++i) listing += std::to_string(i + 1) + " 1 " + mp + " ";
    listing += "47 1 " + coop;
    stdComm_JKZone_EnumSessions();
    assert(request == "list jk1" && dplay_dword_55D618 == 1 && J.shownRooms[0] == 47);
    net.isolated = true;
    Main_bMotsCompat = true;
    listing = "14 1 " + mp;
    stdComm_JKZone_EnumSessions();
    assert(request == "list mots-coop" && !dplay_dword_55D618);
    filter(ROOM_ALL);
    assert(jkGuiMultiplayer_numShown == 0 && detail == -1);
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.getenv("CXX", "c++"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="jkzone-shared-") as tmp:
        work = Path(tmp)
        (work / "types.h").write_text("#pragma once\n" + TYPES + "\nusing BOOL=int; using DPID=unsigned; using DWORD=unsigned;\n")
        (work / "rooms.cpp").write_text(production())
        subprocess.run([args.cxx, "-std=c++17", "-I.", "-I", str(SRC), "rooms.cpp", "-o", "rooms"],
                       cwd=work, check=True, timeout=60)
        subprocess.run([str(work / "rooms")], cwd=work, check=True, timeout=5)
        subprocess.run([args.cxx, "-std=c++17", str(ZONE / "test/jkzone_recovery_test.cpp"), "-o", "recovery"],
                       cwd=work, check=True, timeout=60)
        subprocess.run([str(work / "recovery")], cwd=work, check=True, timeout=5)
    print("Shared JK Zone early joins, lists, filters, stale selections and welcome checks passed.")


if __name__ == "__main__":
    main()
