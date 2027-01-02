// Who comes and who goes over GNS, as run_gns_connections_test.py cuts it out of stdComm_GNS.cpp.
// One queue tells of every connection of the program. If a player left just as a game was closed,
// that was told of only once the next game looked, whose list of players they aren't in: the host
// took them out of it all the same and hung, and a guest took the new game for closed.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <queue>
#include <string>

static int g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); std::exit(1); } } while (0)

using HSteamNetConnection = uint32_t;
using HSteamNetPollGroup = uint32_t;
constexpr HSteamNetConnection k_HSteamNetConnection_Invalid = 0;
enum { k_EResultOK = 1 };
enum { k_ESteamNetworkingConnectionState_None, k_ESteamNetworkingConnectionState_Connecting, k_ESteamNetworkingConnectionState_FindingRoute,
       k_ESteamNetworkingConnectionState_Connected, k_ESteamNetworkingConnectionState_ClosedByPeer, k_ESteamNetworkingConnectionState_ProblemDetectedLocally };
struct SteamNetConnectionStatusChangedCallback_t
{
    HSteamNetConnection m_hConn;
    struct { int m_eState, m_eEndReason; char m_szEndDebug[64], m_szConnectionDescription[64]; } m_info;
    int m_eOldState;
};

struct Net // the library
{
    std::map<HSteamNetConnection, int> closed;
    int AcceptConnection(HSteamNetConnection) { return k_EResultOK; }
    bool SetConnectionPollGroup(HSteamNetConnection, HSteamNetPollGroup) { return true; }
    bool CloseConnection(HSteamNetConnection c, int, const char*, bool) { return closed[c]++ == 0; }
};
static Net g_net;

struct Entry { int multiModeFlags, numPlayers, maxPlayers; };
enum { JK_COOP_META_WIRE_SIZE = 16, MULTIMODEFLAG_COOP = 0x10000 };
struct GNSInfoPacketLegacy { int id; Entry entry; };
struct GNSInfoPacket { int id; Entry entry; uint8_t coopMeta[JK_COOP_META_WIRE_SIZE]; };
struct jkCoopSessionConfig { int rules; };
static void jkCoop_GetSessionConfig(jkCoopSessionConfig* c) { c->rules = 0; }
static size_t jkCoop_EncodeMeta(const jkCoopSessionConfig*, uint8_t*, size_t n) { return n; }
static Entry sithDplayGNS_storedEntry = {0, 0, 4};
static int sithMulti_multiModeFlags = MULTIMODEFLAG_COOP, jkGuiNetHost_bIsDedicated;
enum { JKPLAYER_NUM_INFOS = 32 };
static uint32_t jkPlayer_maxPlayers = 4;
struct Player { int flags; uint32_t playerNetId; };
static Player jkPlayer_playerInfos[32];
static int sithNet_bNeedsFullThingSyncForLeaveJoin, sithMulti_newPlayerId;
/* DISCONNECT */
static bool g_bQuit;
#define Printf(...) ((void)0)
#define stdPlatform_Printf(...) ((void)0)
#define sithDplayGNS_verbosePrintf(...) ((void)0)

struct Host
{
    Net* m_pInterface = &g_net;
    HSteamNetPollGroup m_hPollGroup = 1;
    uint64_t availableIds = 1;
    uint8_t sendBuffer2[4096];
    struct Client_t { uint32_t m_id; std::string m_sNick; };
    std::map<HSteamNetConnection, Client_t> m_mapClients;
    std::queue<int> m_DisconnectedPeers;
    int ConnectedPlayers() { return (int)m_mapClients.size(); }
/* COUNT */
    GNSInfoPacketLegacy welcome{};
    void SendBytesToClient(HSteamNetConnection, void* bytes, uint32_t length)
    {
        CHECK(length >= sizeof(welcome));
        std::memcpy(&welcome, bytes, sizeof(welcome));
    }
    void SetClientNick(HSteamNetConnection c, const char* nick) { m_mapClients[c].m_sNick = nick; }
    void SetClientId(HSteamNetConnection c, int id) { m_mapClients[c].m_id = id; }
/* HOST */
};
struct Guest
{
    Net* m_pInterface = &g_net;
    HSteamNetConnection m_hConnection = k_HSteamNetConnection_Invalid;
    int m_hostDisconnected = 0;
    bool m_waitingForInfo = false;
/* GUEST */
};

template <class Game> static void tell(Game& game, HSteamNetConnection conn, int state, int was)
{
    SteamNetConnectionStatusChangedCallback_t info{};
    info.m_hConn = conn;
    info.m_info.m_eState = state;
    info.m_eOldState = was;
    game.OnSteamNetConnectionStatusChanged(&info);
}
template <class Game> static void comes(Game& game, HSteamNetConnection conn)
{
    tell(game, conn, k_ESteamNetworkingConnectionState_Connecting, k_ESteamNetworkingConnectionState_None);
    tell(game, conn, k_ESteamNetworkingConnectionState_Connected, k_ESteamNetworkingConnectionState_Connecting);
}

