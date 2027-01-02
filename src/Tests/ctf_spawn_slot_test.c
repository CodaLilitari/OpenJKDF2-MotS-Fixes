/* Regression test for CTF respawn masks and session player-cap slot admission:
 * extracts production sithMulti_GetSpawnIdx and sithMulti_FindJoinSlot from
 * src/Dss/sithMulti.c via run_ctf_spawn_slot_test.py.
 *
 * Verifies:
 *  1. Standard 32-spawn CTF masks (0x0000FFFF start room 16..31, 0xFFFFFF00 Red 0..7,
 *     0xFFFF00FF Gold 8..15) pick only matching valid spawns.
 *  2. Defense-in-depth when an unpatched peer truncated jkPlayer_maxPlayers to 10:
 *     start-room spawns 16..31 and Gold spawns 8..15 still resolve cleanly.
 *  3. Sparse non-contiguous pInSector maps never modulo-wrap a valid high spawn
 *     into a masked lower slot.
 *  4. Occupied spawn collision avoids live players and cycles to a clear candidate.
 *  5. sithMulti_FindJoinSlot caps admission at idx_13b4_related (e.g. 10) while
 *     keeping jkPlayer_maxPlayers at 32. */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define JKPLAYER_NUM_INFOS 32
#define MULTIMODEFLAG_COOP 0x80
#define SITH_THING_PLAYER 10
#define SITH_TF_DEAD 0x200
#define SITH_TF_DESTROYED 0x400
#define RAYCAST_2 0x2
#define RAYCAST_80 0x80
#define RAYCAST_400 0x400

typedef float flex_t;
typedef double flex_d_t;
typedef int64_t __int64;

typedef struct rdVector3 {
    flex_t x, y, z;
} rdVector3;

typedef struct rdMatrix34 {
    rdVector3 rvec, lvec, uvec, scale;
} rdMatrix34;

typedef struct SithSector {
    int id;
} SithSector;

typedef struct SithPlayer SithPlayer;

typedef struct SithThing {
    int type;
    uint32_t flags;
    flex_t moveSize;
    struct {
        SithPlayer *pPlayer;
    } actorParams;
} SithThing;

struct SithPlayer {
    uint32_t flags;
    uint32_t playerNetId;
    uint32_t respawnMask;
    SithSector *pInSector;
    rdMatrix34 orient;
};

typedef struct SithCollision {
    int type;
    SithThing *pThingCollided;
} SithCollision;

#define SITHCOLLISION_THING 1

static uint32_t jkPlayer_maxPlayers = JKPLAYER_NUM_INFOS;
static int idx_13b4_related = 10;
static uint32_t sithNet_MultiModeFlags = 0;
static SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
static rdVector3 rdroid_zeroVector3 = {0.0f, 0.0f, 0.0f};

static uint32_t g_rng = 0x12345678u;
static double _frand(void)
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return (double)(g_rng & 0xFFFFFFu) / (double)0x1000000u;
}

static SithSector *g_occupiedSector = NULL;
static SithThing g_occupant;
static SithCollision g_col;
static int g_colPopped = 0;

static void sithCollision_SearchForCollisions(
    SithSector *pSector, int a2, const rdVector3 *pPos, const rdVector3 *pDir,
    flex_t dist, flex_t radius, int flags)
{
    (void)a2; (void)pPos; (void)pDir; (void)dist; (void)radius; (void)flags;
    assert(pSector != NULL);
    g_colPopped = 0;
    if (g_occupiedSector && pSector == g_occupiedSector)
    {
        g_col.type = SITHCOLLISION_THING;
        g_col.pThingCollided = &g_occupant;
    }
    else
    {
        g_col.type = 0;
        g_col.pThingCollided = NULL;
    }
}

static SithCollision *sithCollision_PopStack(void)
{
    if (!g_colPopped && g_col.type)
    {
        g_colPopped = 1;
        return &g_col;
    }
    return NULL;
}

static void sithCollision_DecreaseStackLevel(void) {}

/* This CTF fixture supplies only the network mode flags. The co-op core
 * fixture covers the engine's combined local and network mode checks. */
static int sithMulti_IsCoop(void)
{
    return (sithNet_MultiModeFlags & MULTIMODEFLAG_COOP) != 0;
}

/* NATIVE_FUNCTIONS */

static SithSector g_sectors[JKPLAYER_NUM_INFOS];
static int g_checks = 0;

static void SetupSpawns(uint32_t maskPresent)
{
    memset(jkPlayer_playerInfos, 0, sizeof(jkPlayer_playerInfos));
    for (uint32_t i = 0; i < JKPLAYER_NUM_INFOS; i++)
    {
        g_sectors[i].id = (int)i;
        jkPlayer_playerInfos[i].flags = 2;
        if (maskPresent & (1u << i))
            jkPlayer_playerInfos[i].pInSector = &g_sectors[i];
    }
}

