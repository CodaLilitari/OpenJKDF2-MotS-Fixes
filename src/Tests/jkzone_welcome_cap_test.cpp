/* Regression test for JK Zone host WelcomePeer / SessionSlotLimit /
 * RealConnectedPlayers / HasFreeSlot extracted from
 * src/Platform/Networking/JKZone/stdComm_JKZone.cpp by
 * run_jkzone_welcome_cap_test.py.
 *
 * Verifies that welcoming a joiner into a <32-player CTF room never truncates
 * jkPlayer_maxPlayers (so CTF start-room walkplayers 16..31 stay visible to
 * SyncPlayers and sithMulti_GetSpawnIdx), while still accurately reporting
 * connected players and enforcing the configured session player cap. */

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define JKPLAYER_NUM_INFOS 32
#define JKZ_VERBOSE(...) ((void)0)

typedef struct jkMultiEntry {
    int numPlayers;
    int maxPlayers;
    int multiModeFlags;
} jkMultiEntry;

typedef struct SithPlayer {
    uint32_t flags;
    uint32_t playerNetId;
} SithPlayer;

static uint32_t jkPlayer_maxPlayers = JKPLAYER_NUM_INFOS;
static int jkGuiNetHost_bIsDedicated = 0;
static int sithMulti_multiModeFlags = 0x20;
static SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];

static struct {
    jkMultiEntry storedEntry;
    std::vector<int> welcomed;
} J;

static std::string g_lastOp;
static int g_lastId = -1;
static jkMultiEntry g_lastEntry;

static void Logf(const char*, ...) {}

static void SendEntry(const char* op, int id, const jkMultiEntry* pEntry)
{
    g_lastOp = op ? op : "";
    g_lastId = id;
    g_lastEntry = *pEntry;
}

/* NATIVE_FUNCTIONS */

int main(void)
{
    int checks = 0;

    // 32-spawn CTF map (0..7 Red, 8..15 Gold, 16..31 Start Room) with a 10-player room cap.
    std::memset(&J.storedEntry, 0, sizeof(J.storedEntry));
    J.welcomed.clear();
    J.storedEntry.maxPlayers = 10;
    jkGuiNetHost_bIsDedicated = 0;
    jkPlayer_maxPlayers = JKPLAYER_NUM_INFOS;
    std::memset(jkPlayer_playerInfos, 0, sizeof(jkPlayer_playerInfos));
    for (uint32_t i = 0; i < JKPLAYER_NUM_INFOS; i++)
        jkPlayer_playerInfos[i].flags = 2;
    jkPlayer_playerInfos[0].flags = 7;
    jkPlayer_playerInfos[0].playerNetId = 1;

    // 1. First joiner welcomed: jkPlayer_maxPlayers MUST stay 32, entry reports 1/10.
    WelcomePeer(2);
    assert(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS);
    assert(g_lastOp == "welcome" && g_lastId == 2);
    assert(g_lastEntry.numPlayers == 1 && g_lastEntry.maxPlayers == 10);
    checks += 4;

    // 2. Fill slots 0..9 (room cap = 10) while slots 10..31 remain empty spawn records.
    for (uint32_t i = 0; i < 10; i++)
    {
        jkPlayer_playerInfos[i].flags = 7;
        jkPlayer_playerInfos[i].playerNetId = i + 1;
    }
    WelcomePeer(11);
    assert(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS);
    assert(g_lastOp == "welcome" && g_lastId == 11);
    assert(g_lastEntry.numPlayers == 10 && g_lastEntry.maxPlayers == 10);
    checks += 4;

    // 3. Vacate slot 9 (9/10 seated): peer 12 admitted, peer 13 rejected while 12 is
    //    pending, then peer 14 admitted once peer 12 is unwelcomed.
    jkPlayer_playerInfos[9].flags = 2;
    jkPlayer_playerInfos[9].playerNetId = 0;

    WelcomePeer(12);
    assert(g_lastEntry.numPlayers == 9 && g_lastEntry.maxPlayers == 10);
    checks += 2;

    WelcomePeer(13);
    assert(g_lastEntry.numPlayers == 10 && g_lastEntry.maxPlayers == 10);
    checks += 2;

    Unwelcome(12);
    WelcomePeer(14);
    assert(g_lastEntry.numPlayers == 9 && g_lastEntry.maxPlayers == 10);
    assert(jkPlayer_maxPlayers == JKPLAYER_NUM_INFOS);
    checks += 3;

    // 4. Dedicated host skips slot 0 in RealConnectedPlayers.
    Unwelcome(14);
    jkGuiNetHost_bIsDedicated = 1;
    assert(RealConnectedPlayers() == 8);
    checks++;

    std::printf("jkzone welcome cap: %d checks passed\n", checks);
    return 0;
}