int main()
{
    // Stock CTF has 32 starts even in a four-player game. Neither a first
    // join nor a later join should replace the level's start count.
    {
        Host host;
        jkPlayer_maxPlayers = JKPLAYER_NUM_INFOS;
        sithMulti_multiModeFlags = 0;
        jkPlayer_playerInfos[0] = {2, 1};
        for (unsigned i = 1; i < JKPLAYER_NUM_INFOS; ++i)
            jkPlayer_playerInfos[i] = {2, 0};
        comes(host, 61);
        CHECK(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS);
        CHECK(host.welcome.entry.maxPlayers == 4 && host.welcome.entry.numPlayers == 1);
        jkPlayer_playerInfos[1] = {2, 2};
        comes(host, 62);
        CHECK(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS);
        CHECK(host.welcome.entry.maxPlayers == 4 && host.welcome.entry.numPlayers == 2);

        // A record beyond the room's limit isn't a seat in this game.
        jkPlayer_playerInfos[4] = {0, 0};
        CHECK(host.RealConnectedPlayers() == 2);
        // A dedicated server reserves slot zero without counting as a player.
        jkGuiNetHost_bIsDedicated = 1;
        CHECK(host.RealConnectedPlayers() == 1);
        jkGuiNetHost_bIsDedicated = 0;
        jkPlayer_maxPlayers = 4;
        sithMulti_multiModeFlags = MULTIMODEFLAG_COOP;
        std::memset(jkPlayer_playerInfos, 0, sizeof(jkPlayer_playerInfos));
    }

    const int ways[] = {k_ESteamNetworkingConnectionState_ClosedByPeer, k_ESteamNetworkingConnectionState_ProblemDetectedLocally};
    for (int how : ways)
    {
        // Two players come, and the first leaves. The next one gets their number.
        g_net.closed.clear();
        Host host;
        comes(host, 71);
        comes(host, 72);
        CHECK(host.m_mapClients.size() == 2 && host.m_mapClients[71].m_id == 2 && host.m_mapClients[72].m_id == 3 && host.availableIds == 7);
        jkPlayer_playerInfos[1] = {2, 2};
        tell(host, 71, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(host.m_mapClients.size() == 1 && host.m_mapClients.count(72) && host.availableIds == 5 && g_net.closed[71] == 1);
        CHECK(host.m_DisconnectedPeers.size() == 1 && host.m_DisconnectedPeers.front() == 2);
        jkPlayer_playerInfos[1] = {2, 0};
        comes(host, 73);
        CHECK(host.m_mapClients[73].m_id == 2 && host.availableIds == 7);

        // Somebody from the last game, whom this one doesn't know: with players there, and with none yet.
        tell(host, 60, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(host.m_mapClients.size() == 2 && host.availableIds == 7 && host.m_DisconnectedPeers.size() == 1 && g_net.closed[60] == 1);
        Host next;
        tell(next, 72, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(next.m_mapClients.empty() && next.availableIds == 1 && next.m_DisconnectedPeers.empty() && g_net.closed[72] == 1);
        comes(next, 74);
        CHECK(next.m_mapClients.size() == 1 && next.m_mapClients[74].m_id == 2);

        // One who gave up while they were still coming leaves no number behind.
        tell(next, 75, k_ESteamNetworkingConnectionState_Connecting, k_ESteamNetworkingConnectionState_None);
        CHECK(next.m_mapClients.size() == 2 && next.availableIds == 7);
        tell(next, 75, how, k_ESteamNetworkingConnectionState_Connecting);
        CHECK(next.m_mapClients.size() == 1 && next.availableIds == 3 && next.m_DisconnectedPeers.empty());

        // Dropping an unwelcomed joiner must stop the right transfer before
        // the next occupant of that network id gets any of its contents.
        sithNet_bNeedsFullThingSyncForLeaveJoin = 1;
        sithMulti_newPlayerId = 2;
        CHECK(!sithMulti_ShouldReportDisconnect(0));
        jkPlayer_playerInfos[1] = {2, 2}; // The slot and the transfer can refer to the same peer.
        CHECK(sithMulti_ShouldReportDisconnect(2));
        jkPlayer_playerInfos[1] = {2, 0};
        comes(next, 76);
        tell(next, 76, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(next.m_DisconnectedPeers.empty());
        tell(next, 74, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(next.m_DisconnectedPeers.size() == 1 && next.m_DisconnectedPeers.front() == 2);
        sithNet_bNeedsFullThingSyncForLeaveJoin = sithMulti_newPlayerId = 0;

        // A guest's own connection counts, not the last game's.
        Guest guest;
        tell(guest, 80, how, k_ESteamNetworkingConnectionState_Connected);
        guest.m_hConnection = 81;
        g_bQuit = false;
        comes(guest, 81);
        CHECK(guest.m_waitingForInfo);
        tell(guest, 80, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(guest.m_hConnection == 81 && !guest.m_hostDisconnected && !g_bQuit);
        tell(guest, 81, how, k_ESteamNetworkingConnectionState_Connected);
        CHECK(guest.m_hConnection == k_HSteamNetConnection_Invalid && g_bQuit && g_net.closed[81] == 1);
        CHECK(guest.m_hostDisconnected == (how == k_ESteamNetworkingConnectionState_ClosedByPeer));
    }
    std::printf("GNS connections: %d checks passed\n", g_checks);
    return 0;
}