int main(void)
{
    SithPlayer localPlayer;
    SithThing localThing;
    memset(&localPlayer, 0, sizeof(localPlayer));
    memset(&localThing, 0, sizeof(localThing));
    localThing.type = SITH_THING_PLAYER;
    localThing.moveSize = 0.05f;
    localThing.actorParams.pPlayer = &localPlayer;

    g_occupant.type = SITH_THING_PLAYER;
    g_occupant.flags = 0;

    /* 1. Standard 32-spawn CTF map (DralCTF / JK1CTF):
     *    0..7 Red, 8..15 Gold, 16..31 Start Room */
    SetupSpawns(0xFFFFFFFFu);
    jkPlayer_maxPlayers = 32;
    sithNet_MultiModeFlags = 0;

    localPlayer.respawnMask = 0x0000FFFFu;
    for (int i = 0; i < 128; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx >= 16 && idx <= 31);
        g_checks++;
    }

    localPlayer.respawnMask = 0xFFFFFF00u;
    for (int i = 0; i < 64; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx >= 0 && idx <= 7);
        g_checks++;
    }

    localPlayer.respawnMask = 0xFFFF00FFu;
    for (int i = 0; i < 64; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx >= 8 && idx <= 15);
        g_checks++;
    }

    /* 2. Defense-in-depth against an unpatched host that sent jkPlayer_maxPlayers = 10 */
    jkPlayer_maxPlayers = 10;
    localPlayer.respawnMask = 0x0000FFFFu;
    for (int i = 0; i < 64; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx >= 16 && idx <= 31);
        g_checks++;
    }

    int sawHighGold = 0;
    localPlayer.respawnMask = 0xFFFF00FFu;
    for (int i = 0; i < 64; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx >= 8 && idx <= 15);
        if (idx >= 10) sawHighGold = 1;
        g_checks++;
    }
    assert(sawHighGold);
    g_checks++;

    /* 3. Sparse map (0..7 present, 8..15 NULL, 16..23 present): must never wrap 16..23 % 8 -> 0..7 */
    SetupSpawns(0x00FF00FFu);
    jkPlayer_maxPlayers = 32;
    localPlayer.respawnMask = 0x0000FFFFu;
    for (int i = 0; i < 64; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx >= 16 && idx <= 23);
        g_checks++;
    }

    /* 4. Occupied spawn avoidance: if start-room slot 16 is occupied and only 16 & 17 are unmasked, pick 17 */
    SetupSpawns(0xFFFFFFFFu);
    jkPlayer_maxPlayers = 32;
    localPlayer.respawnMask = ~(uint32_t)((1u << 16) | (1u << 17));
    g_occupiedSector = &g_sectors[16];
    for (int i = 0; i < 32; i++)
    {
        int idx = sithMulti_GetSpawnIdx(&localThing);
        assert(idx == 17);
        g_checks++;
    }
    g_occupiedSector = NULL;

    /* 5. sithMulti_FindJoinSlot enforces session cap (10) while jkPlayer_maxPlayers == 32 */
    SetupSpawns(0xFFFFFFFFu);
    jkPlayer_maxPlayers = 32;
    idx_13b4_related = 10;
    jkPlayer_playerInfos[0].flags = 7;
    jkPlayer_playerInfos[0].playerNetId = 1;
    assert(sithMulti_FindJoinSlot() == 1);
    g_checks++;

    for (uint32_t i = 0; i < 10; i++)
    {
        jkPlayer_playerInfos[i].flags = 7;
        jkPlayer_playerInfos[i].playerNetId = i + 1;
    }
    /* Slots 10..31 are empty walkplayer spawn records, NOT joinable slots! */
    assert(sithMulti_FindJoinSlot() == -1);
    g_checks++;

    /* Vacating slot 5 makes slot 5 joinable again */
    jkPlayer_playerInfos[5].flags = 2;
    jkPlayer_playerInfos[5].playerNetId = 0;
    assert(sithMulti_FindJoinSlot() == 5);
    g_checks++;

    /* Uncapped session (idx_13b4_related == 0) allows slot 10 when 0..9 are full */
    jkPlayer_playerInfos[5].flags = 7;
    jkPlayer_playerInfos[5].playerNetId = 6;
    idx_13b4_related = 0;
    assert(sithMulti_FindJoinSlot() == 10);
    g_checks++;

    /* A playing host and 31 guests fit when both the map and room have 32 slots. */
    SetupSpawns(0xFFFFFFFFu);
    jkPlayer_maxPlayers = JKPLAYER_NUM_INFOS;
    idx_13b4_related = 32;
    for (int i = 0; i < 32; ++i)
    {
        assert(sithMulti_FindJoinSlot() == i);
        g_checks++;
        jkPlayer_playerInfos[i].flags = 7;
        jkPlayer_playerInfos[i].playerNetId = i + 1;
    }
    assert(sithMulti_FindJoinSlot() == -1);
    g_checks++;
    jkPlayer_playerInfos[31].flags = 2;
    jkPlayer_playerInfos[31].playerNetId = 0;
    assert(sithMulti_FindJoinSlot() == 31);
    g_checks++;

    /* Map with fewer spawns than cap never allocates past jkPlayer_maxPlayers */
    SetupSpawns(0x000000FFu);
    jkPlayer_maxPlayers = 8;
    idx_13b4_related = 16;
    for (uint32_t i = 0; i < 8; i++)
    {
        jkPlayer_playerInfos[i].flags = 7;
        jkPlayer_playerInfos[i].playerNetId = i + 1;
    }
    assert(sithMulti_FindJoinSlot() == -1);
    g_checks++;

    printf("ctf spawn & slot cap: %d checks passed\n", g_checks);
    return 0;
}
