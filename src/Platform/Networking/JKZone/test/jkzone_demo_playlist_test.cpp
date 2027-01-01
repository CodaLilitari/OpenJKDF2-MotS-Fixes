// Unit tests for JK Zone Free Demo room handling (jk1mpdem.gob HTTP verify,
// LobbyHttpOrigin, Demo skin safety clamp/restore, Demo room list filtering/
// tagging, OPENJKDF2_JKZONE_MOD_NAME) and host-side cross-episode playlist
// rotation (jkzone_level.c + jkzone_xfer.cpp + stdComm_JKZone.cpp).
//
// Builds directly against real stdComm_JKZone.cpp, jkzone_content.cpp,
// jkzone_level.c, jkzone_xfer.cpp, jkzone_ws.cpp, jkzone_util.cpp, and
// jkzone_json.cpp with minimal engine stubs. Exits 0 if all checks pass, 1
// otherwise.

#include "Platform/Networking/JKZone/jkzone_content.h"
#include "Platform/Networking/JKZone/jkzone_feed.h"
#include "Platform/Networking/JKZone/jkzone_level.h"
#include "Platform/Networking/JKZone/jkzone_net.h"
#include "Platform/Networking/JKZone/jkzone_netcode.h"
#include "Platform/Networking/JKZone/jkzone_util.h"
#include "Platform/Networking/JKZone/jkzone_xfer.h"
#include "Platform/Networking/JKZone/stdComm_JKZone.h"

#include "Dss/sithMulti.h"
#include "Gameplay/jkCoop.h"
#include "General/stdString.h"
extern "C" {
#include "Main/Main.h"
#include "Main/jkHud.h"
#include "Main/jkRes.h"
#include "General/stdPalEffects.h"
}
#include "jk.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <chrono>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#undef main

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Minimal engine stubs so real JKZone translation units link standalone

static int s_loadVerifyCalls = 0;
static std::vector<std::string> s_logs;

extern "C" {

int32_t Main_bMotsCompat = 0;
int32_t Main_bVerboseNetworking = 0;
int32_t Main_bJKZoneDemo = 0;
int32_t Main_bHeadless = 0;
char Main_path[128] = {0};

char jkRes_episodeGobName[32] = {0};
char jkMain_aLevelJklFname[128] = {0};
char openjkdf2_aRestartPath[256] = {0};
int openjkdf2_restartMode = 0;
uint32_t g_should_exit = 0;
int g_submodeFlags = 0;

const char* openjkdf2_aReleaseVersion = "v0.9.9-test";
const char* openjkdf2_aReleaseCommitShort = "3fd058d4";

HostServices* pHS = nullptr;
static HostServices s_dummyHS;

int sithNet_isMulti = 0;
int sithNet_isServer = 0;
int stdComm_bIsServer = 0;
int stdComm_dplayIdSelf = 0;
int stdComm_dword_8321DC = 0;
int stdComm_dword_8321E0 = 0;
int stdComm_dword_8321E8 = 0;
int sithMulti_multiModeFlags = 0;
int32_t sithNet_MultiModeFlags = 0;
int32_t sithNet_checksum = 0;
uint32_t sithTime_g_msecGameTime = 0;
SithThing* sithPlayer_g_pLocalPlayerThing = nullptr;
SithWorld* sithWorld_g_pCurrentWorld = nullptr;

uint32_t DirectPlay_numPlayers = 0;
sithDplayPlayer DirectPlay_aPlayers[32];
int jkGuiMultiplayer_numConnections = 0;
sith_dplay_connection jkGuiMultiplayer_aConnections[32];
jkMultiEntry jkGuiMultiplayer_aEntries[32];
int jkGuiMultiplayer_checksumSeed = 0;
int jkGuiMultiplayer_dword_5564E8 = 0;
char16_t jkGuiMultiplayer_ipText[256] = {0};
int jkGuiNetHost_bIsDedicated = 0;
int dplay_dword_55D618 = 0;
GUID_idk jkGui_guid_556040;
uint32_t jkPlayer_maxPlayers = 4;
SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
char16_t jkPlayer_playerShortName[32] = u"Vespera";
jkPlayerMpcInfo jkGuiMultiplayer_mpcInfo;

jkPlayerInfo playerThings[JKPLAYER_NUM_INFOS];
int playerThingIdx = 0;
SithPlayer* sithPlayer_g_pLocalPlayer = NULL;
rdVector3 jkPlayer_waggleVec = {0, 0, 0};
flex_t jkPlayer_waggleMag = 0.0;
static jkHudValues s_mockHudValues = {100, 100, 50, 200, 80, 42, JKHUD_VALUES_CROSSHAIR};
static stdPalEffect s_mockPalEffects[2];

void jkHud_LocalValues(SithThing*, jkHudValues* pOut)
{
    if (pOut)
        *pOut = s_mockHudValues;
}

stdPalEffect* stdPalEffects_GetEffectPointer(int idx)
{
    if (idx < 0 || idx >= 2)
        return &s_mockPalEffects[0];
    return &s_mockPalEffects[idx];
}

int stdMath_ClampInt(int val, int valMin, int valMax)
{
    return val < valMin ? valMin : (val > valMax ? valMax : val);
}

int stdComm_JKZone_bClassicHits = 0;
int stdComm_JKZone_hitReachMs = 300;

int stdPlatform_Printf(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    s_logs.push_back(buf);
    return r;
}

uint32_t stdPlatform_GetTimeMsec(void)
{
    return (uint32_t)jkzone::NowMs();
}

char* stdString_SafeStrCopy(char* pDst, const char* pSrc, uint32_t len)
{
    if (!pDst || len == 0)
        return pDst;
    if (!pSrc)
    {
        pDst[0] = 0;
        return pDst;
    }
    strncpy(pDst, pSrc, (size_t)len - 1);
    pDst[len - 1] = 0;
    return pDst;
}

char16_t* stdString_SafeWStrCopy(char16_t* pDst, const char16_t* pSrc, uint32_t len)
{
    if (!pDst || len == 0)
        return pDst;
    uint32_t i = 0;
    if (pSrc)
    {
        for (; i < len - 1 && pSrc[i]; i++)
            pDst[i] = pSrc[i];
    }
    pDst[i] = 0;
    return pDst;
}

int stdString_CharToWchar(char16_t* a1, const char* a2, int a3)
{
    if (!a1 || a3 <= 0)
        return 0;
    int i = 0;
    if (a2)
    {
        for (; i < a3 && a2[i]; i++)
            a1[i] = (uint8_t)a2[i];
    }
    a1[i] = 0;
    return i;
}

int stdString_WcharToChar(char* a1, const char16_t* a2, int a3)
{
    if (!a1 || a3 <= 0)
        return 0;
    int i = 0;
    if (a2)
    {
        for (; i < a3 && a2[i]; i++)
            a1[i] = (char)(a2[i] & 0x7F);
    }
    a1[i] = 0;
    return i;
}

int jk_snwprintf(char16_t* wDst, size_t n, const char16_t* fmt, ...)
{
    if (!wDst || n == 0)
        return 0;
    size_t i = 0;
    if (fmt)
        for (; i < n - 1 && fmt[i]; i++)
            wDst[i] = fmt[i];
    wDst[i] = 0;
    return (int)i;
}

int jkEpisode_LoadVerify()
{
    s_loadVerifyCalls++;
    return 1;
}

void jkRes_LoadGob(char* a1)
{
    stdString_SafeStrCopy(jkRes_episodeGobName, a1, sizeof(jkRes_episodeGobName));
}

int __strcmpi(const char* a, const char* b) { return strcasecmp(a, b); }
int __strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a, b, n); }
void* _memcpy(void* dst, const void* src, size_t n) { return memcpy(dst, src, n); }
void* _memset(void* dst, int v, size_t n) { return memset(dst, v, n); }

void Window_MessageLoop() {}
void jkGuiTitle_ShowLoading(char*, char16_t*) {}
void jkGuiTitle_WorldLoadCallback(flex_t) {}
void jkGuiRend_sub_50FDB0() {}
void sithWorld_SetLoadProgressCallback(void (*)(flex_t)) {}
const char* sithDSS_IdToStr(int) { return "DSS"; }

LSTATUS wuRegistry_GetWString(LPCSTR, char16_t* out, int maxChars, const char16_t* def)
{
    stdString_SafeWStrCopy(out, def, (uint32_t)maxChars);
    return 0;
}
LSTATUS wuRegistry_SetWString(LPCSTR, const char16_t*) { return 0; }

// One JKCP fixture suffices here. The full codec is exercised by coop_core_test.
static const uint8_t kCampaignWire[JK_COOP_META_WIRE_SIZE] = {
    'J', 'K', 'C', 'P', JK_COOP_PROTOCOL_VERSION, 2, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0
};
static int s_coopApplications = 0;
static int s_modeChanges = 0;
static int s_campaign = 0;
void sithMulti_SetCoopMode(int enable) { ++s_modeChanges; s_campaign = !!enable; }
int sithMulti_IsCampaign(void) { return s_campaign; }
int sithMulti_ShouldReportDisconnect(uint32_t id)
{
    // These lobby and playlist cases have no pending snapshot transfer.
    for (uint32_t i = 0; id && i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
        if ((jkPlayer_playerInfos[i].flags & 2) && jkPlayer_playerInfos[i].playerNetId == id)
            return 1;
    return 0;
}

void jkCoop_GetSessionConfig(jkCoopSessionConfig* out)
{
    *out = {JK_COOP_PROTOCOL_VERSION, 2, 0, 5, 0};
}
void jkCoop_ApplySessionConfig(const jkCoopSessionConfig*) { ++s_coopApplications; }
int jkCoop_DecodeMeta(const uint8_t* data, size_t size, jkCoopSessionConfig* out)
{
    if (size != sizeof(kCampaignWire) || memcmp(data, kCampaignWire, size))
        return 0;
    jkCoop_GetSessionConfig(out);
    return 1;
}
size_t jkCoop_EncodeMetaHex(const jkCoopSessionConfig*, char* out, size_t size)
{
    const std::string hex = jkzone::ToHex(kCampaignWire, sizeof(kCampaignWire));
    if (size <= hex.size())
        return 0;
    memcpy(out, hex.c_str(), hex.size() + 1);
    return hex.size();
}

int stdComm_JKZone_ClampReach(int ms) { return ms < 150 ? 150 : ms > 500 ? 500 : ms; }
void stdComm_JKZone_SetHitRules(int, int) {}
int stdComm_JKZone_GetHitRules(int* pReachMs)
{
    if (pReachMs)
        *pReachMs = stdComm_JKZone_hitReachMs;
    return stdComm_JKZone_bClassicHits ? 0 : 1;
}
void stdComm_JKZone_DescribeHits(char* pOut, int maxLen) { snprintf(pOut, maxLen, "hits"); }
void stdComm_JKZone_ResetHits(void) {}
void stdComm_JKZone_ResetMotion(void) {}
void stdComm_JKZone_ResetSwings(void) {}
int stdComm_JKZone_MotionFeedTail(uint8_t*) { return 0; }
void sithConsole_AlertSound(void) {}
void sithConsole_PrintWString(const char16_t*) {}
void sithMulti_SendChat(const char*, int, int) {}
void sithMulti_FeedKeyframe(int) {}

} // extern "C"

// Mock Net + RTC harness so we can drive stdComm_JKZone.cpp synchronously!
namespace jkzone {

struct Net::Impl
{
    std::string url = "wss://jediknight.zone/relay";
    int state = NET_OPEN;
    bool listPw = false;
    bool coopChannel = false;
    std::deque<InItem> inbound;
    std::vector<std::string> sentText;
    std::mutex rawLock;
    std::vector<std::string> sentRaw;
    std::string hostEntry;
    bool session = false;
    bool isHost = false;
};

static Net::Impl* g_netImpl = nullptr;

Net& Net::Get()
{
    static Net s;
    return s;
}
Net::Net() : m(new Impl()) { g_netImpl = m; }
Net::~Net() { delete m; g_netImpl = nullptr; }

void Net::SetUrl(const std::string& lobbyUrl) { m->url = lobbyUrl; }
std::string Net::Url() { return m->url; }
void Net::SetNetcode(int) {}
void Net::SetUserAgent(const std::string&) {}
void Net::SetCaBundle(const std::string&) {}
void Net::SetVerbose(bool) {}
bool Net::Verbose() { return false; }
void Net::SetPresence(bool, const std::string&) {}
void Net::SetDirectLinks(bool) {}
bool Net::DirectLinksBuilt() { return false; }
bool Net::DirectLinksWanted() { return false; }
void Net::SetCoopChannel(bool on) { m->coopChannel = on; }
bool Net::CoopChannel() { return m->coopChannel; }
void Net::Connect() { m->state = NET_OPEN; }
int Net::State() { return m->state; }
bool Net::RelayOpen() { return m->state == NET_OPEN; }
bool Net::WaitOpen(int) { return m->state == NET_OPEN; }
void Net::Disconnect() { m->state = NET_CLOSED; }
std::string Net::LastError() { return ""; }
bool Net::SendText(const std::string& line)
{
    m->sentText.push_back(line);
    if (line.compare(0, 5, "host ") == 0)
    {
        InItem resp;
        resp.isText = true;
        resp.text = "hosted 42";
        m->inbound.push_back(resp);
    }
    return true;
}
void Net::BeginSession(bool isHost) { m->session = true; m->isHost = isHost; }
void Net::EndSession() { m->session = false; m->isHost = false; }
bool Net::InSession() { return m->session; }
bool Net::IsHost() { return m->isHost; }
uint32_t Net::MyId() { return m->isHost ? 1 : 2; }
int Net::SeatRoom() { return 42; }
void Net::SetHostEntry(const std::string& entryHex) { m->hostEntry = entryHex; }
bool Net::LobbyCan(const std::string&) { return false; }
bool Net::ListCheckedPasswords() { return m->listPw; }
bool Net::SendPacket(const void*, size_t, uint32_t, bool, bool, uint32_t) { return true; }
double Net::SeqSentAt(uint32_t, uint32_t) { return -1.0; }
bool Net::SendRelayRaw(const void* pData, size_t len)
{
    std::lock_guard<std::mutex> g(m->rawLock);
    m->sentRaw.emplace_back((const char*)pData, len);
    return true;
}
bool Net::PopInbound(InItem& out)
{
    if (m->inbound.empty())
        return false;
    out = m->inbound.front();
    m->inbound.pop_front();
    return true;
}
void Net::ClearInbound() { m->inbound.clear(); }
bool Net::DirectOpen(uint32_t) { return false; }
void Net::ClosePeer(uint32_t) {}
NetStats Net::Stats() { return NetStats{}; }
void Net::Shutdown() {}

namespace rtc {
void Begin(bool, uint32_t) {}
void End() {}
void OfferHost() {}
bool Open(uint32_t) { return false; }
bool SendMap(uint32_t, const void*, size_t) { return false; }
size_t MapBacklog(uint32_t) { return 0; }
size_t Backlog(uint32_t) { return 0; }
std::string Describe() { return "off"; }
} // namespace rtc

namespace feed {
static bool s_feedOpen = false;
static std::vector<std::vector<uint8_t>> s_feedPackets;
bool IsOpen() { return s_feedOpen; }
void CopyPacket(const void* pData, size_t len)
{
    if (!pData || !len)
        return;
    const uint8_t* p = (const uint8_t*)pData;
    s_feedPackets.emplace_back(p, p + len);
}
bool TakeSay(std::string&) { return false; }
bool KeyWanted(bool) { return false; }
void KeyBegin(const KeyHeaderInfo&) {}
void KeyPacket(const void*, size_t) {}
void KeyEnd() {}
} // namespace feed

} // namespace jkzone

// ---------------------------------------------------------------------------
// Test harness

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, ...) do { \
    g_checks++; \
    if (!(cond)) { \
        g_failures++; \
        fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n"); \
    } \
} while (0)

static bool WriteFileBytes(const fs::path& p, const std::vector<uint8_t>& data)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    FILE* f = fopen(p.string().c_str(), "wb");
    if (!f)
        return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

static std::string WStrToAscii(const char16_t* w)
{
    std::string out;
    if (!w)
        return out;
    for (; *w; w++)
        out.push_back((char)(*w & 0x7F));
    return out;
}

static std::string MakeRoomHex(const char* ep, const char* map, const char16_t* name, bool hwys, int reachMs,
                               const std::string& tailHex = "", int modeFlags = 0)
{
    jkMultiEntry e;
    memset(&e, 0, sizeof(e));
    stdString_SafeWStrCopy(e.serverName, name, 32);
    stdString_SafeStrCopy(e.episodeGobName, ep, 32);
    stdString_SafeStrCopy(e.mapJklFname, map, 128);
    e.multiModeFlags = modeFlags;
    e.maxPlayers = 10;
    e.field_E0 = 10;
    e.guidInstance.c = 0x4A4B4852; // "JKHR"
    e.guidInstance.d = (uint32_t)(hwys ? 1 : 0) | ((uint32_t)reachMs << 8);
    return jkzone::ToHex(&e, sizeof(e)) + tailHex;
}

static void TestLobbyHttpOrigin()
{
    using jkzone::content::LobbyHttpOrigin;
    CHECK(LobbyHttpOrigin("wss://jediknight.zone/relay") == "https://jediknight.zone", "wss default port");
    CHECK(LobbyHttpOrigin("wss://jediknight.zone:443/relay?net=2") == "https://jediknight.zone", "wss explicit 443");
    CHECK(LobbyHttpOrigin("wss://lobby.example.com:8443/relay") == "https://lobby.example.com:8443", "wss custom port");
    CHECK(LobbyHttpOrigin("ws://127.0.0.1:8765/relay") == "http://127.0.0.1:8765", "ws custom port");
    CHECK(LobbyHttpOrigin("ws://127.0.0.1:80/relay") == "http://127.0.0.1", "ws explicit 80");
    CHECK(LobbyHttpOrigin("ws://localhost/relay") == "http://localhost", "ws default port");
    CHECK(LobbyHttpOrigin("jediknight.zone") == "https://jediknight.zone", "bare host");
    CHECK(LobbyHttpOrigin("http://127.0.0.1:9000") == "http://127.0.0.1:9000", "http url");
    CHECK(LobbyHttpOrigin("[::1]:8080/relay") == "https://[::1]:8080", "ipv6 host:port");
    CHECK(LobbyHttpOrigin("ftp://bad.example/relay").empty(), "bad scheme rejected");
}

static void TestIsDemoEpisode()
{
    using jkzone::content::IsDemoEpisode;
    CHECK(IsDemoEpisode("jk1mpdem"), "jk1mpdem");
    CHECK(IsDemoEpisode("JK1MPDEM"), "JK1MPDEM");
    CHECK(IsDemoEpisode("jk1mpdem.gob"), "jk1mpdem.gob");
    CHECK(IsDemoEpisode("JK1MPDEM.GOB"), "JK1MPDEM.GOB");
    CHECK(!IsDemoEpisode("JK1MP"), "retail JK1MP must not be demo");
    CHECK(!IsDemoEpisode("JK1MP.gob"), "retail JK1MP.gob must not be demo");
    CHECK(!IsDemoEpisode("jk1mpdemo"), "jk1mpdemo is not jk1mpdem");
    CHECK(!IsDemoEpisode("jk1demo"), "jk1demo is not jk1mpdem");
    CHECK(!IsDemoEpisode(""), "empty");
    CHECK(!IsDemoEpisode(nullptr), "null");
}

static void TestDemoPreservesPlayerLook()
{
    using namespace jkzone::content;

    // Retail desktop players keep their chosen skin in unmodded Demo rooms
    // (Demo peers without the 3DO naturally leave walkplayer on Kyle, and
    // jkDSS_ProcessSetSaberInfo still preserves saber color and host relay).
    Main_bMotsCompat = 0;
    Main_path[0] = 0;
    stdComm_JKZone_bActive = 1;
    strcpy(jkGuiMultiplayer_mpcInfo.model, "kyB1.3do");
    strcpy(jkGuiMultiplayer_mpcInfo.soundClass, "kyJerec.snd");
    BeginHosting("jk1mpdem");
    CHECK(!strcmp(jkGuiMultiplayer_mpcInfo.model, "kyB1.3do"), "demo host preserves retail model");
    CHECK(!strcmp(jkGuiMultiplayer_mpcInfo.soundClass, "kyJerec.snd"), "demo host preserves retail sound");
    EndHosting();
    ResetSession();
    CHECK(!strcmp(jkGuiMultiplayer_mpcInfo.model, "kyB1.3do"), "model unchanged after demo session");
    CHECK(!strcmp(jkGuiMultiplayer_mpcInfo.soundClass, "kyJerec.snd"), "sound unchanged after demo session");
}

static void TestDemoRoomListFilteringAndTagging()
{
    stdComm_JKZone_Startup();
    stdComm_JKZone_OpenConnection();
    Main_bMotsCompat = 0;
    Main_bJKZoneDemo = 0;
    unsetenv("OPENJKDF2_JKZONE_DEMO");

    // Verify demo mode detection (env + CLI + MotS override)
    CHECK(stdComm_JKZone_IsDemoMode() == 0, "demo mode off by default");
    setenv("OPENJKDF2_JKZONE_DEMO", "1", 1);
    CHECK(stdComm_JKZone_IsDemoMode() == 1, "OPENJKDF2_JKZONE_DEMO=1 enables demo mode");
    Main_bMotsCompat = 1;
    CHECK(stdComm_JKZone_IsDemoMode() == 0, "MotS never enables demo mode");
    Main_bMotsCompat = 0;
    setenv("OPENJKDF2_JKZONE_DEMO", "0", 1);
    CHECK(stdComm_JKZone_IsDemoMode() == 0, "OPENJKDF2_JKZONE_DEMO=0 disables demo mode");
    Main_bJKZoneDemo = 1;
    CHECK(stdComm_JKZone_IsDemoMode() == 1, "-jkzoneDemo enables demo mode");
    Main_bJKZoneDemo = 0;
    unsetenv("OPENJKDF2_JKZONE_DEMO");

    std::string retailHex = MakeRoomHex("JK1MP", "m4.jkl", u"Retail Bespin", false, 300);
    std::string demoHex = MakeRoomHex("jk1mpdem", "m4.jkl", u"Free Demo Bespin", true, 300);
    std::string listLine = "list 10 3 " + retailHex + " 20 2 " + demoHex;

    // 1. Retail JK1 (demo mode unset): lists BOTH retail and [Demo] rooms, tagging Demo room with "[Demo]"
    jkzone::g_netImpl->inbound.clear();
    jkzone::g_netImpl->inbound.push_back(jkzone::InItem{true, listLine, "", 0, false, 0});
    stdComm_JKZone_EnumSessions();
    CHECK(dplay_dword_55D618 == 2, "retail JK1 lists both rooms (got %d)", dplay_dword_55D618);
    CHECK(!strcmp(jkGuiMultiplayer_aEntries[0].episodeGobName, "JK1MP"), "entry 0 is retail");
    CHECK(!strcmp(jkGuiMultiplayer_aEntries[1].episodeGobName, "jk1mpdem"), "entry 1 is demo");
    char16_t desc0[128] = {0}, desc1[128] = {0};
    stdComm_JKZone_DescribeEntry(0, desc0, 128);
    stdComm_JKZone_DescribeEntry(1, desc1, 128);
    CHECK(WStrToAscii(desc0).empty(), "retail classic room desc empty (got '%s')", WStrToAscii(desc0).c_str());
    CHECK(WStrToAscii(desc1) == "[Demo], Hit what you see (300 ms)", "demo room tagged [Demo] (got '%s')", WStrToAscii(desc1).c_str());

    // 2. Demo-only mode (OPENJKDF2_JKZONE_DEMO=1): filters to ONLY demo rooms
    setenv("OPENJKDF2_JKZONE_DEMO", "1", 1);
    jkzone::g_netImpl->inbound.clear();
    jkzone::g_netImpl->inbound.push_back(jkzone::InItem{true, listLine, "", 0, false, 0});
    stdComm_JKZone_EnumSessions();
    CHECK(dplay_dword_55D618 == 1, "demo mode lists ONLY demo room (got %d)", dplay_dword_55D618);
    CHECK(!strcmp(jkGuiMultiplayer_aEntries[0].episodeGobName, "jk1mpdem"), "only entry is jk1mpdem");
    stdComm_JKZone_DescribeEntry(0, desc0, 128);
    CHECK(WStrToAscii(desc0).find("[Demo]") == 0, "demo mode entry still tagged [Demo]");

    // 3. MotS mode: NEVER shows demo rooms (even with OPENJKDF2_JKZONE_DEMO=1)
    Main_bMotsCompat = 1;
    std::string motsHex = MakeRoomHex("JKM_MP", "jkm_mp1.jkl", u"MotS Match", false, 300);
    std::string motsList = "list 30 4 " + motsHex + " 20 2 " + demoHex;
    jkzone::g_netImpl->inbound.clear();
    jkzone::g_netImpl->inbound.push_back(jkzone::InItem{true, motsList, "", 0, false, 0});
    stdComm_JKZone_EnumSessions();
    CHECK(dplay_dword_55D618 == 1, "MotS hides demo rooms (got %d)", dplay_dword_55D618);
    CHECK(!strcmp(jkGuiMultiplayer_aEntries[0].episodeGobName, "JKM_MP"), "MotS entry is JKM_MP");

    Main_bMotsCompat = 0;
    unsetenv("OPENJKDF2_JKZONE_DEMO");
}

static void TestMixedRoomSelection()
{
    using namespace jkzone;
    const std::string tail = ToHex(kCampaignWire, sizeof(kCampaignWire));
    const std::string coop = MakeRoomHex("JK1", "01nar.jkl", u"Campaign", false, 300, tail, MULTIMODEFLAG_COOP);
    const std::string demo = MakeRoomHex("jk1mpdem", "m4.jkl", u"Demo", true, 250);
    const std::string retail = MakeRoomHex("JK1MP", "m2.jkl", u"Retail", false, 300);
    // A non-campaign row carrying JKCP must be dropped without shifting the other columns.
    const std::string list = "list 43 4 " + retail + " 41 3 " + retail + tail + " 40 2 " + coop + " 42 1 " + demo;
    auto& net = *g_netImpl;
    net.inbound.push_back(InItem{true, list});
    stdComm_JKZone_EnumSessions();
    CHECK(dplay_dword_55D618 == 3, "shared list has three usable rooms");
    const auto* entries = jkGuiMultiplayer_aEntries;
    jkCoopSessionConfig cfg{};
    CHECK(entries[1].guidInstance.b == 40 && entries[1].numPlayers == 2 && (entries[1].multiModeFlags & MULTIMODEFLAG_COOP) &&
          stdComm_JKZone_GetEntryCoopMeta(1, &cfg) && cfg.difficulty == 2 && cfg.rules == 5,
          "campaign row keeps its room id and metadata");
    CHECK(entries[2].guidInstance.b == 42 && entries[2].numPlayers == 1 && !strcmp(entries[2].episodeGobName, "jk1mpdem") &&
          !stdComm_JKZone_GetEntryCoopMeta(2, &cfg), "demo row keeps its own provider index");
    CHECK(entries[0].guidInstance.b == 43 && entries[0].numPlayers == 4 && !strcmp(entries[0].episodeGobName, "JK1MP") &&
          !stdComm_JKZone_GetEntryCoopMeta(0, &cfg), "retail row has no campaign metadata");
    char16_t desc[128] = {};
    stdComm_JKZone_DescribeEntry(2, desc, 128);
    CHECK(WStrToAscii(desc) == "[Demo], Hit what you see (250 ms)", "demo tag and hit rules follow room 42");
    stdComm_JKZone_DescribeEntry(0, desc, 128);
    CHECK(!desc[0], "retail room inherits neither tag nor hit rules");

    const int changesBefore = s_modeChanges;
    // Changing the local filter invalidates the old selection before any join is sent.
    net.sentText.clear();
    Main_bJKZoneDemo = 1;
    CHECK(stdComm_JKZone_Open(2, nullptr) != 0 && net.sentText.empty(), "old selection rejected after filter change");
    Main_bJKZoneDemo = 0;

    // The host changed the demo room to retail after the list arrived.
    net.inbound.push_back(InItem{true, "welcome 2 " + retail});
    const int result = stdComm_JKZone_Open(2, nullptr);
    CHECK((uint32_t)result == 0x80004005u && !net.session && !stdComm_dword_8321E0,
          "stale demo welcome fails without joining");
    CHECK(net.sentText.size() == 2 && net.sentText[0] == "join 42" && net.sentText[1] == "leave",
          "only the selected demo room was contacted and left");
    CHECK(!strcmp(entries[2].episodeGobName, "jk1mpdem") && !s_coopApplications,
          "rejected welcome leaves the menu and campaign settings intact");

    net.sentText.clear();
    net.inbound.push_back(InItem{true, "welcome 2 " + retail});
    CHECK(stdComm_JKZone_Open(1, nullptr) == STDCOMM_JKZONE_COOP_VERSION && !s_coopApplications,
          "campaign converted to retail is rejected before applying settings");
    CHECK(net.sentText.size() == 2 && net.sentText[0] == "join 40" && net.sentText[1] == "leave",
          "campaign selection uses its own room id");

    CHECK(s_modeChanges == changesBefore, "rejected welcomes leave the current campaign mode alone");

    // The co-op shortcut uses the same relay with a filtered view.
    stdComm_JKZone_SetCoopMode(1);
    stdComm_JKZone_OpenConnection();
    net.inbound.push_back(InItem{true, list});
    stdComm_JKZone_EnumSessions();
    CHECK(net.coopChannel && dplay_dword_55D618 == 1 && entries[0].guidInstance.b == 40 &&
          stdComm_JKZone_GetEntryCoopMeta(0, &cfg), "shortcut lists only the campaign");
    stdComm_JKZone_SetCoopMode(0);
    stdComm_JKZone_OpenConnection();
}

static void TestDemoDownloadAndVerify(const char* pGoodUrl, const char* pBadShaUrl, const char* pBadSizeUrl, const char* p404Url)
{
    using namespace jkzone;
    std::error_code ec;
    fs::path tmpRoot = fs::temp_directory_path() / ("jkzone_demo_test_" + std::to_string(NowMs()));
    fs::remove_all(tmpRoot, ec);
    fs::create_directories(tmpRoot / "episode", ec);

    // Decoy retail JK1MP.gob proves EnsureDemoEpisode NEVER falls back to JK1MP.gob!
    WriteFileBytes(tmpRoot / "episode" / "JK1MP.gob", std::vector<uint8_t>(128, 0x42));
    xfer::SetGameRoot(tmpRoot.string());
    pHS = &s_dummyHS;
    s_loadVerifyCalls = 0;

    std::string err;

    if (p404Url && p404Url[0])
    {
        CHECK(!content::EnsureDemoEpisode(err, p404Url, true), "404 fails");
        CHECK(xfer::FindPath("episode/jk1mpdem.gob").empty(), "404 leaves no file");
    }

    if (pBadSizeUrl && pBadSizeUrl[0])
    {
        err.clear();
        CHECK(!content::EnsureDemoEpisode(err, pBadSizeUrl, true), "bad size fails");
        CHECK(xfer::FindPath("episode/jk1mpdem.gob").empty(), "bad size leaves no file");
    }

    if (pBadShaUrl && pBadShaUrl[0])
    {
        err.clear();
        CHECK(!content::EnsureDemoEpisode(err, pBadShaUrl, true), "bad SHA fails");
        CHECK(xfer::FindPath("episode/jk1mpdem.gob").empty(), "bad SHA leaves no file");
    }

    if (pGoodUrl && pGoodUrl[0])
    {
        err.clear();
        CHECK(content::EnsureDemoEpisode(err, pGoodUrl, true), "good demo download succeeds: %s", err.c_str());
        std::string saved = xfer::FindPath("episode/jk1mpdem.gob");
        CHECK(!saved.empty(), "jk1mpdem.gob exists");
        CHECK(fs::file_size(saved, ec) == content::kDemoEpisodeSize, "saved size == 674061");
        CHECK(xfer::FileSha256(saved) == content::kDemoEpisodeSha256, "saved SHA matches");
        CHECK(!fs::exists(saved + ".jkzone-part", ec), "no leftover .jkzone-part");
        CHECK(s_loadVerifyCalls == 1, "jkEpisode_LoadVerify refreshed");

        err.clear();
        CHECK(content::EnsureDemoEpisode(err, "ws://127.0.0.1:1/relay", true), "cached valid demo skips HTTP");
        CHECK(s_loadVerifyCalls == 1, "no redundant LoadVerify on cache hit");

        fs::remove(saved, ec);
        WriteFileBytes(tmpRoot / "episode" / "JK1MPDEM.GOB", std::vector<uint8_t>(content::kDemoEpisodeSize, 0xAA));
        err.clear();
        CHECK(content::EnsureDemoEpisode(err, pGoodUrl, true), "mismatched uppercase demo re-downloaded: %s", err.c_str());
        std::string replaced = xfer::FindPath("episode/jk1mpdem.gob");
        CHECK(!replaced.empty(), "replaced file exists");
        CHECK(xfer::FileSha256(replaced) == content::kDemoEpisodeSha256, "replaced file has exact SHA");
        CHECK(s_loadVerifyCalls == 2, "LoadVerify refreshed after replacement");
    }

    xfer::SetGameRoot("");
    fs::remove_all(tmpRoot, ec);
}

static void TestModNameOverride()
{
    std::error_code ec;
    fs::path tmpMod = fs::temp_directory_path() / ("jkzone_mod_test_" + std::to_string(jkzone::NowMs()));
    fs::remove_all(tmpMod, ec);
    WriteFileBytes(tmpMod / "cog" / "test.cog", std::vector<uint8_t>{'t', 'e', 's', 't'});
    stdString_SafeStrCopy(Main_path, tmpMod.string().c_str(), sizeof(Main_path));
    setenv("OPENJKDF2_JKZONE_MOD_NAME", "Lilitari & T-800 Skins", 1);

    std::string tailHex = jkzone::content::HostModTail();
    CHECK(!tailHex.empty(), "HostModTail produced non-empty tail");
    std::string desc = jkzone::content::DescribeTail(tailHex);
    CHECK(desc == "mod: Lilitari & T-800 Skins", "OPENJKDF2_JKZONE_MOD_NAME used in tail: got '%s'", desc.c_str());

    unsetenv("OPENJKDF2_JKZONE_MOD_NAME");
    Main_path[0] = 0;
    fs::remove_all(tmpMod, ec);
}

static std::vector<uint8_t> MakeTinyGob(const std::string& entryName, const std::string& body);

static void TestHostModInfoExtAndWireJson()
{
    using namespace jkzone;
    std::error_code ec;
    fs::path tmpRoot = fs::temp_directory_path() / ("jkzone_mod_ext_test_" + std::to_string(NowMs()));
    fs::remove_all(tmpRoot, ec);
    fs::path modDir = tmpRoot / "jkmods" / "set";
    WriteFileBytes(modDir / "lilitari.gob", MakeTinyGob("3do\\dlil.3do", "LILITARI_SKIN_DATA"));
    xfer::SetGameRoot(tmpRoot.string());
    stdString_SafeStrCopy(Main_path, modDir.string().c_str(), sizeof(Main_path));
    setenv("OPENJKDF2_JKZONE_MOD_NAME", "Darth Lilitari + T-800 Skins", 1);

    auto runCase = [&](int motsFlag, const char* wantExt) {
        Main_bMotsCompat = motsFlag;
        {
            std::lock_guard<std::mutex> g(g_netImpl->rawLock);
            g_netImpl->sentRaw.clear();
        }
        content::BeginHosting(motsFlag ? "jkm_mp" : "jk1mpdem");

        // Wait up to 2 s for async HostMod offer preparation
        xfer::HostedOfferInfo info;
        bool ready = false;
        for (int i = 0; i < 100; i++)
        {
            if (xfer::GetHostedOfferInfo(xfer::KIND_MOD, info) && info.ready)
            {
                ready = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        CHECK(ready, "HostMod offer became ready (%s)", wantExt);
        CHECK(info.status == "ok", "HostMod status == ok (%s): got '%s'", wantExt, info.status.c_str());
        CHECK(info.ext == wantExt, "HostMod info.ext == '%s' (got '%s')", wantExt, info.ext.c_str());
        CHECK(info.name == "Darth Lilitari + T-800 Skins", "HostMod info.name preserved (got '%s')", info.name.c_str());

        // Send a wire JKMT T_INFO_REQ (KIND_MOD=1) from browser peer id 5
        uint8_t req[16] = {0};
        req[0] = 5;            // from = 5
        req[4] = 1;            // to = 1 (host)
        memcpy(req + 8, "JKMT", 4);
        req[12] = 1;           // T_INFO_REQ
        req[13] = 1;           // version 1
        req[14] = (uint8_t)xfer::KIND_MOD;
        xfer::OnFrame(5, req, sizeof(req), false);

        std::string replyJson;
        for (int i = 0; i < 100 && replyJson.empty(); i++)
        {
            {
                std::lock_guard<std::mutex> g(g_netImpl->rawLock);
                for (const auto& pkt : g_netImpl->sentRaw)
                {
                    if (pkt.size() > 16 && !memcmp(pkt.data() + 8, "JKMT", 4) &&
                        (uint8_t)pkt[12] == 2 && (uint8_t)pkt[14] == (uint8_t)xfer::KIND_MOD)
                    {
                        replyJson = pkt.substr(16);
                        break;
                    }
                }
            }
            if (replyJson.empty())
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        CHECK(!replyJson.empty(), "wire T_INFO reply emitted for KIND_MOD (%s)", wantExt);
        std::string wantExtField = std::string("\"ext\":\"") + wantExt + "\"";
        CHECK(replyJson.find(wantExtField) != std::string::npos,
              "wire T_INFO JSON includes %s (got: %s)", wantExtField.c_str(), replyJson.c_str());
        CHECK(replyJson.find("\"name\":\"Darth Lilitari + T-800 Skins\"") != std::string::npos,
              "wire T_INFO JSON includes mod name (got: %s)", replyJson.c_str());
        content::EndHosting();
    };

    runCase(0, "gob");
    runCase(1, "goo");

    Main_bMotsCompat = 0;
    unsetenv("OPENJKDF2_JKZONE_MOD_NAME");
    Main_path[0] = 0;
    xfer::SetGameRoot("");
    fs::remove_all(tmpRoot, ec);
}

static std::vector<uint8_t> MakeTinyGob(const std::string& entryName, const std::string& body)
{
    uint32_t tableOffs = (uint32_t)(12 + body.size());
    std::vector<uint8_t> g(tableOffs + 4 + 136, 0);
    memcpy(&g[0], "GOB ", 4);
    uint32_t ver = 20, count = 1, off = 12, sz = (uint32_t)body.size();
    memcpy(&g[4], &ver, 4);
    memcpy(&g[8], &tableOffs, 4);
    memcpy(&g[12], body.data(), body.size());
    memcpy(&g[tableOffs], &count, 4);
    memcpy(&g[tableOffs + 4], &off, 4);
    memcpy(&g[tableOffs + 8], &sz, 4);
    memcpy(&g[tableOffs + 12], entryName.data(), std::min<size_t>(entryName.size(), 127));
    return g;
}

static void TestPlaylistAndHostSessionDesc()
{
    using namespace jkzone;
    std::error_code ec;
    fs::path tmpRoot = fs::temp_directory_path() / ("jkzone_pl_test_" + std::to_string(NowMs()));
    fs::remove_all(tmpRoot, ec);
    WriteFileBytes(tmpRoot / "episode" / "lumen_cistern.gob", MakeTinyGob("jkl\\lc.jkl", "CUSTOM_LC_JKL_PAYLOAD"));
    xfer::SetGameRoot(tmpRoot.string());

    // Host a JK1MP:m4.jkl room through real stdComm_JKZone_OpenHost
    jkMultiEntry hostEntry;
    memset(&hostEntry, 0, sizeof(hostEntry));
    stdString_SafeWStrCopy(hostEntry.serverName, u"Playlist Host", 32);
    stdString_SafeStrCopy(hostEntry.episodeGobName, "JK1MP", 32);
    stdString_SafeStrCopy(hostEntry.mapJklFname, "m4.jkl", 128);
    hostEntry.maxPlayers = 8;

    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    stdComm_JKZone_bActive = 1;
    g_netImpl->sentText.clear();
    CHECK(stdComm_JKZone_OpenHost(&hostEntry) == 0, "OpenHost succeeds");

    // 1. Env parsing & precedence
    setenv("OPENJKDF2_JKZONE_PLAYLIST", "JK1MP:m2.jkl", 1);
    setenv("OPENJKDF2_JKZONE_PLAYLIST_LOOP", "0", 1);
    setenv("JK_BOT_PLAYLIST", "JK1MP.gob:m4.jkl, lumen_cistern:lc ; JK1MP:m10.jkl:Canyon Oasis, badentry", 1);
    setenv("JK_BOT_CYCLE_MAPS", "1", 1);

    int count = jkZoneLevel_LoadEnv();
    CHECK(count == 3, "parsed 3 valid entries (got %d)", count);
    CHECK(jkZoneLevel_PlaylistCount() == 3, "PlaylistCount == 3");
    CHECK(jkZoneLevel_PlaylistLoops() == 1, "PlaylistLoops == 1");

    char firstGob[32] = {0}, firstJkl[64] = {0};
    CHECK(jkZoneLevel_GetFirst(firstGob, sizeof(firstGob), firstJkl, sizeof(firstJkl)) == 1, "GetFirst");
    CHECK(!strcmp(firstGob, "JK1MP") && !strcmp(firstJkl, "m4.jkl"), "GetFirst = JK1MP:m4.jkl");

    // 2. Round 1 end -> HostPick stages lumen_cistern.gob via real stdComm_JKZone_HostNextLevel!
    strcpy(jkRes_episodeGobName, "JK1MP");
    strcpy(jkMain_aLevelJklFname, "m4.jkl");
    jkZoneLevel_GameStarted();

    CHECK(jkZoneLevel_HostPick() == 1, "round 1 HostPick");
    CHECK(jkZoneLevel_next.bNamed == 1 && jkZoneLevel_next.bEnd == 0, "round 1 named");
    CHECK(jkZoneLevel_next.idx == 1 && jkZoneLevel_next.count == 3 && jkZoneLevel_next.bLoop == 1, "round 1 idx=1/3 loop");
    CHECK(!strcmp(jkZoneLevel_next.gob, "lumen_cistern") && !strcmp(jkZoneLevel_next.jkl, "lc.jkl"), "round 1 -> lumen_cistern:lc.jkl");

    // Idempotent second call before LevelStarted
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.idx == 1, "idempotent HostPick");

    // Wait for jkzone_xfer worker thread to finish staging KIND_NEXT for lumen_cistern.gob
    bool staged = false;
    for (int i = 0; i < 100; i++)
    {
        if (xfer::Describe().find("offering lumen_cistern: ok") != std::string::npos)
        {
            staged = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(staged, "HostPick staged lumen_cistern.gob via jkzone_xfer (desc: %s)", xfer::Describe().c_str());

    // 3. On host, stdComm_JKZone_NextLevelReady returns 1 immediately
    char16_t errBuf[128] = {0};
    CHECK(stdComm_JKZone_NextLevelReady("lumen_cistern", errBuf, 128) == 1, "host NextLevelReady returns 1");

    // 4. Switching to lumen_cistern:lc.jkl and calling SetSessionDesc updates BOTH episode and map on lobby
    //    AND promotes staged KIND_NEXT -> KIND_MAP!
    strcpy(jkRes_episodeGobName, "lumen_cistern");
    strcpy(jkMain_aLevelJklFname, "lc.jkl");
    s_logs.clear();
    g_netImpl->sentText.clear();
    stdComm_JKZone_SetSessionDesc("lc.jkl", 8);

    bool sawPromote = false;
    for (const auto& l : s_logs)
        if (l.find("promoted staged lumen_cistern.gob") != std::string::npos)
            sawPromote = true;
    CHECK(sawPromote, "SetSessionDesc promoted staged KIND_NEXT -> KIND_MAP");

    CHECK(!g_netImpl->sentText.empty() && g_netImpl->sentText.back().compare(0, 7, "update ") == 0, "lobby received update");
    if (g_netImpl->sentText.empty()) return; // The failed CHECK above already records this error.
    jkMultiEntry updated;
    std::string hexPart = g_netImpl->sentText.back().substr(7);
    CHECK(FromHex(hexPart.c_str(), &updated, sizeof(updated)), "decoded updated entry");
    CHECK(!strcmp(updated.episodeGobName, "lumen_cistern"), "lobby entry episodeGobName updated (%s)", updated.episodeGobName);
    CHECK(!strcmp(updated.mapJklFname, "lc.jkl"), "lobby entry mapJklFname updated (%s)", updated.mapJklFname);

    // 5. Round 2 -> idx 2 (custom title), Round 3 -> wraps to idx 0
    jkZoneLevel_LevelStarted();
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.idx == 2 && !strcmp(jkZoneLevel_next.jkl, "m10.jkl"), "round 2 -> m10.jkl");
    CHECK(WStrToAscii(jkZoneLevel_next.title) == "Canyon Oasis", "custom title preserved");
    jkZoneLevel_LevelStarted();
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.idx == 0 && !strcmp(jkZoneLevel_next.jkl, "m4.jkl"), "round 3 wraps to 0");

    // 6. Single repeating demo entry
    unsetenv("JK_BOT_PLAYLIST");
    unsetenv("JK_BOT_CYCLE_MAPS");
    setenv("OPENJKDF2_JKZONE_PLAYLIST", "jk1mpdem:m4.jkl", 1);
    setenv("OPENJKDF2_JKZONE_PLAYLIST_LOOP", "1", 1);
    strcpy(jkRes_episodeGobName, "jk1mpdem");
    strcpy(jkMain_aLevelJklFname, "m4.jkl");
    jkZoneLevel_GameStarted();
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.bEnd == 0 && jkZoneLevel_next.idx == 0 && jkZoneLevel_next.count == 1, "single repeating demo loops 0->0");

    // 7. Non-looping playlist ends with bEnd=1
    setenv("OPENJKDF2_JKZONE_PLAYLIST", "JK1MP:m4.jkl,lumen_cistern:lc.jkl", 1);
    setenv("OPENJKDF2_JKZONE_PLAYLIST_LOOP", "0", 1);
    strcpy(jkRes_episodeGobName, "JK1MP");
    strcpy(jkMain_aLevelJklFname, "m4.jkl");
    jkZoneLevel_GameStarted();
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.bEnd == 0 && jkZoneLevel_next.idx == 1, "non-loop 0->1");
    jkZoneLevel_LevelStarted();
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.bEnd == 1 && jkZoneLevel_next.idx == 2 && jkZoneLevel_next.count == 2 && jkZoneLevel_next.bLoop == 0, "non-loop bEnd=1");

    // 8. Unmatched start -> first rotation lands on idx 0
    strcpy(jkRes_episodeGobName, "JK1MP");
    strcpy(jkMain_aLevelJklFname, "m2.jkl");
    jkZoneLevel_GameStarted();
    CHECK(jkZoneLevel_HostPick() == 1 && jkZoneLevel_next.idx == 0 && !strcmp(jkZoneLevel_next.jkl, "m4.jkl"), "unmatched start picks idx 0");

    // 9. Server ignores Named(); joiner accepts Named()
    jkZoneLevel_LevelStarted();
    jkZoneNextLevel incoming;
    memset(&incoming, 0, sizeof(incoming));
    incoming.idx = 5;
    incoming.count = 6;
    strcpy(incoming.gob, "other");
    strcpy(incoming.jkl, "other.jkl");
    jkZoneLevel_Named(&incoming);
    CHECK(jkZoneLevel_next.bNamed == 0, "server ignores Named()");

    sithNet_isServer = 0;
    jkZoneLevel_Named(&incoming);
    CHECK(jkZoneLevel_next.bNamed == 1 && !strcmp(jkZoneLevel_next.gob, "other"), "joiner accepts Named()");

    // 10. Empty playlist returns 0
    sithNet_isServer = 1;
    unsetenv("OPENJKDF2_JKZONE_PLAYLIST");
    unsetenv("OPENJKDF2_JKZONE_PLAYLIST_LOOP");
    jkZoneLevel_GameStarted();
    CHECK(jkZoneLevel_HostPick() == 0, "empty playlist returns 0");

    stdComm_JKZone_Close();
    xfer::SetGameRoot("");
    fs::remove_all(tmpRoot, ec);
}

static bool DecodeLastWelcome(int expectedPeerId, jkMultiEntry& outEntry)
{
    using namespace jkzone;
    std::string prefix = "welcome " + std::to_string(expectedPeerId) + " ";
    for (auto it = g_netImpl->sentText.rbegin(); it != g_netImpl->sentText.rend(); ++it)
    {
        if (it->compare(0, prefix.size(), prefix) == 0)
        {
            std::string hex = it->substr(prefix.size());
            return FromHex(hex.c_str(), &outEntry, sizeof(outEntry));
        }
    }
    return false;
}

static void PumpPeerLine(const std::string& line)
{
    using namespace jkzone;
    InItem item;
    item.isText = true;
    item.text = line;
    g_netImpl->inbound.push_back(item);
    int from = 0;
    int msgBuf[16] = {0};
    int sz = (int)sizeof(msgBuf);
    stdComm_JKZone_Receive(&from, msgBuf, &sz);
}

static void TestCtfWelcomePreservesMaxSpawnsAndEnforcesCap()
{
    using namespace jkzone;

    jkMultiEntry hostEntry;
    memset(&hostEntry, 0, sizeof(hostEntry));
    stdString_SafeWStrCopy(hostEntry.serverName, u"Dralloc_CTF_NF_Guns", 32);
    stdString_SafeStrCopy(hostEntry.episodeGobName, "DralCTF", 32);
    stdString_SafeStrCopy(hostEntry.mapJklFname, "DralCTF.jkl", 128);
    hostEntry.maxPlayers = 10;

    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    stdComm_JKZone_bActive = 1;
    jkGuiNetHost_bIsDedicated = 0;
    g_netImpl->sentText.clear();
    g_netImpl->inbound.clear();
    CHECK(stdComm_JKZone_OpenHost(&hostEntry) == 0, "CTF OpenHost succeeds");

    // Simulate sithPlayer_PlacePlayers loading 32 CTF walkplayers (0..7 Red,
    // 8..15 Gold, 16..31 Start Room), with host seated in slot 0.
    memset(jkPlayer_playerInfos, 0, sizeof(jkPlayer_playerInfos));
    jkPlayer_maxPlayers = JKPLAYER_NUM_INFOS;
    for (uint32_t i = 0; i < JKPLAYER_NUM_INFOS; i++)
        jkPlayer_playerInfos[i].flags = 2;
    jkPlayer_playerInfos[0].flags = 7;
    jkPlayer_playerInfos[0].playerNetId = 1;

    strcpy(jkRes_episodeGobName, "DralCTF");
    strcpy(jkMain_aLevelJklFname, "DralCTF.jkl");
    stdComm_JKZone_SetSessionDesc("DralCTF.jkl", 10);
    CHECK(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS, "SetSessionDesc preserves 32 map spawns (got %u)", jkPlayer_maxPlayers);

    // 1. Joiner connects: WelcomePeer must NOT truncate jkPlayer_maxPlayers to 10.
    g_netImpl->sentText.clear();
    PumpPeerLine("peer-joined 2");
    CHECK(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS, "WelcomePeer preserves jkPlayer_maxPlayers==32 (got %u)", jkPlayer_maxPlayers);
    jkMultiEntry welcome;
    memset(&welcome, 0, sizeof(welcome));
    CHECK(DecodeLastWelcome(2, welcome), "decoded welcome for peer 2");
    CHECK(welcome.maxPlayers == 10, "welcome reports session cap 10 (got %d)", welcome.maxPlayers);
    CHECK(welcome.numPlayers == 1, "welcome reports 1 connected player (got %d)", welcome.numPlayers);

    // 2. Fill slots 0..9 (room cap = 10) while slots 10..31 remain empty spawn records.
    for (uint32_t i = 0; i < 10; i++)
    {
        jkPlayer_playerInfos[i].flags = 7;
        jkPlayer_playerInfos[i].playerNetId = i + 1;
    }
    g_netImpl->sentText.clear();
    PumpPeerLine("peer-joined 11");
    CHECK(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS, "full-room WelcomePeer still preserves 32 spawns (got %u)", jkPlayer_maxPlayers);
    memset(&welcome, 0, sizeof(welcome));
    CHECK(DecodeLastWelcome(11, welcome), "decoded welcome for 11th peer");
    CHECK(welcome.maxPlayers == 10 && welcome.numPlayers == 10,
          "11th peer told room is full (num=%d max=%d)", welcome.numPlayers, welcome.maxPlayers);

    // 3. Vacate slot 9 (9/10 occupied): first pending joiner admitted, second rejected
    //    while first hasn't seated yet; once first leaves, next joiner admitted again.
    jkPlayer_playerInfos[9].flags = 2;
    jkPlayer_playerInfos[9].playerNetId = 0;

    g_netImpl->sentText.clear();
    PumpPeerLine("peer-joined 12");
    memset(&welcome, 0, sizeof(welcome));
    CHECK(DecodeLastWelcome(12, welcome), "decoded welcome for peer 12");
    CHECK(welcome.numPlayers == 9 && welcome.maxPlayers == 10,
          "peer 12 admitted into 10th slot (num=%d max=%d)", welcome.numPlayers, welcome.maxPlayers);

    g_netImpl->sentText.clear();
    PumpPeerLine("peer-joined 13");
    memset(&welcome, 0, sizeof(welcome));
    CHECK(DecodeLastWelcome(13, welcome), "decoded welcome for peer 13");
    CHECK(welcome.numPlayers == 10 && welcome.maxPlayers == 10,
          "peer 13 rejected while peer 12 holds pending slot (num=%d max=%d)", welcome.numPlayers, welcome.maxPlayers);

    PumpPeerLine("peer-left 12");
    g_netImpl->sentText.clear();
    PumpPeerLine("peer-joined 14");
    memset(&welcome, 0, sizeof(welcome));
    CHECK(DecodeLastWelcome(14, welcome), "decoded welcome for peer 14");
    CHECK(welcome.numPlayers == 9 && welcome.maxPlayers == 10,
          "peer 14 admitted after peer 12 left (num=%d max=%d)", welcome.numPlayers, welcome.maxPlayers);
    CHECK(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS, "jkPlayer_maxPlayers remained 32 throughout");

    stdComm_JKZone_Close();
}

static void TestSpectatorPovFeedWireFormat()
{
    using namespace jkzone;
    stdComm_JKZone_bActive = 1;
    jkMultiEntry hostEntry;
    memset(&hostEntry, 0, sizeof(hostEntry));
    stdString_SafeStrCopy(hostEntry.episodeGobName, "JK1MP", sizeof(hostEntry.episodeGobName));
    stdString_SafeStrCopy(hostEntry.mapJklFname, "m2.jkl", sizeof(hostEntry.mapJklFname));
    hostEntry.maxPlayers = 8;
    g_netImpl->isHost = true;
    g_netImpl->session = true;
    g_netImpl->inbound.clear();
    CHECK(stdComm_JKZone_OpenHost(&hostEntry) == 0, "POV test: OpenHost succeeds");

    static SithThing localThing;
    static SithPlayer localPlayer;
    static rdModel3 bryarPov;
    static rdModel3 saberPov;
    static rdKeyframe mountKey;
    static rdPuppet povPuppet;
    memset(&localThing, 0, sizeof(localThing));
    memset(&localPlayer, 0, sizeof(localPlayer));
    memset(&bryarPov, 0, sizeof(bryarPov));
    memset(&saberPov, 0, sizeof(saberPov));
    memset(&mountKey, 0, sizeof(mountKey));
    memset(&povPuppet, 0, sizeof(povPuppet));
    memset(playerThings, 0, sizeof(playerThings));
    memset(s_mockPalEffects, 0, sizeof(s_mockPalEffects));

    playerThingIdx = 2;
    localPlayer.palEffectsIdx1 = 0;
    localPlayer.palEffectsIdx2 = 1;
    sithPlayer_g_pLocalPlayerThing = &localThing;
    sithPlayer_g_pLocalPlayer = &localPlayer;

    bryarPov.id = 77;
    saberPov.id = 91;
    mountKey.id = 123;
    povPuppet.aTracks[0].status = 0x11;
    povPuppet.aTracks[0].lowPri = 2;
    povPuppet.aTracks[0].highPri = 4;
    povPuppet.aTracks[0].keyframe = &mountKey;
    povPuppet.aTracks[0].field_120 = 14.5;
    povPuppet.aTracks[0].speed = 30.0;
    povPuppet.aTracks[1].status = 0x09;
    povPuppet.aTracks[1].keyframe = &mountKey;

    playerThings[playerThingIdx].povModel.model3 = &bryarPov;
    playerThings[playerThingIdx].povModel.puppet = &povPuppet;
    jkPlayer_waggleVec.x = 1.0;
    jkPlayer_waggleVec.y = 2.0;
    jkPlayer_waggleVec.z = 3.0;
    jkPlayer_waggleMag = 0.25;
    s_mockHudValues = {88, 100, 44, 150, 75, 31, JKHUD_VALUES_CROSSHAIR | JKHUD_VALUES_FIELDLIGHT};
    s_mockPalEffects[0].add.x = 120;
    s_mockPalEffects[1].tint.z = 0.5;

    // 1. Feed closed -> zero packets sent.
    feed::s_feedOpen = false;
    feed::s_feedPackets.clear();
    stdComm_JKZone_FeedPovFrame();
    CHECK(feed::s_feedPackets.empty(), "POV test: no packets while feed closed");

    // 2. Feed opens -> FeedPovFrame emits STATE (40B), PAL (56B), TRACKS (40B).
    feed::s_feedOpen = true;
    stdComm_JKZone_FeedPovFrame();
    CHECK(feed::s_feedPackets.size() == 3, "POV test: initial frame emits STATE+PAL+TRACKS (got %zu)", feed::s_feedPackets.size());
    if (feed::s_feedPackets.size() == 3)
    {
        const auto& st = feed::s_feedPackets[0];
        uint16_t msgId = 0, resend = 0, flags16 = 0;
        int32_t modelId = 0;
        float waggle[4] = {0};
        int16_t vals[6] = {0};
        CHECK(st.size() == 40, "POV STATE size is 40 (got %zu)", st.size());
        if (st.size() != 40) return;
        memcpy(&msgId, &st[0], 2);
        memcpy(&resend, &st[2], 2);
        memcpy(&flags16, &st[6], 2);
        memcpy(&modelId, &st[8], 4);
        memcpy(waggle, &st[12], 16);
        memcpy(vals, &st[28], 12);
        CHECK(msgId == STDCOMM_JKZONE_POV_MSG && resend == 0, "POV STATE header is 0x504A / 0");
        CHECK(st[4] == 1 && st[5] == 2, "POV STATE type=1 playerIdx=2");
        CHECK(flags16 == (JKHUD_VALUES_CROSSHAIR | JKHUD_VALUES_FIELDLIGHT), "POV STATE hud flags exact");
        CHECK(modelId == 77, "POV STATE modelId=77");
        CHECK(fabsf(waggle[0] - 1.0f) < 1e-5f && fabsf(waggle[3] - 0.25f) < 1e-5f, "POV STATE waggle exact");
        CHECK(vals[0] == 88 && vals[1] == 100 && vals[2] == 44 && vals[3] == 150 && vals[4] == 75 && vals[5] == 31, "POV STATE hud values exact");

        const auto& pal = feed::s_feedPackets[1];
        uint16_t palMsgId = 0;
        float tintZ = 0;
        CHECK(pal.size() == 56, "POV PAL size is 56 (got %zu)", pal.size());
        if (pal.size() != 56) return;
        memcpy(&palMsgId, &pal[0], 2);
        memcpy(&tintZ, &pal[40], 4);
        CHECK(palMsgId == STDCOMM_JKZONE_POV_MSG && pal[4] == 4 && pal[5] == 2, "POV PAL header+type=4");
        CHECK(pal[20] == 120 && fabsf(tintZ - 0.5f) < 1e-5f, "POV PAL flash add.x=120 & tint.z=0.5");

        const auto& tr = feed::s_feedPackets[2];
        uint16_t trMsgId = 0;
        int32_t trModel = 0, kfId = 0, trStatus = 0;
        int16_t pri[2] = {0};
        float tf[3] = {0};
        CHECK(tr.size() == 40, "POV TRACKS size is 4+8+28=40 (got %zu)", tr.size());
        if (tr.size() != 40) return;
        memcpy(&trMsgId, &tr[0], 2);
        memcpy(&trModel, &tr[8], 4);
        memcpy(pri, &tr[14], 4);
        memcpy(&kfId, &tr[20], 4);
        memcpy(&trStatus, &tr[24], 4);
        memcpy(tf, &tr[28], 12);
        CHECK(trMsgId == STDCOMM_JKZONE_POV_MSG && tr[4] == 5 && tr[5] == 2 && tr[6] == 1, "POV TRACKS type=5 player=2 count=1 (fading track skipped)");
        CHECK(trModel == 77 && tr[12] == 0 && pri[0] == 2 && pri[1] == 4, "POV TRACKS model+track+pri exact");
        CHECK(kfId == 123 && trStatus == 0x11 && fabsf(tf[0] - 14.5f) < 1e-5f && fabsf(tf[2] - 30.0f) < 1e-5f, "POV TRACKS keyframe+status+frame+speed exact");
    }

    // 3. Weapon swap to saber + jkPlayPOVKey sends STATE(91) then PLAY(91, 123).
    feed::s_feedPackets.clear();
    playerThings[playerThingIdx].povModel.model3 = &saberPov;
    stdComm_JKZone_FeedPovKey(0, &mountKey, 2, 0x14);
    CHECK(feed::s_feedPackets.size() == 2, "POV weapon swap + PlayKey emits STATE then PLAY (got %zu)", feed::s_feedPackets.size());
    if (feed::s_feedPackets.size() == 2)
    {
        CHECK(feed::s_feedPackets[0].size() == 40 && feed::s_feedPackets[1].size() == 24, "swap STATE and PLAY lengths");
        if (feed::s_feedPackets[0].size() != 40 || feed::s_feedPackets[1].size() != 24) return;
        int32_t stModel = 0, vals[4] = {0};
        memcpy(&stModel, &feed::s_feedPackets[0][8], 4);
        memcpy(vals, &feed::s_feedPackets[1][8], 16);
        CHECK(feed::s_feedPackets[0][4] == 1 && stModel == 91, "STATE precedes PLAY with saber model 91");
        CHECK(feed::s_feedPackets[1].size() == 24 && feed::s_feedPackets[1][4] == 2 && feed::s_feedPackets[1][6] == 0, "PLAY is 24B type=2 track=0");
        CHECK(vals[0] == 91 && vals[1] == 123 && vals[2] == 2 && vals[3] == 0x14, "PLAY model/keyframe/pri/flags exact");
    }

    // 4. StopKey emits 12B STOP packet.
    feed::s_feedPackets.clear();
    stdComm_JKZone_FeedPovStop(0, 0.15);
    CHECK(feed::s_feedPackets.size() == 1 && feed::s_feedPackets[0].size() == 12, "STOP emits 12B packet");
    if (feed::s_feedPackets.size() == 1 && feed::s_feedPackets[0].size() == 12)
    {
        float fade = 0;
        memcpy(&fade, &feed::s_feedPackets[0][8], 4);
        CHECK(feed::s_feedPackets[0][4] == 3 && feed::s_feedPackets[0][5] == 2 && feed::s_feedPackets[0][6] == 0 && fabsf(fade - 0.15f) < 1e-5f,
              "STOP payload exact");
    }

    // 5. Feed disconnect resets dedup cache so reconnect immediately re-emits STATE+PAL+TRACKS.
    feed::s_feedOpen = false;
    feed::s_feedPackets.clear();
    stdComm_JKZone_FeedPovFrame();
    feed::s_feedOpen = true;
    stdComm_JKZone_FeedPovFrame();
    CHECK(feed::s_feedPackets.size() == 3, "Feed reconnect re-emits STATE+PAL+TRACKS immediately");

    feed::s_feedOpen = false;
    feed::s_feedPackets.clear();
    sithPlayer_g_pLocalPlayerThing = NULL;
    sithPlayer_g_pLocalPlayer = NULL;
    playerThingIdx = 0;
    stdComm_JKZone_Close();
}

int main(int argc, char** argv)
{
    const char* pGoodUrl = argc > 1 ? argv[1] : "";
    const char* pBadShaUrl = argc > 2 ? argv[2] : "";
    const char* pBadSizeUrl = argc > 3 ? argv[3] : "";
    const char* p404Url = argc > 4 ? argv[4] : "";

    TestLobbyHttpOrigin();
    TestIsDemoEpisode();
    TestDemoPreservesPlayerLook();
    TestDemoRoomListFilteringAndTagging();
    TestMixedRoomSelection();
    TestDemoDownloadAndVerify(pGoodUrl, pBadShaUrl, pBadSizeUrl, p404Url);
    TestModNameOverride();
    TestHostModInfoExtAndWireJson();
    TestPlaylistAndHostSessionDesc();
    TestCtfWelcomePreservesMaxSpawnsAndEnforcesCap();
    TestSpectatorPovFeedWireFormat();

    stdComm_JKZone_Shutdown();
    jkzone::xfer::Shutdown();

    printf("jkzone_demo_playlist_test: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures ? 1 : 0;
}
