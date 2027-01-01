/* Asset-free host regression harness for Online SP Co-op core logic.
 *
 * Production functions from src/Gameplay/jkCoop.c, src/Dss/sithMulti.c,
 * src/Main/jkEpisode.c and the DSS handlers are extracted into temporary
 * .inc files by src/Tests/run_coop_test.py and compiled here under ASan+UBSan
 * (with leak detection enabled).
 */
#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define __strcmpi _stricmp
#else
#include <strings.h>
#define __strcmpi strcasecmp
#endif

static int g_checks = 0;

#define CHECK(cond) do { \
    ++g_checks; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL coop_core_test line %d: %s\n", __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

#define CHECK_NEAR(actual, expected, eps) do { \
    double _a = (double)(actual); \
    double _e = (double)(expected); \
    CHECK(fabs(_a - _e) <= (eps)); \
} while (0)

#define QOL_IMPROVEMENTS 1

typedef float flex32_t;
typedef double flex_t;
typedef uint16_t char16_t;

typedef struct rdVector2 { flex_t x, y; } rdVector2;
typedef struct rdVector3 { flex_t x, y, z; } rdVector3;
typedef struct rdVector3i { int32_t x, y, z; } rdVector3i;
typedef struct rdMatrix34 { rdVector3 rvec, lvec, uvec, scale; } rdMatrix34;

#include "production_enums.h"

/* Minimal struct layouts matching the production fields referenced by the
 * extracted jkCoop, sithMulti, sithDSSThing, and sithDSS functions. */
enum {
    JKPLAYER_NUM_INFOS = 32,
    SITHBIN_NUMBINS = 200,
    SITHBIN_FISTS = 1,
    SITHBIN_F_JUMP = 21,
    SITHBIN_F_PULL = 24,
    SITHBIN_BACTATANK = 40,
    SITHBIN_FIELDLIGHT = 42,
    SITHBIN_SHIELDS = 60,
    SITHBIN_PLAYER_SEX = 67,
    SITHBIN_MAXMANA = 69,
    SITHBIN_EWEB_ROUNDS = 92,
    SITHBIN_MOTS_FISTS = 121,
    ITEMINFO_WEAPON = 4,
    SITHINVENTORY_TYPE_NOT_CARRIED_BETWEEN_LEVELS = 0x40,
    SITHBIN_MOTS_NONE = 120,
    SITHINVENTORY_ITEM_ACTIVATED = 2,
    SITHINVENTORY_ITEM_AVAILABLE = 4,
    RAYCAST_80 = 0x80,
    SITHBIN_KEYIMPERIAL = 43,
    SITHBIN_PRYBAR = 56,
    SITHBIN_SECRETS = 70,
    SITHBIN_MAXSECRETS = 71,
    SITHBIN_STRINGOFFS = 99,
    SITHBIN_GOAL00 = 100,
    SITH_THING_PLAYER = 10,
    SITH_THING_ACTOR = 2,
    SITH_THING_WEAPON = 3,
    SITH_THING_CORPSE = 9,
    SITH_MT_NONE = 0,
    SITH_MT_PHYSICS = 1,
    SITH_MT_PATH = 2,
    SITH_CT_AI = 1,
    SITH_TF_INVULN = 0x100,
    SITH_TF_DEAD = 0x200,
    SITH_TF_DESTROYED = 0x800,
    SITH_TF_DISABLED = 0x80000,
    SITH_AF_BOSS = 0x2000,
    SITH_AF_NOTARGET = 0x8000,
    SITH_AF_FALLKILLED = 0x100000,
    SITH_AF_IMMOBILE = 0x40000,
    SITH_AF_CONTROLSDISABLED = 0x200000,
    SITH_AF_NOIDLECAMERA = 0x800000,
    SITH_AF_FREEZE_MOVEMENT = 0x8000000,
    SITH_SECTOR_FALLDEATH = 0x400,
    SITH_SECTOR_UNDERWATER = 0x2,
    SITH_SECTOR_USETHRUST = 0x8,
    SITH_ATTACH_SURFACE = 0x1,
    SITH_ATTACH_THINGFACE = 0x2,
    SITH_ATTACH_THING = 0x4,
    SITH_SURFACE_SCROLLING = 0x800,
    SITHAI_MODE_MOVING = 0x02,
    SITHAI_MODE_TURNING = 0x04,
    SITHAI_MODE_FLEEING = 0x10,
    SITHAI_MODE_SLEEPING = 0x1000,
    SITHCOLLISION_THING = 0x1,
    SITHCOLLISION_WORLD = 0x2,
    RAYCAST_1 = 0x1,
    RAYCAST_2 = 0x2,
    RAYCAST_10 = 0x10,
    RAYCAST_400 = 0x400,
    RAYCAST_800 = 0x800,
    RAYCAST_2000 = 0x2000,
    DSS_AISTATUS = 59
};

typedef struct SithInventoryItem {
    int32_t binNum;
    flex_t amount;
    int32_t state;
    flex_t binWait;
} SithInventoryItem;

typedef struct SithSector {
    int32_t id;
    uint32_t flags;
    rdVector3 center;
    rdVector3 thrust;
} SithSector;

typedef struct SithAIClass {
    int32_t index;
    flex_t alignment;
    int32_t numEntries;
} SithAIClass;

typedef struct SithAIInstinctState {
    uint32_t nextUpdate;
    flex_t param0, param1, param2, param3;
} SithAIInstinctState;

typedef struct SithThing SithThing;
typedef struct SithPlayer SithPlayer;

typedef struct SithAIControlBlock {
    SithThing* thing;
    SithAIClass* pClass;
    uint32_t flags;
    SithAIInstinctState aInstinctStates[16];
    uint32_t numInstincts;
    uint32_t nextUpdate;
    rdVector3 goalLVec;
    rdVector3 movePos;
    flex_t moveSpeed;
    SithThing* pFleeFromThing;
    SithThing* pDistractor;
    rdVector3 field_1D4;
    int32_t field_1E0;
    rdVector3 field_1F8;
    uint32_t field_204;
    SithThing* pMoveThing;
    rdVector3 movepos;
    int32_t field_224;
    rdVector3 field_23C;
    uint32_t field_248;
    rdVector3 position;
    rdVector3 orient;
    uint32_t field_288;
    uint32_t field_28C;
    uint32_t loadedFrames;
    uint32_t sizeFrames;
    rdVector3* aFrames;
} SithAIControlBlock;

typedef struct SithActorInfo {
    uint32_t flags;
    flex_t health;
    flex_t maxHealth;
    SithPlayer* pPlayer;
} SithActorInfo;

typedef struct SithPhysicsInfo {
    uint32_t flags;
    rdVector3 vel;
} SithPhysicsInfo;

typedef struct SithPathMoveInfo {
    uint32_t flags;
    rdVector3 vel;
    uint32_t sentinel;
    uint32_t loadedFrames;
} SithPathMoveInfo;

/* Of the level's scripts, what jkCoop_TickOneManLift needs. */
typedef struct SithCogSymbol { struct { int32_t data[1]; } val; } SithCogSymbol;
typedef struct SithCogSymbolTable { SithCogSymbol* aSymbols; } SithCogSymbolTable;
typedef struct SithCogSymbolRef { int32_t hash; } SithCogSymbolRef;
typedef struct SithCogScript { const char* name; SithCogSymbolRef aSymRefs[8]; uint32_t numSymbolRefs; } SithCogScript;
typedef struct sithCog { uint32_t flags, trigId, senderId; const SithCogScript* pScript; SithCogSymbolTable* pSymbolTable; } sithCog;
typedef struct tHashTable { const char* name; SithCogScript* script; } tHashTable;

typedef struct SithSurface {
    uint32_t flags;
} SithSurface;

struct SithThing {
    struct sithCog* pCog;
    uint32_t flags;
    uint32_t idx;
    uint32_t guid;
    uint32_t type;
    uint32_t moveType;
    uint32_t controlType;
    int32_t msecLifeLeft;
    flex_t moveSize;
    uint32_t attach_flags;
    SithThing* attachedThing;
    SithSurface* attachedSurface;
    SithSector* sector;
    uint32_t signature;
    SithThing* pTemplate;
    SithThing* pParent;
    uint32_t parentSignature;
    rdMatrix34 orient;
    rdVector3 position;
    SithActorInfo actorParams;
    union {
        SithPhysicsInfo physicsParams;
        SithPathMoveInfo trackParams;
    };
    SithAIControlBlock* actor;
    SithAIClass* pClass;
    void* playerInfo;
    int32_t curframe, goalframe;
};

struct SithPlayer {
    uint32_t flags;
    uint32_t playerNetId;
    uint32_t msecLastCommTime;
    SithInventoryItem aItems[SITHBIN_NUMBINS];
    int32_t curItemID;
    int32_t curWeaponID;
    int32_t curPower;
    SithThing* pLocalPlayer;
    rdMatrix34 orient;
    SithSector* pInSector;
    int32_t numKills;
    int32_t numKilled;
    int32_t numSuicides;
    int32_t score;
};

typedef struct SithWorld {
    char map_jkl_fname[32];
    SithSector* aSectors;
    int32_t numSectors;
    SithAIClass* aAIClasses;
    int32_t numAIClasses;
    SithThing* aThings;
    int32_t numThings;
    sithCog* aCogs;
    int32_t numCogs;
} SithWorld;

typedef struct SithCollision {
    flex_t distance;
    uint32_t type;
    SithThing* pThingCollided;
} SithCollision;

typedef struct SithMessage {
    struct {
        int32_t flag_maybe;
        int32_t cogMsgId;
        int32_t msg_size;
        int32_t idx;
    } netMsg;
    uint8_t pktData[4096];
} SithMessage;

/* Wire-layout mirror of jkMultiEntry (must stay 240 bytes, multiModeFlags at 0xE4). */
#pragma pack(push, 4)
typedef struct TestJkMultiEntry {
    uint32_t guid[4];
    int32_t maxPlayers;
    int32_t numPlayers;
    char16_t serverName[32];
    char episodeGobName[32];
    char mapJklFname[32];
    char16_t wPassword[32];
    int32_t sessionFlags;
    int32_t checksumSeed;
    int32_t field_E0;
    int32_t multiModeFlags;
    int32_t tickRateMs;
    int32_t maxRank;
} TestJkMultiEntry;
#pragma pack(pop)

/* Mirror jkCoop.h constants & structs directly from production header. */
#include "jkCoop_defs.h"

/* NetMsg macros matching src/Dss/sithMulti.h */
static SithMessage sithComm_netMsgTmp;
#define NETMSG_START uint8_t* craftingPacket = &sithComm_netMsgTmp.pktData[0];
#define NETMSG_PUSHU8(x)  do { uint8_t  _v = (uint8_t)(x);  memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_PUSHU16(x) do { uint16_t _v = (uint16_t)(x); memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_PUSHS16(x) do { int16_t  _v = (int16_t)(x);  memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_PUSHU32(x) do { uint32_t _v = (uint32_t)(x); memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_PUSHS32(x) do { int32_t  _v = (int32_t)(x);  memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_PUSHF32(x) do { flex32_t _v = (flex32_t)(x); memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_PUSHVEC3(x) do { rdVector3 _v = (x); memcpy(craftingPacket, &_v, sizeof(_v)); craftingPacket += sizeof(_v); } while (0)
#define NETMSG_END(msgid) do { \
    sithComm_netMsgTmp.netMsg.flag_maybe = 0; \
    sithComm_netMsgTmp.netMsg.cogMsgId = (msgid); \
    sithComm_netMsgTmp.netMsg.msg_size = (int32_t)(craftingPacket - &sithComm_netMsgTmp.pktData[0]); \
} while (0)

#define NETMSG_IN_START(x) \
    const uint8_t* _readingPacket = &(x)->pktData[0]; \
    const uint8_t* _readingEnd = &(x)->pktData[0] + (x)->netMsg.msg_size; \
    (void)_readingEnd;

static inline uint8_t _pop_u8(const uint8_t** p) { uint8_t v = 0; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }
static inline uint16_t _pop_u16(const uint8_t** p) { uint16_t v = 0; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }
static inline int16_t _pop_s16(const uint8_t** p) { int16_t v = 0; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }
static inline uint32_t _pop_u32(const uint8_t** p) { uint32_t v = 0; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }
static inline int32_t _pop_s32(const uint8_t** p) { int32_t v = 0; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }
static inline flex32_t _pop_f32(const uint8_t** p) { flex32_t v = 0; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }
static inline rdVector3 _pop_vec3(const uint8_t** p) { rdVector3 v = {0,0,0}; memcpy(&v, *p, sizeof(v)); *p += sizeof(v); return v; }

#define NETMSG_POPU8()   _pop_u8(&_readingPacket)
#define NETMSG_POPU16()  _pop_u16(&_readingPacket)
#define NETMSG_POPS16()  _pop_s16(&_readingPacket)
#define NETMSG_POPU32()  _pop_u32(&_readingPacket)
#define NETMSG_POPS32()  _pop_s32(&_readingPacket)
#define NETMSG_POPF32()  _pop_f32(&_readingPacket)
#define NETMSG_POPVEC3() _pop_vec3(&_readingPacket)
#define NETMSG_BYTES_LEFT() ((_readingPacket <= _readingEnd) ? (size_t)(_readingEnd - _readingPacket) : 0u)
#define NETMSG_IN_LEFT(msg) ((intptr_t)((&(msg)->pktData[0] + (msg)->netMsg.msg_size) - _readingPacket))

/* Global state and minimal deterministic stubs for extracted production code. */
#define _memset memset
#define _memcpy memcpy
#define SITH_ALLOC(sz) malloc(sz)
#define SITH_FREE(ptr) free(ptr)
#define stdPlatform_Printf(...) ((void)0)

#define SITHBIN_FP_START (Main_bMotsCompat ? 19 : 20)
#define SITHBIN_FP_END (Main_bMotsCompat ? 39 : 34)
static uint32_t g_submodeFlags, stdComm_dplayIdSelf;
static struct { uint32_t flags; } sithInventory_g_aTypes[SITHBIN_NUMBINS];
static int Main_bMotsCompat = 0;
static int jkPlayer_setDiff = 1;
static int sithNet_isMulti = 0;
static int sithNet_isServer = 0;
static int sithNet_serverNetId = 1;
static int sithNet_bSyncScores = 0;
static uint32_t sithMulti_multiModeFlags = 0;
static uint32_t sithNet_MultiModeFlags = 0;
static uint32_t sithMessage_g_outputstream = 0;
static uint32_t jkPlayer_maxPlayers = 4;
static int playerThingIdx = 0;
static int jkGuiNetHost_bIsDedicated = 0;
static SithPlayer jkPlayer_playerInfos[32];
static SithThing* sithPlayer_g_pLocalPlayerThing = NULL;
static SithWorld* sithWorld_g_pCurrentWorld = NULL;

static SithPlayer* sithPlayer_g_pLocalPlayer = NULL;
static int Main_bHeadless = 0;
static int sithMulti_quitGameState;
static uint32_t sithMulti_msecQuitGameTime;
static uint32_t g_clock;
static uint32_t stdPlatform_GetTimeMsec(void) { return g_clock; }
static void jkCoop_SleepMs(uint32_t ms) { g_clock += ms; }
static uint32_t sithMessage_g_inputstream, sithTime_g_msecGameTime;
static SithMessage* queuedReady;
static int sithMessage_ProcessMessages(void);
/* The legacy drain discards every pending packet without dispatching. */
#define stdComm_DoReceive() ((void)(queuedReady = NULL))
static void jkCoop_SyncLevelBaselineTo(int idTo) { (void)idTo; }
static int g_sentMessages = 0;
static int g_recipient;
static int g_stream;
static struct { int32_t id; uint8_t data[16]; } g_sent[8]; /* the last few, by number */
static int g_noSector = 0;
static int g_floorQuery, g_noFloor, g_stackDepth, g_occupancyQuery;
static SithSector* g_candidateSector;
static int g_lastSweepFlags = 0;
static int g_positionOccupied = 0;
static SithThing g_blocker;
static int g_setSectorCalls = 0;
static SithSector* g_lastSetSector = NULL;
static int g_collisionBlockCount = 0;
static int g_collisionPopIndex = 0;
static SithCollision g_collisionHit;

static void sithComm_SendMsgToPlayer(SithMessage* msg, int idTo, int stream, int flags)
{
    (void)flags;
    g_recipient = idTo;
    g_stream = stream;
    g_sent[g_sentMessages % 8].id = msg->netMsg.cogMsgId;
    memcpy(g_sent[g_sentMessages % 8].data, msg->pktData, sizeof(g_sent[0].data));
    ++g_sentMessages;
}

static void rdVector_Zero3(rdVector3* v) { v->x = 0.0; v->y = 0.0; v->z = 0.0; }
static void rdVector_Copy3(rdVector3* dst, const rdVector3* src) { *dst = *src; }
static void rdVector_Scale3(rdVector3* dst, const rdVector3* src, flex_t s) { dst->x = src->x * s; dst->y = src->y * s; dst->z = src->z * s; }
static void rdVector_Add3(rdVector3* dst, const rdVector3* a, const rdVector3* b) { dst->x = a->x + b->x; dst->y = a->y + b->y; dst->z = a->z + b->z; }
static void rdVector_Sub3(rdVector3* dst, const rdVector3* a, const rdVector3* b) { dst->x = a->x - b->x; dst->y = a->y - b->y; dst->z = a->z - b->z; }
static void rdVector_Add3Acc(rdVector3* a, const rdVector3* b) { a->x += b->x; a->y += b->y; a->z += b->z; }
static void rdVector_Sub3Acc(rdVector3* a, const rdVector3* b) { a->x -= b->x; a->y -= b->y; a->z -= b->z; }
static flex_t rdVector_Len3(const rdVector3* v) { return sqrt(v->x * v->x + v->y * v->y + v->z * v->z); }
static void rdMatrix_ExtractAngles34(const rdMatrix34* m, rdVector3* out) { (void)m; out->x = 0.0; out->y = 90.0; out->z = 0.0; }

static void sithThing_SetSector(SithThing* pThing, SithSector* pSector, int a3)
{
    (void)a3;
    pThing->sector = pSector;
    g_lastSetSector = pSector;
    ++g_setSectorCalls;
}

static SithSector* sithSector_GetPtrFromIdx(int idx)
{
    if (!sithWorld_g_pCurrentWorld || idx < 0 || idx >= sithWorld_g_pCurrentWorld->numSectors)
        return NULL;
    return &sithWorld_g_pCurrentWorld->aSectors[idx];
}

static SithSector* sithSector_FindSectorAtPos(SithWorld* w, const rdVector3* pos)
{
    (void)pos;
    if (g_noSector || !w || w->numSectors <= 0)
        return NULL;
    return g_candidateSector ? g_candidateSector : &w->aSectors[0];
}

static void sithCollision_SearchForCollisions(SithSector* sec, SithThing* mover, rdVector3* pos, rdVector3* dir, flex_t dist, flex_t rad, int flags)
{
    (void)sec; (void)mover; (void)pos; (void)dir; (void)dist; (void)rad; (void)flags;
    g_collisionPopIndex = 0;
    ++g_stackDepth;
    g_occupancyQuery = dist == 0 && (flags & RAYCAST_400);
    g_floorQuery = (flags & RAYCAST_10) && dir->z < 0.0;
    if (dist > 0.0 && !g_floorQuery)
        g_lastSweepFlags = flags;
}

static SithCollision* sithCollision_PopStack(void)
{
    if (g_floorQuery)
    {
        if (g_noFloor || g_collisionPopIndex++)
            return NULL;
        g_collisionHit.type = SITHCOLLISION_WORLD;
        g_collisionHit.pThingCollided = NULL;
        return &g_collisionHit;
    }
    if (g_collisionBlockCount > 0 && g_collisionPopIndex == 0)
    {
        ++g_collisionPopIndex;
        --g_collisionBlockCount;
        g_collisionHit.type = SITHCOLLISION_WORLD;
        g_collisionHit.pThingCollided = NULL;
        return &g_collisionHit;
    }
    if (g_occupancyQuery && g_positionOccupied && g_collisionPopIndex == 0)
    {
        ++g_collisionPopIndex;
        g_blocker.type = SITH_THING_ACTOR;
        g_collisionHit.type = SITHCOLLISION_THING;
        g_collisionHit.pThingCollided = &g_blocker;
        return &g_collisionHit;
    }
    return NULL;
}

static void sithCollision_DecreaseStackLevel(void) { --g_stackDepth; }

/* Thing lookup table for ProcessAIStatus tests */
static SithThing* g_lookupThings[8];
static int g_lookupCount = 0;

static SithThing* sithThing_GetThingByIndex(int idx)
{
    for (int i = 0; i < g_lookupCount; ++i)
        if (g_lookupThings[i] && (int)g_lookupThings[i]->idx == idx)
            return g_lookupThings[i];
    return NULL;
}

static SithThing* sithThing_GetGuidThing(int guid)
{
    for (int i = 0; i < g_lookupCount; ++i)
        if (g_lookupThings[i] && (int)g_lookupThings[i]->guid == guid)
            return g_lookupThings[i];
    return NULL;
}

/* The adjoining modules have their own world tests. */
static int sithMulti_bPartyOver, g_starting;
static void jkCoopStart_Reset(void) { g_starting = 0; }
static void jkCoopFoes_Reset(void) {}
static void jkCoopLook_ResetLevel(void) {}
static void jkCoopEntry_Reset(void) {}
static int jkCoopEntry_GetMate(void) { return -1; }
static void jkCoopEntry_SendFights(int idTo) { (void)idTo; }
static void jkCoopEntry_SetFights(uint32_t mask) { (void)mask; }
static int sithWeapon_8BD024 = -1;
static void jkCoopLoadout_TakeInHand(SithThing* player, SithPlayer* slot, int weapon)
{
    (void)player;
    slot->curWeaponID = weapon;
}
static void jkCoopLoadout_SendWeapons(int idTo) { (void)idTo; }
static int jkCoopStart_IsRunning(void) { return g_starting; }
static int g_sender = -1;
static void jkCoopActor_SetSender(int num) { g_sender = num; }

/* The handlers that move cameras and level geometry only count here. */
static int g_handled;
static int jkCoop_ProcessCutscene(SithMessage* msg) { (void)msg; ++g_handled; return 1; }
static int jkCoop_ProcessLevelVerb(SithMessage* msg) { (void)msg; ++g_handled; return 1; }
static int jkCoopShow_Process(SithMessage* msg) { (void)msg; ++g_handled; return 1; }
static int jkCoopFoes_Process(SithMessage* msg) { (void)msg; ++g_handled; return 1; }
static int jkCoopVerbs_Process(SithMessage* msg) { (void)msg; ++g_handled; return 1; }
static int g_teleports;
static void jkCoop_TeleportLocalPlayerTo(SithSector* s, const rdVector3* pos, const rdVector3* pyr)
{
    (void)s; (void)pos; (void)pyr;
    ++g_teleports;
}

/* What it keeps of a level is coop_late_join_test's. */
static void jkCoop_ForgetLevel(void) {}

/* A level's scripts by name, or the one that a test names itself. */
static SithCogScript levelScripts[] = {{.name = "s1l1_endlevel.cog"}, {.name = "s1l2_endlevel.cog"}, {.name = "s2l1_endlevel.cog"},
                                       {.name = "s2l4_endlevel.cog"}, {.name = "force_well.cog"}, {.name = "force_jump.cog"}};
static tHashTable* sithCog_g_pHashtable;
static SithCogScript* stdHashtbl_Find(tHashTable* table, const char* name)
{
    if (table) return strcmp(table->name, name) ? NULL : table->script;
    for (size_t i = 0; i < sizeof(levelScripts) / sizeof(levelScripts[0]); ++i)
        if (!strcmp(levelScripts[i].name, name)) return &levelScripts[i];
    return NULL;
}
static int g_pathMoves;
static void sithTrackThing_MoveToFrame(SithThing* thing, int frame, flex_t speed)
{
    (void)speed;
    thing->goalframe = frame;
    thing->trackParams.flags = 1;
}
static void sithDSSThing_PathMove(SithThing* thing, int16_t frame, flex_t speed, int moveType, int idTo, int outstream)
{
    (void)thing; (void)frame; (void)speed; (void)moveType; (void)idTo; (void)outstream;
    ++g_pathMoves;
}

static SithSector* sithCollision_FindSectorInRadius(SithSector* sec, rdVector3* from, rdVector3* to, flex_t radius)
{
    (void)from; (void)to; (void)radius;
    if (g_noSector) return NULL;
    return g_candidateSector ? g_candidateSector : sec;
}
static void rdVector_ScaleAdd3Acc(rdVector3* pos, const rdVector3* dir, flex_t n)
{
    pos->x += dir->x * n; pos->y += dir->y * n; pos->z += dir->z * n;
}
static char16_t* jkCog_FindText(int id) { (void)id; return NULL; }
static void jkDev_PrintUniString(char16_t* str) { (void)str; }
static int sithPlayer_GetPlayerNum(int id) { return id - 1; }
static int g_sightedBy;
static void sithCog_ThingSendMessage(SithThing* thing, int source, int msg)
{
    (void)thing; (void)source;
    if (msg == SITH_MESSAGE_SIGHTED) g_sightedBy = g_sender;
}
static void sithInventory_SetInventory(SithThing* t, int bin, flex_t amount);

/* Include extracted real production functions */
#include "actual_sithmulti_coop.inc"
#include "actual_jkcoop_core.inc"
#include "actual_movetopos.inc"
#include "actual_aistatus.inc"

typedef int32_t jkEpisodeTypeFlags_t;
#define MULTI_NEXTLEVEL_DELAY_MS 10000
#define Windows_GameErrorMsgbox(...) abort()
static void jkDSS_SendSetSaberInfo2(SithThing* thing) { (void)thing; }
static void jkDSS_SendSetSaberInfo(SithThing* thing) { (void)thing; }
#include "actual_campaign.inc"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wparentheses" // the engine's own sithThing_CanSync
#include "actual_startup_things.inc"
#pragma GCC diagnostic pop

/* The few numbers that a level's script hands to SetInv. */
static const sithCog* sithCog_g_pMasterCog;
typedef double cog_flex_t;
static SithThing* cogThing;
static uint32_t cogBin;
static cog_flex_t cogAmount;
static cog_flex_t sithCogExec_PopFlex(sithCog* cog) { (void)cog; return cogAmount; }
static int sithCogExec_PopInt(sithCog* cog) { (void)cog; return (int)cogBin; }
static SithThing* sithCogExec_PopThing(sithCog* cog) { (void)cog; return cogThing; }
static uint32_t sithInventory_SelectWeaponFollowing(uint32_t bin) { return bin + SITHBIN_MOTS_NONE; }
static void sithInventory_SetInventory(SithThing* t, int bin, flex_t amount) { t->actorParams.pPlayer->aItems[bin].amount = amount; }
static flex_t sithInventory_GetInventory(SithThing* t, int bin) { return t->actorParams.pPlayer->aItems[bin].amount; }
static int cogPushed;
static void sithCogExec_PushInt(sithCog* cog, int value) { (void)cog; cogPushed = value; }
/* Capture the value a campaign verb pushes onto the script stack. */
typedef struct { sithCog* pCog; int slot, kind; flex_t result; } jkCoopCall;
static int jkCoopVerbs_Give(jkCoopCall* call, flex_t val) { call->result = val; return 1; }
#include "actual_loadout_timers.inc"

static int sithMessage_ProcessMessages(void)
{
    if (!queuedReady || !(sithMessage_g_inputstream & 1))
        return 0;
    SithMessage* packet = queuedReady;
    queuedReady = NULL;
    CHECK(sithMessage_g_outputstream & 1);
    return jkCoop_ProcessReady(packet);
}

static void reset_env(void)
{
    g_recipient = g_stream = 0;
    Main_bMotsCompat = 0;
    g_submodeFlags = 0;
    memset(sithInventory_g_aTypes, 0, sizeof(sithInventory_g_aTypes));
    jkPlayer_setDiff = 1;
    sithNet_isMulti = 0;
    sithNet_isServer = 0;
    sithNet_serverNetId = 1;
    sithNet_bSyncScores = 0;
    sithMulti_bCampaign = g_starting = 0;
    sithMulti_multiModeFlags = 0;
    sithNet_MultiModeFlags = 0;
    sithMessage_g_outputstream = 0;
    jkPlayer_maxPlayers = 4;
    playerThingIdx = 0;
    jkGuiNetHost_bIsDedicated = 0;
    memset(jkPlayer_playerInfos, 0, sizeof(jkPlayer_playerInfos));
    sithPlayer_g_pLocalPlayerThing = NULL;
    sithWorld_g_pCurrentWorld = NULL;
    g_sentMessages = 0;
    g_setSectorCalls = 0;
    g_lastSetSector = NULL;
    g_collisionBlockCount = 0;
    g_noSector = g_positionOccupied = g_lastSweepFlags = 0;
    g_noFloor = g_floorQuery = g_stackDepth = 0;
    g_candidateSector = NULL;
    g_clock = 0;
    queuedReady = NULL;
    sithMessage_g_inputstream = 0;
    jkEpisode_mLoad = (jkEpisodeLoad){0};
    sithTime_g_msecGameTime = sithMulti_msecQuitGameTime = 0;
    sithMulti_quitGameState = 0;
    s_fnUiIntermissionReady = NULL;
    s_fnUiStoryVote = NULL;
    sithPlayer_g_pLocalPlayer = NULL;
    g_lookupCount = 0;
    s_cfgInitialized = 0;
    jkCoop_ResetSession();
}

static SithMessage host_end_level(int row, int path)
{
    int before = g_sentMessages;
    sithNet_isServer = 1;
    jkEpisode_mLoad.currentEpisodeEntryIdx = row;
    jkDSS_SendEndLevelEx(path);
    CHECK(g_sentMessages == before + 3);
    CHECK(sithComm_netMsgTmp.netMsg.cogMsgId == DSS_ENDLEVEL);
    CHECK(sithMulti_quitGameState == 1);
    SithMessage msg = sithComm_netMsgTmp;
    msg.netMsg.idx = sithNet_serverNetId;
    sithNet_isServer = 0;
    sithMulti_quitGameState = 0;
    sithMulti_msecQuitGameTime = 0;
    jkCoop_SetPendingEndLevelPath(!path);
    return msg;
}

static void reject_end_level(SithMessage msg)
{
    int row = jkEpisode_mLoad.currentEpisodeEntryIdx;
    int path = jkCoop_GetPendingEndLevelPath();
    CHECK(!jkDSS_ProcessEndLevel(&msg));
    CHECK(jkEpisode_mLoad.currentEpisodeEntryIdx == row);
    CHECK(jkCoop_GetPendingEndLevelPath() == path);
    CHECK(sithMulti_quitGameState == 0 && sithMulti_msecQuitGameTime == 0);
}

static void test_campaign_end_level(void)
{
    // Reduced episode graphs. A repeated number need not mean the same JKL,
    // and two branches may use the very same JKL with different successors.
    jkEpisodeEntry rows[] = {
        {.lineNum=10,  .level=1,  .type=1, .fileName="intro.smk", .gotoA=11},
        {.lineNum=11,  .level=1,  .fileName="01NarShadda.jkl", .gotoA=12, .gotoB=11},
        {.lineNum=12,  .level=1,  .type=1, .fileName="outro.smk", .gotoA=20},
        {.lineNum=20,  .level=2,  .fileName="02NarShadda.jkl"},
        {.lineNum=120, .level=6,  .fileName="s2l2a_katraasii.jkl", .gotoA=130},
        {.lineNum=130, .level=6,  .fileName="s2l2b_katraasii.jkl", .gotoA=140},
        {.lineNum=140, .level=7,  .fileName="next.jkl"},
        {.lineNum=190, .level=19, .fileName="19B.jkl", .gotoA=200},
        {.lineNum=200, .level=20, .fileName="20ABoc.jkl"},
        {.lineNum=640, .level=19, .fileName="19b.jkl", .gotoA=650, .gotoB=640},
        {.lineNum=650, .level=20, .fileName="20BBoc.jkl"},
    };
    reset_env();
    sithNet_isMulti = 1;
    sithMulti_SetCoopMode(1);
    jkEpisode_mLoad.paEntries = rows;
    jkEpisode_mLoad.numSeq = (int)(sizeof(rows) / sizeof(rows[0]));
    SithWorld world = {.map_jkl_fname="01narshadda.jkl"};
    sithWorld_g_pCurrentWorld = &world;
    SithMessage first = host_end_level(1, 1);
    CHECK(first.netMsg.msg_size == 14);
    CHECK(memcmp(first.pktData + 4, "CPEL\x01\x01\x0b\x00\x00\x00", 10) == 0);
    CHECK(jkDSS_ProcessEndLevel(&first));
    CHECK(jkDSS_ProcessEndLevel(&first));
    CHECK(jkEpisode_mLoad.currentEpisodeEntryIdx == 1);
    CHECK(sithMulti_msecQuitGameTime == 1500 && jkCoop_GetPendingEndLevelPath() == 1);
    CHECK(jkEpisode_GetNextEntryInDecisionPath(&jkEpisode_mLoad, 1) == &rows[2]);
    CHECK(jkEpisode_GetNextEntryInDecisionPath(&jkEpisode_mLoad, 1) == &rows[3]);

    strcpy(world.map_jkl_fname, rows[5].fileName);
    SithMessage mots = host_end_level(5, 1);
    SithMessage bad = mots;
    bad.pktData[10] = 120; // same number, different map
    reject_end_level(bad);
    CHECK(jkDSS_ProcessEndLevel(&mots));
    CHECK(jkEpisode_GetNextEntryInDecisionPath(&jkEpisode_mLoad, 1) == &rows[6]);

    strcpy(world.map_jkl_fname, rows[9].fileName);
    SithMessage dark = host_end_level(9, 1);
    CHECK(dark.pktData[10] == 0x80 && dark.pktData[11] == 2);
    jkEpisode_mLoad.currentEpisodeEntryIdx = 7; // joined by the first matching JKL
    for (int len = 0; len <= 15; ++len) {
        if (len == 4 || len == 14) continue;
        bad = dark;
        bad.netMsg.msg_size = len;
        reject_end_level(bad);
    }
    bad = dark; bad.netMsg.idx++; reject_end_level(bad);
    bad = dark; bad.pktData[0]++; reject_end_level(bad);
    bad = dark; bad.pktData[4] = 'X'; reject_end_level(bad);
    bad = dark; bad.pktData[8] = 2; reject_end_level(bad);
    bad = dark; bad.pktData[9] = 2; reject_end_level(bad);
    bad = dark; bad.pktData[10]++; reject_end_level(bad);
    bad = dark; bad.pktData[13] = 0x80; reject_end_level(bad);
    rows[9].level++; reject_end_level(dark); rows[9].level--;
    rows[9].type = 1; reject_end_level(dark); rows[9].type = 0;
    rows[8].lineNum = 640; reject_end_level(dark); rows[8].lineNum = 200;
    jkEpisode_mLoad.currentEpisodeEntryIdx = -1; reject_end_level(dark);
    jkEpisode_mLoad.currentEpisodeEntryIdx = jkEpisode_mLoad.numSeq; reject_end_level(dark);
    jkEpisode_mLoad.currentEpisodeEntryIdx = 7;
    sithWorld_g_pCurrentWorld = NULL; reject_end_level(dark);
    sithWorld_g_pCurrentWorld = &world;
    strcpy(world.map_jkl_fname, "other.jkl"); reject_end_level(dark);
    strcpy(world.map_jkl_fname, rows[9].fileName);
    CHECK(jkDSS_ProcessEndLevel(&dark));
    CHECK(jkEpisode_mLoad.currentEpisodeEntryIdx == 9);
    CHECK(jkEpisode_GetNextEntryInDecisionPath(&jkEpisode_mLoad, 1) == &rows[10]);

    SithMessage retry = host_end_level(9, 0);
    CHECK(jkDSS_ProcessEndLevel(&retry));
    CHECK(jkCoop_GetPendingEndLevelPath() == 0);
    CHECK(jkEpisode_GetNextEntryInDecisionPath(&jkEpisode_mLoad, 0) == &rows[9]);
    SithThing player = {0};
    sithPlayer_g_pLocalPlayerThing = &player;
    sithNet_isServer = 1;
    memset(&sithComm_netMsgTmp, 0, sizeof(sithComm_netMsgTmp));
    CHECK(jkDSS_idk4());
    CHECK(sithComm_netMsgTmp.netMsg.msg_size == 14);
    CHECK(memcmp(sithComm_netMsgTmp.pktData, retry.pktData, 14) == 0);
    sithNet_isServer = 0;

    // A v0 host supplies only the path. Bare numbers must not overwrite it.
    retry.netMsg.msg_size = 10;
    retry.pktData[9] = 0;
    jkCoop_SetPendingEndLevelPath(1);
    CHECK(jkDSS_ProcessEndLevel(&retry));
    CHECK(jkEpisode_mLoad.currentEpisodeEntryIdx == 9 && jkCoop_GetPendingEndLevelPath() == 0);
    retry.netMsg.msg_size = 4;
    CHECK(jkDSS_ProcessEndLevel(&retry));
    CHECK(jkEpisode_mLoad.currentEpisodeEntryIdx == 9 && jkCoop_GetPendingEndLevelPath() == 0);

    // Ordinary multiplayer keeps its original number lookup and packet.
    sithMulti_SetCoopMode(0);
    SithMessage mp = host_end_level(9, 1);
    CHECK(mp.netMsg.msg_size == 4);
    CHECK(jkDSS_ProcessEndLevel(&mp));
    CHECK(jkEpisode_mLoad.currentEpisodeEntryIdx == 7 && sithMulti_msecQuitGameTime == 10000);
    CHECK(jkDSS_ProcessEndLevel(&dark));
    CHECK(jkCoop_GetPendingEndLevelPath() == 0);
    reset_env();
    puts("PASS co-op episode lines, old hosts, retry, late join, dark route, MotS and ordinary MP");
}

static void test_jkcp_wire_metadata(void)
{
    reset_env();
    /* Verify jkMultiEntry layout matches docs/JKZONE_COOP_PROTOCOL.md */
    CHECK(sizeof(TestJkMultiEntry) == 240);
    CHECK(offsetof(TestJkMultiEntry, multiModeFlags) == 0xE4);

    jkCoopSessionConfig inCfg;
    jkCoop_InitDefaultConfig(&inCfg);
    CHECK(inCfg.protocolVersion == JK_COOP_PROTOCOL_VERSION);
    CHECK(inCfg.difficulty == 1);
    CHECK(inCfg.rules == JK_COOP_RULES_DEFAULT);
    CHECK((JK_COOP_RULES_DEFAULT & JK_COOP_RULE_FRIENDLY_FIRE) == 0);
    CHECK((JK_COOP_RULES_DEFAULT & JK_COOP_RULE_CLASSIC_WIPE) == 0);
    CHECK((JK_COOP_RULES_DEFAULT & JK_COOP_RULE_ENEMY_SCALING) != 0);
    CHECK((JK_COOP_RULES_DEFAULT & JK_COOP_RULE_ALLOW_CUSTOM_SKINS) != 0);
    CHECK((JK_COOP_RULES_DEFAULT & JK_COOP_RULE_SYNC_CUTSCENES) != 0);
    CHECK((JK_COOP_RULES_DEFAULT & JK_COOP_RULE_HOST_CHEATS) != 0);

    inCfg.difficulty = 2;
    inCfg.metaFlags = JK_COOP_METAFLAG_MOTS | JK_COOP_METAFLAG_FROMSAVE;
    inCfg.rules = JK_COOP_RULE_FRIENDLY_FIRE | JK_COOP_RULE_CLASSIC_WIPE | JK_COOP_RULE_ENEMY_SCALING;
    inCfg.reserved = 0;

    uint8_t wire[32];
    memset(wire, 0xAA, sizeof(wire));
    CHECK(jkCoop_EncodeMeta(&inCfg, wire, JK_COOP_META_WIRE_SIZE - 1) == 0);
    CHECK(jkCoop_EncodeMeta(&inCfg, wire, sizeof(wire)) == JK_COOP_META_WIRE_SIZE);
    CHECK(wire[0] == 'J' && wire[1] == 'K' && wire[2] == 'C' && wire[3] == 'P');
    CHECK(wire[4] == 2);
    CHECK(wire[5] == 2);
    CHECK(wire[6] == 0x03 && wire[7] == 0x00);
    CHECK(wire[8] == 0x07 && wire[9] == 0x00 && wire[10] == 0x00 && wire[11] == 0x00);

    jkCoopSessionConfig outCfg;
    memset(&outCfg, 0, sizeof(outCfg));
    CHECK(jkCoop_DecodeMeta(wire, JK_COOP_META_WIRE_SIZE, &outCfg) == 1);
    CHECK(outCfg.protocolVersion == 2);
    CHECK(outCfg.difficulty == 2);
    CHECK(outCfg.metaFlags == inCfg.metaFlags);
    CHECK(outCfg.rules == inCfg.rules);

    /* Rejection tests: truncated, bad magic, bad version, out-of-range difficulty */
    CHECK(jkCoop_DecodeMeta(wire, JK_COOP_META_WIRE_SIZE - 1, &outCfg) == 0);
    uint8_t bad[16];
    memcpy(bad, wire, 16); bad[0] = 'X';
    CHECK(jkCoop_DecodeMeta(bad, 16, &outCfg) == 0);
    memcpy(bad, wire, 16); bad[4] = 99;
    CHECK(jkCoop_DecodeMeta(bad, 16, &outCfg) == 0);
    memcpy(bad, wire, 16); bad[5] = 3;
    CHECK(jkCoop_DecodeMeta(bad, 16, &outCfg) == 0);

    /* FindAndDecode inside a buffer preceded by "JKMD" mod payload */
    uint8_t composite[48];
    memset(composite, 0x55, sizeof(composite));
    memcpy(composite, "JKMD\x02\x00\x00", 7);
    memcpy(composite + 19, wire, 16);
    memset(&outCfg, 0, sizeof(outCfg));
    CHECK(jkCoop_FindAndDecodeMeta(composite, sizeof(composite), &outCfg) == 1);
    CHECK(outCfg.difficulty == 2 && outCfg.rules == inCfg.rules);

    /* Hex tail encode & decode after JKMD hex prefix */
    char hexBuf[64];
    CHECK(jkCoop_EncodeMetaHex(&inCfg, hexBuf, JK_COOP_META_HEX_SIZE) == 0); /* no NUL room */
    CHECK(jkCoop_EncodeMetaHex(&inCfg, hexBuf, sizeof(hexBuf)) == JK_COOP_META_HEX_SIZE);
    CHECK(strncmp(hexBuf, "4a4b4350", 8) == 0);

    char tailWithPrefix[128];
    snprintf(tailWithPrefix, sizeof(tailWithPrefix), "4a4b4d44020003666f6f%s", hexBuf);
    memset(&outCfg, 0, sizeof(outCfg));
    CHECK(jkCoop_DecodeMetaFromTailHex(tailWithPrefix, &outCfg) == 1);
    CHECK(outCfg.difficulty == 2 && outCfg.rules == inCfg.rules && outCfg.metaFlags == inCfg.metaFlags);
    CHECK(jkCoop_DecodeMetaFromTailHex("4a4b4d440200", &outCfg) == 0);
    CHECK(jkCoop_DecodeMetaFromTailHex("4a4b4350zz", &outCfg) == 0);

    /* ApplySessionConfig sets host difficulty prior to .jkl load */
    jkPlayer_setDiff = 0;
    jkCoop_ApplySessionConfig(&outCfg);
    CHECK(jkPlayer_setDiff == 2);
    CHECK(jkCoop_GetDifficulty() == 2);
    CHECK(jkCoop_GetRules() == inCfg.rules);
    puts("PASS JKCP binary/hex metadata encode/decode and pre-load config apply");
}

static void test_sithmulti_iscoop_and_rules(void)
{
    reset_env();
    CHECK(sithMulti_IsCoop() == 0);
    CHECK(jkCoop_IsActive() == 0);
    /* Outside Co-op: SP Force alignment lock active, FF normal */
    CHECK(jkCoop_IsForceAlignmentLocked() == 1);

    /* Only sithMulti_multiModeFlags set without sithNet_isMulti -> still false */
    sithMulti_multiModeFlags = MULTIMODEFLAG_COOP;
    CHECK(sithMulti_IsCoop() == 0);

    /* An advertised campaign flag is not enough before the session is selected. */
    sithNet_isMulti = 1;
    CHECK(!sithMulti_IsCoop() && !jkCoop_IsActive());
    sithMulti_multiModeFlags = 0;
    sithNet_MultiModeFlags = MULTIMODEFLAG_COOP;
    CHECK(!sithMulti_IsCoop());
    sithMulti_SetCoopMode(1);
    CHECK(sithMulti_IsCoop() && jkCoop_IsActive());
    CHECK(!jkCoop_IsForceAlignmentLocked());

    /* Default rules: FF off, Classic Wipe off, Scaling/Skins/Cutscenes/Cheats on */
    CHECK(jkCoop_IsFriendlyFireAllowed() == 0);
    CHECK(jkCoop_IsClassicWipeEnabled() == 0);
    CHECK(jkCoop_IsEnemyScalingEnabled() == 1);
    CHECK(jkCoop_IsCustomSkinsAllowed() == 1);
    CHECK(jkCoop_IsCutsceneSyncEnabled() == 1);
    CHECK(jkCoop_IsHostCheatsAllowed() == 1);

    sithNet_isServer = 1;
    jkCoop_SetRules(JK_COOP_RULE_FRIENDLY_FIRE | JK_COOP_RULE_CLASSIC_WIPE);
    CHECK(jkCoop_IsFriendlyFireAllowed() == 1);
    CHECK(jkCoop_IsClassicWipeEnabled() == 1);
    CHECK(jkCoop_IsEnemyScalingEnabled() == 0);
    CHECK(jkCoop_IsCustomSkinsAllowed() == 0);
    sithNet_isServer = 0;
    CHECK(jkCoop_IsCustomSkinsAllowed()); /* host enforces the skin rule */

    /* ClearCoopFlags resets both globals cleanly when returning to SP */
    sithMulti_SetCoopMode(1);
    CHECK((sithMulti_multiModeFlags & MULTIMODEFLAG_COOP) != 0);
    CHECK((sithNet_MultiModeFlags & MULTIMODEFLAG_COOP) != 0);
    sithMulti_ClearCoopFlags();
    CHECK((sithMulti_multiModeFlags & MULTIMODEFLAG_COOP) == 0);
    CHECK((sithNet_MultiModeFlags & MULTIMODEFLAG_COOP) == 0);
    CHECK(sithMulti_IsCoop() == 0);
    puts("PASS sithMulti_IsCoop dual-global unification and JK_COOP_RULE_* queries");
}

/* The host's difficulty is only for the session: the profile and the host
 * settings keep the player's own, and get them back when it ends. */
static void test_own_settings(void)
{
    reset_env();
    jkPlayer_setDiff = 0;
    jkGuiNetHost_bIsDedicated = 1;
    sithNet_isMulti = 1;
    sithMulti_SetCoopMode(1);
    jkCoopSessionConfig cfg;
    jkCoop_InitDefaultConfig(&cfg);
    CHECK(cfg.difficulty == 0);
    cfg.difficulty = 2;
    jkCoop_ApplySessionConfig(&cfg);
    CHECK(jkPlayer_setDiff == 2 && jkGuiNetHost_bIsDedicated == 0);
    CHECK(jkCoop_GetProfileDifficulty() == 0);
    cfg.difficulty = 1; /* the host's settings again, as each level starts */
    jkCoop_ApplySessionConfig(&cfg);
    jkCoop_UseSessionDifficulty();
    CHECK(jkPlayer_setDiff == 1 && jkCoop_GetProfileDifficulty() == 0);
    jkCoop_SetProfileDifficulty(2); /* a setup screen read the profile */
    CHECK(jkPlayer_setDiff == 1 && jkCoop_GetProfileDifficulty() == 2);
    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();
    CHECK(jkPlayer_setDiff == 2 && jkGuiNetHost_bIsDedicated == 1);
    jkCoop_ResetSession();
    jkCoop_SetProfileDifficulty(0);
    CHECK(jkPlayer_setDiff == 0 && jkCoop_GetProfileDifficulty() == 0);
    puts("PASS a campaign's difficulty stays out of the profile and ends with the session");
}

static SithMessage coop_message(int id, int from)
{
    SithMessage msg = {0};
    msg.netMsg.cogMsgId = id;
    msg.netMsg.idx = from;
    return msg;
}

/* Only the host says what the campaign's state is. */
static void test_senders(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithNet_serverNetId = 1;
    sithMulti_SetCoopMode(1);
    SithPlayer* host = &jkPlayer_playerInfos[0];
    SithThing hostThing = {.type = SITH_THING_PLAYER, .actorParams.health = 100}, peerThing = hostThing;
    SithSector sector = {0};
    SithWorld world = {.aSectors = &sector, .numSectors = 1};
    sithWorld_g_pCurrentWorld = &world;
    hostThing.sector = &sector;
    host->flags = jkPlayer_playerInfos[1].flags = 1;
    host->playerNetId = 1;
    host->pLocalPlayer = &hostThing;
    jkPlayer_playerInfos[1].playerNetId = 2;
    jkPlayer_playerInfos[1].pLocalPlayer = &peerThing;

    jkCoopSessionConfig cfg;
    jkCoop_InitDefaultConfig(&cfg);
    cfg.difficulty = 2;
    cfg.rules = JK_COOP_RULE_FRIENDLY_FIRE;

    for (int server = 0; server <= 1; ++server)
    {
        sithNet_isServer = server;
        playerThingIdx = server ? 0 : 1;
        sithPlayer_g_pLocalPlayer = &jkPlayer_playerInfos[playerThingIdx];
        sithPlayer_g_pLocalPlayerThing = sithPlayer_g_pLocalPlayer->pLocalPlayer;
        for (int from = 1; from <= 3; ++from)
        {
            int isFromHost = !server && from == 1;
            jkCoop_SetRules(JK_COOP_RULE_ENEMY_SCALING);
            jkCoop_SetDifficulty(0);
            SithMessage msg = coop_message(DSS_COOP_CONFIG, from);
            msg.netMsg.msg_size = (int)jkCoop_EncodeMeta(&cfg, msg.pktData, sizeof(msg.pktData));
            CHECK(jkCoop_ProcessMessage(&msg) == isFromHost);
            CHECK(jkCoop_GetDifficulty() == (isFromHost ? 2 : 0));
            CHECK(jkCoop_IsFriendlyFireAllowed() == isFromHost);

            msg = coop_message(DSS_COOP_GOAL, from); /* goal 3, flags 1, set, value 7 */
            msg.netMsg.msg_size = 11;
            msg.pktData[0] = 3; msg.pktData[2] = 1; msg.pktData[7] = 7;
            sithPlayer_g_pLocalPlayer->aItems[SITHBIN_GOAL00 + 3].amount = 0;
            CHECK(jkCoop_ProcessMessage(&msg) == isFromHost);
            CHECK_NEAR(sithPlayer_g_pLocalPlayer->aItems[SITHBIN_GOAL00 + 3].amount, isFromHost ? 7 : 0, 1e-6);

            msg = coop_message(DSS_COOP_CHECKPOINT, from); /* a checkpoint */
            msg.netMsg.msg_size = 1 + 4 + 2*(int)sizeof(rdVector3) + 4;
            s_checkpoint.valid = 0;
            CHECK(jkCoop_ProcessMessage(&msg) == isFromHost);
            CHECK(s_checkpoint.valid == isFromHost);
            msg.pktData[0] = 2; /* where to warp to */
            g_teleports = 0;
            CHECK(jkCoop_ProcessMessage(&msg) == isFromHost && g_teleports == isFromHost);

            msg = coop_message(DSS_COOP_SHARED_INV, from); /* a key: from a joiner to the host, too */
            msg.netMsg.msg_size = 9;
            msg.pktData[0] = SITHBIN_KEYIMPERIAL; msg.pktData[2] = JK_COOP_INV_FLAG_SET_AMT;
            CHECK(jkCoop_ProcessMessage(&msg) == (server || isFromHost));

            for (int i = 0; i < 2; ++i)
            {
                msg = coop_message(i ? DSS_COOP_LEVEL_VERB : DSS_COOP_CUTSCENE, from);
                g_handled = 0;
                CHECK(jkCoop_ProcessMessage(&msg) == isFromHost && g_handled == isFromHost);
            }
        }
    }

    /* A joiner's request to warp gets the host's place. */
    SithMessage warp = coop_message(DSS_COOP_CHECKPOINT, 2);
    warp.netMsg.msg_size = 5;
    warp.pktData[0] = 1;
    int before = g_sentMessages;
    CHECK(jkCoop_ProcessMessage(&warp) && g_sentMessages == before + 1 && g_recipient == 2);
    reset_env();
    puts("PASS campaign state only from the host, quest items and warps also from joiners");
}

/* An enemy sleeps until it's on a screen. Only the host's game has their minds: a joiner's says whom it has shown. */
static void test_seen_enemies(void)
{
    enum { MODE = SITHAI_MODE_SLEEPING | SITHAI_MODE_FLEEING };
    SithWorld world = {0};
    SithAIControlBlock mind = {.flags = MODE}, other = mind;
    SithThing enemy = {.type = SITH_THING_ACTOR, .controlType = SITH_CT_AI, .guid = 0x10007, .actor = &mind};
    SithThing near = enemy, trigger = {.type = SITH_THING_COG, .flags = SITH_TF_CAPTURED, .guid = 42};
    SithThing player = {.type = SITH_THING_PLAYER, .guid = 1};
    near.guid = 40;
    near.actor = &other;
    CHECK(DSS_COOP_SEEN > DSS_COOP_MIN && DSS_COOP_SEEN <= DSS_COOP_MAX);

    for (int coop = 0; coop <= 1; ++coop)
    {
        for (int server = 0; server <= 1; ++server)
        {
            reset_env();
            sithNet_isMulti = 1;
            sithNet_isServer = server;
            sithNet_serverNetId = 1;
            sithMulti_SetCoopMode(coop);
            jkCoopAlert_Saw(&enemy);
            jkCoopAlert_Saw(&trigger);
            jkCoopAlert_Saw(&player);
            jkCoopAlert_Saw(NULL);
            CHECK(!g_sentMessages);
            jkCoopAlert_Tick();
            jkCoopAlert_Tick();
            CHECK(g_sentMessages == (coop && !server) && mind.flags == MODE);
            if (coop && !server)
                CHECK(g_recipient == 1 && sithComm_netMsgTmp.netMsg.cogMsgId == DSS_COOP_SEEN && sithComm_netMsgTmp.netMsg.msg_size == 9);
        }
    }
    sithNet_isServer = 0;
    jkCoopAlert_Saw(&enemy);
    jkCoopAlert_Saw(&trigger);
    jkCoopAlert_Tick();
    SithMessage msg = sithComm_netMsgTmp;
    msg.netMsg.idx = 2;
    sithWorld_g_pCurrentWorld = &world;
    g_lookupThings[0] = &near;
    g_lookupThings[1] = &enemy;
    g_lookupThings[2] = &trigger;
    g_lookupCount = 3;
    CHECK(!jkCoop_ProcessMessage(&msg) && mind.flags == MODE);
    sithNet_isServer = 1;
    msg.netMsg.msg_size = 8;
    CHECK(!jkCoop_ProcessMessage(&msg) && mind.flags == MODE);
    msg.netMsg.msg_size = 9;
    CHECK(jkCoop_ProcessMessage(&msg) && mind.flags == SITHAI_MODE_FLEEING && other.flags == MODE);
    CHECK(g_sightedBy == 1 && g_sender == -1);
    g_sightedBy = -1;
    CHECK(jkCoop_ProcessMessage(&msg) && g_sightedBy == -1);
    uint8_t* data = (uint8_t*)msg.pktData;
    data[0] = 1;
    memcpy(data + 1, &(int32_t){40}, 4);
    msg.netMsg.msg_size = 5;
    near.flags = SITH_TF_DISABLED;
    CHECK(jkCoop_ProcessMessage(&msg) && other.flags == MODE);
    near.flags = SITH_TF_DESTROYED;
    CHECK(jkCoop_ProcessMessage(&msg) && other.flags == MODE);
    near.flags = 0;
    CHECK(jkCoop_ProcessMessage(&msg) && other.flags == SITHAI_MODE_FLEEING);
    sithWorld_g_pCurrentWorld = NULL;
    CHECK(!jkCoop_ProcessMessage(&msg));
    g_lookupCount = 0;
    reset_env();
    puts("PASS batched guest sightings wake enemies and notify scripts once");
}

/* A host that goes on from a save reads its own records back. They have no sender. */
static void test_saved_state(void)
{
    reset_env();
    sithNet_isMulti = sithNet_isServer = 1;
    sithNet_serverNetId = 1;
    sithMulti_SetCoopMode(1);
    sithPlayer_g_pLocalPlayer = &jkPlayer_playerInfos[0];
    SithSector sector = {0};
    SithWorld world = {.aSectors = &sector, .numSectors = 1};
    sithWorld_g_pCurrentWorld = &world;

    jkCoopSessionConfig cfg;
    jkCoop_InitDefaultConfig(&cfg);
    cfg.difficulty = 2;
    cfg.rules = JK_COOP_RULE_FRIENDLY_FIRE;
    SithMessage msg = coop_message(DSS_COOP_CONFIG, 0);
    msg.netMsg.msg_size = (int)jkCoop_EncodeMeta(&cfg, msg.pktData, sizeof(msg.pktData));
    CHECK(!jkCoop_ProcessMessage(&msg));
    CHECK(jkCoop_RestoreRecord(&msg) && jkCoop_GetDifficulty() == 2 && jkCoop_GetRules() == JK_COOP_RULE_FRIENDLY_FIRE);

    msg = coop_message(DSS_COOP_CHECKPOINT, 0);
    msg.netMsg.msg_size = 1 + 4 + 2*(int)sizeof(rdVector3) + 4;
    CHECK(jkCoop_RestoreRecord(&msg) && s_checkpoint.valid && s_checkpoint.sectorIdx == 0);
    msg.pktData[0] = 2; /* but nobody warps the host */
    g_teleports = 0;
    CHECK(!jkCoop_RestoreRecord(&msg) && !g_teleports);

    msg = coop_message(DSS_COOP_SHARED_INV, 0);
    msg.netMsg.msg_size = 9;
    msg.pktData[0] = SITHBIN_KEYIMPERIAL; msg.pktData[2] = JK_COOP_INV_FLAG_SET_AMT;
    flex32_t one = 1;
    memcpy(&msg.pktData[5], &one, sizeof(one));
    CHECK(jkCoop_RestoreRecord(&msg) && s_sharedBins[SITHBIN_KEYIMPERIAL].valid);
    CHECK_NEAR(s_sharedBins[SITHBIN_KEYIMPERIAL].amount, 1, 1e-6);
    reset_env();
    puts("PASS a saved campaign's settings, checkpoint and keys come back to the host");
}

/* What the network holds: messages, and players it has yet to say are gone, each a digit. */
static int g_waiting, g_goneIds, g_lostIds, g_lostTimes;
static int DirectPlay_Receive(int* from, int* msg, int* len)
{
    (void)msg;
    if (g_goneIds)
    {
        *from = g_goneIds % 10;
        *len = 0;
        g_goneIds /= 10;
        return 2;
    }
    return g_waiting && g_waiting-- ? 0 : -1;
}
static void sithMulti_ProcessPlayerLost(int id) { g_lostIds = g_lostIds * 10 + id; ++g_lostTimes; }
#include "actual_doreceive.inc"

/* The queue is emptied unread as a level ends. In a campaign the party goes on to the
 * next level together, so who left just then is still heard of, once each. */
static void test_left_as_a_level_ends(void)
{
    for (int campaign = 0; campaign < 2; ++campaign)
    {
        reset_env();
        sithNet_isMulti = 1;
        sithMulti_SetCoopMode(campaign);
        g_waiting = 3;
        g_goneIds = 32;
        g_lostIds = g_lostTimes = 0;
        CHECK(actual_DoReceive() == -1 && !g_waiting && !g_goneIds);
        CHECK(g_lostIds == (campaign ? 23 : 0) && g_lostTimes == 2 * campaign);
        actual_DoReceive();
        CHECK(g_lostTimes == 2 * campaign);
    }
    reset_env();
    puts("PASS a campaign hears of who leaves just as a level ends");
}

static void test_scaling_and_scoring(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);

    /* Boss & regular HP scaling math */
    CHECK_NEAR(jkCoop_ComputeToughness(0, 0), 1.0, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(1, 0), 1.0, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(1, 1), 1.0, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(2, 0), 1.5, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(2, 1), 1.75, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(4, 0), 2.5, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(4, 1), 3.25, 1e-6);
    CHECK_NEAR(jkCoop_ComputeToughness(64, 1), jkCoop_ComputeToughness(32, 1), 1e-6);

    /* Boss classification & kill score deltas */
    SithAIClass hostileClass = {0, -1.0, 0};
    SithAIClass friendlyClass = {1, 1.0, 0};
    SithAIClass neutralClass = {2, 0.0, 0};

    SithThing stormie = {0};
    stormie.type = SITH_THING_ACTOR;
    stormie.pClass = &hostileClass;
    CHECK(jkCoop_IsBossActor(&stormie) == 0);
    CHECK(jkCoop_ComputeActorKillScoreDelta(&stormie) == 1);

    SithThing rebel = {0};
    rebel.type = SITH_THING_ACTOR;
    rebel.pClass = &friendlyClass;
    CHECK(jkCoop_ComputeActorKillScoreDelta(&rebel) == -1);

    SithThing civilian = {0};
    civilian.type = SITH_THING_ACTOR;
    civilian.pClass = &neutralClass;
    civilian.actorParams.flags = SITH_AF_NOTARGET;
    CHECK(jkCoop_ComputeActorKillScoreDelta(&civilian) == -1);

    SithThing yun = {0};
    yun.type = SITH_THING_ACTOR;
    yun.pClass = &neutralClass;
    yun.actorParams.flags = SITH_AF_BOSS;
    CHECK(jkCoop_IsBossActor(&yun) == 1);
    CHECK(jkCoop_ComputeActorKillScoreDelta(&yun) == 1);

    SithThing player = {0};
    player.type = SITH_THING_PLAYER;
    player.signature = 77;
    player.actorParams.pPlayer = &jkPlayer_playerInfos[0];
    player.actorParams.health = 100.0;
    jkPlayer_playerInfos[0].flags = 1;
    jkPlayer_playerInfos[0].pLocalPlayer = &player;

    /* Projectile kill resolves parent player killer cleanly */
    SithThing bolt = {0};
    bolt.type = 3;
    bolt.pParent = &player;
    bolt.parentSignature = 77;

    jkCoop_OnActorKilled(&stormie, &bolt);
    CHECK(jkPlayer_playerInfos[0].score == 1);
    CHECK(jkPlayer_playerInfos[0].numKills == 1);
    CHECK(sithNet_bSyncScores == 1);

    sithNet_bSyncScores = 0;
    jkCoop_OnActorKilled(&rebel, &bolt);
    CHECK(jkPlayer_playerInfos[0].score == 0);
    CHECK(jkPlayer_playerInfos[0].numKills == 1); /* friendly kill does not inflate numKills */
    CHECK(sithNet_bSyncScores == 1);

    /* Stale parentSignature must not misattribute kill */
    bolt.parentSignature = 999;
    jkCoop_OnActorKilled(&stormie, &bolt);
    CHECK(jkPlayer_playerInfos[0].score == 0);
    puts("PASS enemy/boss HP scaling math and Co-op hostile/civilian scoring");
}

/* The rancor of MotS s2l4 eats the host: the script holds him, shows him the
   meal, and ends with his death. Nothing in it ever lets go. */
static void test_scene_ends_with_host(void)
{
    SithThing host = {0}, guest = {0};
    const uint32_t hold = SITH_AF_CONTROLSDISABLED | SITH_AF_NOIDLECAMERA;

    reset_env();
    Main_bMotsCompat = 1;
    sithNet_isMulti = sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);
    host.type = guest.type = SITH_THING_PLAYER;
    host.guid = 11;
    guest.guid = 12;
    host.actorParams.health = guest.actorParams.health = 100.0;
    jkPlayer_playerInfos[0].flags = jkPlayer_playerInfos[1].flags = 1;
    jkPlayer_playerInfos[0].pLocalPlayer = &host;
    jkPlayer_playerInfos[1].pLocalPlayer = &guest;
    sithPlayer_g_pLocalPlayerThing = &host;

    /* A scene that ends as it should leaves nothing to do, dead host or not. */
    g_sentMessages = 0;
    jkCoop_BroadcastMotsCutscene(1, 0);
    jkCoop_BroadcastActorLockFlags(hold, 0);
    CHECK((host.actorParams.flags & hold) == hold && (guest.actorParams.flags & hold) == hold);
    CHECK(jkCoop_IsHeldByScene(&host, &guest));
    CHECK(!jkCoop_IsHeldByScene(&host, &host));
    jkCoop_BroadcastMotsCutscene(0, 0);
    jkCoop_BroadcastActorLockFlags(hold, 1);
    CHECK(!(host.actorParams.flags & hold) && !(guest.actorParams.flags & hold));
    CHECK(!jkCoop_IsHeldByScene(&host, &guest) && g_sentMessages == 4);
    /* At tick zero, an even tick and the tick before wrap, damage from
       somebody else must be blocked immediately, then time out. */
    uint32_t starts[] = {0, 42, UINT32_MAX - 1};
    for (size_t i = 0; i < sizeof(starts) / sizeof(*starts); ++i)
    {
        g_clock = starts[i];
        jkCoop_BroadcastActorLockFlags(hold, 0);
        CHECK(jkCoop_IsHeldByScene(&host, &guest));
        jkCoop_FreeWhoIsBack(&host);
        CHECK((host.actorParams.flags & hold) == hold);
        g_clock += JK_COOP_SCENE_MAX_MS - 1;
        CHECK(jkCoop_IsHeldByScene(&host, &guest));
        ++g_clock;
        CHECK(!jkCoop_IsHeldByScene(&host, &guest));
        guest.actorParams.flags = 0;
        jkCoop_FreeWhoIsBack(&host);
        CHECK(!(host.actorParams.flags & hold));
    }
    jkCoop_BroadcastActorLockFlags(hold, 0);
    jkCoop_ResetLevelState();
    CHECK(!jkCoop_IsHeldByScene(&host, &guest));
    puts("PASS scene lock, return to play, timeout and reset");
}

static void test_checkpoint_respawn_and_living_fallback(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);

    SithSector sectors[3];
    memset(sectors, 0, sizeof(sectors));
    sectors[0].id = 0;
    sectors[1].id = 1;
    sectors[2].id = 2;
    sectors[2].flags = SITH_SECTOR_FALLDEATH;

    SithWorld world = {0};
    world.aSectors = sectors;
    world.numSectors = 3;
    sithWorld_g_pCurrentWorld = &world;

    /* Falldeath sector must be rejected as a checkpoint */
    rdVector3 fallPos = {99.0, 99.0, -50.0};
    jkCoop_RecordCheckpoint(&sectors[2], &fallPos, NULL);
    jkCoopCheckpoint cp;
    CHECK(jkCoop_GetLatestCheckpoint(&cp) == 0);

    /* Valid sector checkpoint accepted */
    rdVector3 cpPos = {10.0, 20.0, 1.0};
    rdVector3 cpPyr = {0.0, 45.0, 0.0};
    jkCoop_RecordCheckpoint(&sectors[1], &cpPos, &cpPyr);
    CHECK(jkCoop_GetLatestCheckpoint(&cp) == 1);
    CHECK(cp.sectorIdx == 1 && cp.pos.x == 10.0 && cp.pos.y == 20.0);

    /* Setup Host (alive grounded in sector 0 at x=50) and Peer (dead) */
    SithThing host = {0}, peer = {0};
    host.type = SITH_THING_PLAYER;
    host.moveType = SITH_MT_PHYSICS;
    host.attach_flags = 1;
    host.sector = &sectors[0];
    host.position = (rdVector3){50.0, 5.0, 0.0};
    host.actorParams.health = 100.0;

    peer.type = SITH_THING_PLAYER;
    peer.moveType = SITH_MT_PHYSICS;
    peer.flags = SITH_TF_DEAD;
    peer.actorParams.health = 0.0;

    jkPlayer_playerInfos[0].flags = 1;
    jkPlayer_playerInfos[0].pLocalPlayer = &host;
    jkPlayer_playerInfos[0].pInSector = &sectors[0];
    jkPlayer_playerInfos[0].orient.scale = (rdVector3){0.0, 0.0, 0.0};
    jkPlayer_playerInfos[1].flags = 1;
    jkPlayer_playerInfos[1].pLocalPlayer = &peer;
    sithPlayer_g_pLocalPlayerThing = &host;

    /* 1. Respawning dead peer chooses a spot near living grounded teammate (x~50), not checkpoint (x=10) */
    SithSector* outSec = NULL;
    rdVector3 outPos = {0}, outPyr = {0};
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[0]);
    CHECK(fabs(outPos.x - 50.0) < 0.5 && fabs(outPos.y - 5.0) < 0.5);

    CHECK((g_lastSweepFlags & RAYCAST_1) == 0); /* include solid doors */
    CHECK((g_lastSweepFlags & RAYCAST_2000) != 0); /* ignore the anchor player */

    /* A living teammate at the edge of Nar Shaddaa's raised cargo lift
       must not cause a spawn over the inaccessible shaft below. */
    g_noFloor = 1;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1] && outPos.x == cpPos.x && g_stackDepth == 0);
    g_noFloor = 0;

    CHECK((g_lastSweepFlags & RAYCAST_10) == 0); /* floor-only would miss walls */
    /* The grid checks four directions at both full and reduced radius. */
    g_collisionBlockCount = 8;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1] && fabs(outPos.x - cpPos.x) < 0.5);
    g_noSector = 1;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1]);
    g_noSector = 0;
    g_positionOccupied = 1;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1]);
    g_positionOccupied = 0;
    host.attach_flags = 0;
    host.physicsParams.vel.z = -3;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1]);

    /* A living teammate at the bottom of a sinkhole drags nobody down with him,
     * and makes no checkpoint of it. Still water and a rising current are fine. */
    host.attach_flags = 1;
    host.physicsParams.vel.z = 0.0;
    const uint32_t dryFlags = sectors[0].flags;
    const uint32_t checkpoints = s_checkpoint.seq;
    sectors[0].flags = SITH_SECTOR_UNDERWATER | SITH_SECTOR_USETHRUST;
    sectors[0].thrust.z = -2.0;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1] && fabs(outPos.x - cpPos.x) < 0.5);
    jkCoop_RecordCheckpointFromThing(&host);
    CHECK(s_checkpoint.seq == checkpoints);
    sectors[0].thrust.z = 2.0;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[0]);
    sectors[0].thrust.z = -2.0;
    sectors[0].flags = SITH_SECTOR_UNDERWATER;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[0]);
    sectors[0].flags = dryFlags;
    sectors[0].thrust.z = 0.0;

    /* 2. At a simultaneous respawn the host keeps the checkpoint center. */
    CHECK(jkCoop_FindSafeRespawnSpot(&host, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1]);
    CHECK_NEAR(outPos.x, 10.0, 1e-6);
    CHECK_NEAR(outPos.y, 20.0, 1e-6);

    /* Each process sees its own player revived and the other still dead.
     * Neither has received a new position when it selects a spawn. */
    host.flags = SITH_TF_DEAD;
    host.actorParams.health = 0.0;
    g_candidateSector = &sectors[1];
    sithNet_isServer = 0;
    playerThingIdx = 1;
    sithPlayer_g_pLocalPlayerThing = &peer;
    peer.flags = 0;
    peer.actorParams.health = 100.0;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[1]);
    CHECK_NEAR(outPos.x, cpPos.x + 3 * JK_COOP_STEP, 1e-6);
    CHECK_NEAR(outPos.y, cpPos.y, 1e-6);
    CHECK_NEAR(outPyr.y, cpPyr.y, 1e-6);
    g_collisionBlockCount = 2;
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK_NEAR(outPos.x, cpPos.x - 3 * JK_COOP_STEP, 1e-6);

    /* The second guest skips the first safe spot, even with a blocked wall. */
    SithThing other = peer;
    peer.flags = SITH_TF_DEAD;
    peer.actorParams.health = 0.0;
    jkPlayer_playerInfos[2].flags = 1;
    jkPlayer_playerInfos[2].pLocalPlayer = &other;
    g_collisionBlockCount = 2;
    CHECK(jkCoop_FindSafeRespawnSpot(&other, &outSec, &outPos, &outPyr) == 1);
    CHECK_NEAR(outPos.x, cpPos.x, 1e-6);
    CHECK_NEAR(outPos.y, cpPos.y + 3 * JK_COOP_STEP, 1e-6);
    jkPlayer_playerInfos[2].flags = 0;
    peer.flags = 0;
    peer.actorParams.health = 100.0;

    /* If every offset is unsafe, retain the checkpoint. */
    for (int reason = 0; reason < 4; ++reason)
    {
        g_noFloor = reason == 0;
        g_positionOccupied = reason == 1;
        g_collisionBlockCount = reason == 2 ? 8 : 0;
        g_candidateSector = reason == 3 ? &sectors[2] : &sectors[1];
        CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
        CHECK(outSec == &sectors[1] && outPos.x == cpPos.x && outPos.y == cpPos.y);
    }
    g_candidateSector = NULL;
    jkCoop_ResetLevelState();
    CHECK(jkCoop_FindSafeRespawnSpot(&peer, &outSec, &outPos, &outPyr) == 1);
    CHECK(outSec == &sectors[0]);
    CHECK_NEAR(outPos.x, 3 * JK_COOP_STEP, 1e-6);
    CHECK(g_stackDepth == 0);
    sithNet_isServer = 1;
    playerThingIdx = 0;
    sithPlayer_g_pLocalPlayerThing = &host;

    /* The end-of-mission health check can use a surviving teammate. A
       boss's Force powers still target one particular player. */
    jkCoopCall call = {.slot = 0};
    host.flags = SITH_TF_DEAD;
    peer.flags = 0;
    peer.actorParams.health = 65.0;
    CHECK(jkCoopVerbs_Health(&call) && call.result == 65.0);
    peer.flags = SITH_TF_INVULN;
    peer.actorParams.health = 0.0;
    CHECK(jkCoopVerbs_Health(&call) && call.result == 100.0);
    peer.flags = SITH_TF_DEAD;
    CHECK(jkCoopVerbs_Health(&call) && call.result == 1.0); /* the party will respawn */
    call.kind = JK_COOP_KIND_BOSS;
    CHECK(jkCoopVerbs_Health(&call) && !call.result);
    peer.flags = SITH_TF_INVULN;
    peer.actorParams.health = 40.0;
    CHECK(jkCoopVerbs_Health(&call) && !call.result);
    call.slot = 1;
    CHECK(jkCoopVerbs_Health(&call) && call.result == 40.0);

    /* 4. Double-trigger jkEndLevel debounce */
    CHECK(jkCoop_ShouldAcceptEndLevel(1) == 1);
    CHECK(jkCoop_ShouldAcceptEndLevel(1) == 0);
    s_numSeen = 5;
    jkCoop_ResetLevelState();
    CHECK(jkCoop_ShouldAcceptEndLevel(1) == 1 && s_numSeen == 0);
    puts("PASS checkpoint/teammate respawn selection, living-party fallback, and end-level debounce");
}

/* A place counts as the next checkpoint only on lasting ground, and only once
   the player who found it has stood the next seconds there unhurt. */
static void test_checkpoint_proof(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);

    SithSector sectors[3];
    memset(sectors, 0, sizeof(sectors));
    for (int i = 0; i < 3; ++i)
        sectors[i].id = i;
    SithWorld world = {.aSectors = sectors, .numSectors = 3};
    sithWorld_g_pCurrentWorld = &world;

    SithSurface floor = {0}, belt = {.flags = SITH_SURFACE_SCROLLING};
    SithThing crate = {.moveType = SITH_MT_PHYSICS}, lift = {.moveType = SITH_MT_PATH};
    lift.trackParams.loadedFrames = 2;
    SithThing host = {0};
    host.idx = 7;
    host.type = SITH_THING_PLAYER;
    host.moveType = SITH_MT_PHYSICS;
    host.attach_flags = SITH_ATTACH_SURFACE;
    host.attachedSurface = &floor;
    host.sector = &sectors[0];
    host.position = (rdVector3){1.0, 2.0, 3.0};
    host.actorParams.health = 80.0;
    jkPlayer_playerInfos[0].flags = 1;
    jkPlayer_playerInfos[0].pLocalPlayer = &host;
    sithPlayer_g_pLocalPlayerThing = &host;

    /* What carries him off, or nothing at all, is no ground to come back to. */
    CHECK(jkCoop_HasLastingFooting(&host));
    host.attachedSurface = &belt;
    CHECK(!jkCoop_HasLastingFooting(&host));
    host.attach_flags = SITH_ATTACH_THINGFACE;
    host.attachedThing = &lift;
    CHECK(!jkCoop_HasLastingFooting(&host));
    jkCoop_RecordCheckpointFromThing(&host);
    jkCoopCheckpoint cp;
    CHECK(!jkCoop_GetLatestCheckpoint(&cp));
    host.attachedThing = &crate;
    CHECK(jkCoop_HasLastingFooting(&host));
    host.attach_flags = 0;
    CHECK(!jkCoop_HasLastingFooting(&host));
    sectors[0].flags = SITH_SECTOR_UNDERWATER; /* a swimmer touches nothing */
    CHECK(jkCoop_HasLastingFooting(&host));
    sectors[0].flags = 0;
    host.attach_flags = SITH_ATTACH_SURFACE;
    host.attachedSurface = &floor;

    /* Unhurt all the while: it is where he stood then, not where he is by now. */
    sithTime_g_msecGameTime = 10000;
    jkCoop_TickCheckpoint();
    CHECK(!jkCoop_GetLatestCheckpoint(&cp));
    host.sector = &sectors[1];
    host.position.x = 50.0;
    sithTime_g_msecGameTime += JK_COOP_CHECKPOINT_PROOF_MS - 1;
    jkCoop_TickCheckpoint();
    CHECK(!jkCoop_GetLatestCheckpoint(&cp));
    sithTime_g_msecGameTime += 1;
    jkCoop_TickCheckpoint();
    CHECK(jkCoop_GetLatestCheckpoint(&cp));
    CHECK(cp.sectorIdx == 0 && cp.pos.x == 1.0 && cp.pos.y == 2.0);

    /* Hurt soon after he got there: not a place to wake up in. */
    host.sector = &sectors[2];
    sithTime_g_msecGameTime += JK_COOP_CHECKPOINT_MIN_MS;
    jkCoop_TickCheckpoint();
    host.actorParams.health = 70.0;
    sithTime_g_msecGameTime += 1000;
    jkCoop_TickCheckpoint();
    host.actorParams.health = 0.0;
    host.flags = SITH_TF_DEAD;
    sithTime_g_msecGameTime += JK_COOP_CHECKPOINT_PROOF_MS;
    jkCoop_TickCheckpoint();
    CHECK(jkCoop_GetLatestCheckpoint(&cp) && cp.sectorIdx == 0);

    /* A little health picked up meanwhile raises what he must keep. */
    host.flags = 0;
    host.actorParams.health = 50.0;
    jkCoop_TickCheckpoint();
    sithTime_g_msecGameTime += 500;
    host.actorParams.health = 60.0;
    jkCoop_TickCheckpoint();
    sithTime_g_msecGameTime += 500;
    host.actorParams.health = 55.0;
    jkCoop_TickCheckpoint();
    sithTime_g_msecGameTime += JK_COOP_CHECKPOINT_PROOF_MS;
    CHECK(jkCoop_GetLatestCheckpoint(&cp) && cp.sectorIdx == 0);
    jkCoop_TickCheckpoint();
    sithTime_g_msecGameTime += JK_COOP_CHECKPOINT_PROOF_MS;
    jkCoop_TickCheckpoint();
    CHECK(jkCoop_GetLatestCheckpoint(&cp) && cp.sectorIdx == 2);
    puts("PASS a checkpoint needs lasting ground and a few unhurt seconds");
}

/* He dies there, by the hand of whoever, and comes back. */
static void die_and_come_back(SithThing* pPlayer, SithSector* pSector, rdVector3 pos, const SithThing* pKiller, uint32_t afterMs)
{
    SithSector* pOutSector = NULL;
    rdVector3 outPos, outPyr;
    sithTime_g_msecGameTime += afterMs;
    pPlayer->sector = pSector;
    pPlayer->position = pos;
    jkCoop_NoteLocalDeath(pPlayer, pKiller);
    sithTime_g_msecGameTime += 3000;
    CHECK(jkCoop_FindSafeRespawnSpot(pPlayer, &pOutSector, &outPos, &outPyr) == 1);
    pPlayer->sector = pOutSector;
    pPlayer->position = outPos;
}

/* The shipyards of MotS level 10: ten seconds in which the floor of the pit does not
 * burn, long enough to make a checkpoint of it. Then it kills everybody who comes
 * back there, and each comes back beside the other. */
static void test_rooms_that_kill_the_returned(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);

    SithSector sectors[4]; /* the entrance, the near side, the pit, the bottom of a shaft */
    memset(sectors, 0, sizeof(sectors));
    for (int i = 0; i < 4; ++i)
        sectors[i].id = i;
    sectors[3].flags = SITH_SECTOR_FALLDEATH;
    SithWorld world = {.aSectors = sectors, .numSectors = 4};
    sithWorld_g_pCurrentWorld = &world;

    SithThing host = {.type = SITH_THING_PLAYER, .moveType = SITH_MT_PHYSICS}, peer = host;
    SithThing trooper = {.type = SITH_THING_ACTOR};
    host.attach_flags = SITH_ATTACH_SURFACE;
    host.sector = &sectors[2];
    host.actorParams.health = 100.0;
    jkPlayer_playerInfos[0].flags = 1;
    jkPlayer_playerInfos[0].pLocalPlayer = &host;
    jkPlayer_playerInfos[0].pInSector = &sectors[0];
    jkPlayer_playerInfos[1].flags = 1;
    jkPlayer_playerInfos[1].pLocalPlayer = &peer;
    sithPlayer_g_pLocalPlayerThing = &host;
    sithTime_g_msecGameTime = 100000;

    const rdVector3 near = {5.0, 0.0, 0.0}, pit = {10.0, 0.0, -0.8}, shaft = {10.0, 0.0, -9.0};
    jkCoop_RecordCheckpoint(&sectors[1], &near, NULL);
    jkCoop_RecordCheckpoint(&sectors[2], &pit, NULL);

    /* An enemy who waits there, a fall into the shaft beside it, or a death long
     * after: none of it is the room's fault. */
    die_and_come_back(&host, &sectors[2], pit, NULL, 1000);
    CHECK(host.sector == &sectors[2]);
    for (int i = 0; i < 4; ++i)
        die_and_come_back(&host, &sectors[2], host.position, &trooper, 1000);
    CHECK(host.sector == &sectors[2]);
    for (int i = 0; i < 4; ++i)
        die_and_come_back(&host, &sectors[3], shaft, &host, 1000);
    CHECK(host.sector == &sectors[2]);
    for (int i = 0; i < 4; ++i)
        die_and_come_back(&host, &sectors[2], host.position, NULL, JK_COOP_DEADLY_ROOM_MS + 1);
    CHECK(host.sector == &sectors[2]);

    /* Twice in a row right where he had come back: from the next time on it is the
     * checkpoint before. */
    die_and_come_back(&host, &sectors[2], host.position, &host, 4000);
    CHECK(host.sector == &sectors[2]);
    die_and_come_back(&host, &sectors[2], host.position, NULL, 4000);
    CHECK(host.sector == &sectors[1] && host.position.x == near.x);

    /* Neither the other one who still lives down there nor a new checkpoint draws him back. */
    peer.sector = &sectors[2];
    peer.position = pit;
    peer.attach_flags = SITH_ATTACH_SURFACE;
    peer.actorParams.health = 40.0;
    g_candidateSector = &sectors[2];
    die_and_come_back(&host, &sectors[1], near, &trooper, 60000);
    CHECK(host.sector == &sectors[1]);
    jkCoop_RecordCheckpointFromThing(&peer);
    jkCoopCheckpoint cp;
    CHECK(jkCoop_GetLatestCheckpoint(&cp) && cp.sectorIdx == 2 && cp.seq == 2);
    jkCoop_RecordCheckpoint(&sectors[2], &pit, NULL); /* as another machine may tell him */
    die_and_come_back(&host, &sectors[1], near, &trooper, 60000);
    CHECK(host.sector == &sectors[1]);

    /* With no checkpoint left there is the entrance, and the next level starts afresh. */
    jkCoop_AddDeadlyRoom(1);
    die_and_come_back(&host, &sectors[1], near, &trooper, 60000);
    CHECK(host.sector == &sectors[0]);
    g_candidateSector = NULL;
    peer.actorParams.health = 0.0;
    jkCoop_ResetLevelState();
    jkCoop_RecordCheckpoint(&sectors[2], &pit, NULL);
    die_and_come_back(&host, &sectors[2], pit, NULL, 1000);
    CHECK(host.sector == &sectors[2]);

    /* The list of old checkpoints forgets the oldest, never the latest. */
    for (int i = 0; i < JK_COOP_CHECKPOINT_MAX_OLD * 2 + 1; ++i)
        jkCoop_RecordCheckpoint(&sectors[i & 1], &near, NULL);
    CHECK(s_numOldCheckpoints == JK_COOP_CHECKPOINT_MAX_OLD);
    CHECK(s_aOldCheckpoints[s_numOldCheckpoints - 1].sectorIdx == 1);
    puts("PASS a room that kills whoever comes back in it is not used again");
}

static void test_disarmed_entry(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithMulti_SetCoopMode(1);
    Main_bMotsCompat = 1;
    SithThing thing = {0};
    SithPlayer* slot = &jkPlayer_playerInfos[1];
    thing.actorParams.pPlayer = slot;
    sithPlayer_g_pLocalPlayerThing = &thing;
    sithPlayer_g_pLocalPlayer = slot;

    /* In Stronghold the start timer runs before a waiting guest enters.
       A player with an available bin or an energy weapon still gets ammo. */
    for (int i = 0; i < 3; ++i)
    {
        jkCoopLoadout_ResetLevel();
        memset(slot->aItems, 0, sizeof(slot->aItems));
        slot->curWeaponID = SITHBIN_MOTS_NONE;
        slot->aItems[SITHBIN_MOTS_FISTS].amount = 1;
        if (i == 1) slot->aItems[SITHBIN_ENERGY].state = SITHINVENTORY_ITEM_AVAILABLE;
        if (i == 2) slot->aItems[SITHBIN_MOTS_BLASTECH].amount = 1;
        for (int respawn = 0; respawn < 2; ++respawn)
        {
            slot->aItems[SITHBIN_ENERGY].amount = 0;
            jkCoopLoadout_BeginNewPlayer(&thing);
            slot->aItems[SITHBIN_ENERGY].amount = 50;
            slot->aItems[SITHBIN_BATTERY].amount = 100;
            jkCoopLoadout_EndNewPlayer(&thing);
            CHECK(slot->aItems[SITHBIN_ENERGY].amount == (i || respawn ? 50 : 0));
            CHECK(slot->aItems[SITHBIN_BATTERY].amount == 100);
        }
    }
    puts("PASS a late Stronghold entry keeps the loadout that its mission gave it");
}

static void test_join_before_welcome(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithMulti_SetCoopMode(1);
    Main_bMotsCompat = 1;
    sithInventory_g_aTypes[SITHBIN_MOTS_FISTS].flags = ITEMINFO_WEAPON;
    sithInventory_g_aTypes[SITHBIN_MOTS_THERMAL_DETONATOR].flags = ITEMINFO_WEAPON;
    SithThing thing = {0};
    SithPlayer* slot = &jkPlayer_playerInfos[1];
    thing.actorParams.pPlayer = slot;

    /* The host shares weapon ownership before the welcome assigns our slot.
       Individual powers and ammunition never come from this message. */
    g_submodeFlags = 8;
    sithPlayer_g_pLocalPlayer = &jkPlayer_playerInfos[0];
    NETMSG_START;
    NETMSG_PUSHU8(3);
    NETMSG_PUSHU8(SITHBIN_MOTS_FISTS);
    NETMSG_PUSHU8(1);
    NETMSG_PUSHU8(SITHBIN_MOTS_THERMAL_DETONATOR);
    NETMSG_PUSHU8(8);
    NETMSG_PUSHU8(SITHBIN_F_JUMP);
    NETMSG_PUSHU8(3);
    NETMSG_END(DSS_COOP_WEAPONS);
    sithComm_netMsgTmp.netMsg.idx = sithNet_serverNetId;
    CHECK(jkCoop_ProcessMessage(&sithComm_netMsgTmp));
    CHECK(!jkPlayer_playerInfos[0].aItems[SITHBIN_MOTS_FISTS].amount);
    sithPlayer_g_pLocalPlayer = slot;
    g_submodeFlags = 0;
    jkCoopLoadout_TakeHosts(&thing, slot);
    CHECK(slot->aItems[SITHBIN_MOTS_FISTS].amount == 1);
    CHECK(slot->aItems[SITHBIN_MOTS_FISTS].state & SITHINVENTORY_ITEM_AVAILABLE);
    CHECK(slot->aItems[SITHBIN_MOTS_THERMAL_DETONATOR].amount == JK_COOP_FEW_CHARGES);
    CHECK(slot->aItems[SITHBIN_F_JUMP].amount == 0);

    slot->aItems[SITHBIN_MOTS_THERMAL_DETONATOR].amount = 0;
    slot->aItems[SITHBIN_ENERGY].amount = 7;
    jkCoopLoadout_Keep();
    jkCoop_ResetLevelState();
    CHECK(jkCoopLoadout_WasInLastMission());
    _memset(slot->aItems, 0, sizeof(slot->aItems));
    slot->aItems[SITHBIN_PLAYER_SEX].amount = 1;
    jkCoopLoadout_Bring(&thing);
    jkCoopLoadout_TakeHosts(&thing, slot);
    CHECK(slot->aItems[SITHBIN_ENERGY].amount == 7);
    CHECK(slot->aItems[SITHBIN_MOTS_THERMAL_DETONATOR].amount == 0);
    CHECK(slot->aItems[SITHBIN_PLAYER_SEX].amount == 1);
    puts("PASS pre-welcome weapons, assigned slot, personal ammo and MotS character");
}

/* A power used seven minutes into one level refused to work for the first seven
   minutes of the next, and one still in use when a level ended never again. */
static void test_powers_are_rested_in_the_next_level(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithMulti_SetCoopMode(1);
    SithThing thing = {0};
    SithPlayer* slot = &jkPlayer_playerInfos[1];
    thing.actorParams.pPlayer = slot;
    sithPlayer_g_pLocalPlayer = slot;

    slot->aItems[SITHBIN_F_PULL].amount = 4;
    slot->aItems[SITHBIN_F_PULL].state = SITHINVENTORY_ITEM_AVAILABLE | SITHINVENTORY_ITEM_ACTIVATED;
    slot->aItems[SITHBIN_F_PULL].binWait = 417;
    jkCoopLoadout_Keep();
    _memset(slot->aItems, 0, sizeof(slot->aItems));

    jkCoopLoadout_Bring(&thing);
    CHECK(slot->aItems[SITHBIN_F_PULL].amount == 4);
    CHECK(slot->aItems[SITHBIN_F_PULL].state == SITHINVENTORY_ITEM_AVAILABLE);
    CHECK(slot->aItems[SITHBIN_F_PULL].binWait < 0);
    puts("PASS powers are rested, and none is in use, when the next level begins");
}

static void test_story_vote_and_unlocked_force(void)
{
    reset_env();
    sithNet_isMulti = 1;
    sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);

    /* Direct resolution truth table */
    CHECK(jkCoop_StoryVoteResolve(3, 1, JK_COOP_VOTE_DARK) == JK_COOP_VOTE_LIGHT);
    CHECK(jkCoop_StoryVoteResolve(1, 3, JK_COOP_VOTE_LIGHT) == JK_COOP_VOTE_DARK);
    CHECK(jkCoop_StoryVoteResolve(2, 2, JK_COOP_VOTE_DARK) == JK_COOP_VOTE_DARK);
    CHECK(jkCoop_StoryVoteResolve(2, 2, JK_COOP_VOTE_LIGHT) == JK_COOP_VOTE_LIGHT);
    CHECK(jkCoop_StoryVoteResolve(2, 2, JK_COOP_VOTE_NONE) == JK_COOP_VOTE_LIGHT);

    /* 2-player tie vote where Host votes Dark breaks tie to Dark, Force remains unlocked */
    jkPlayer_maxPlayers = 2;
    jkPlayer_playerInfos[0].flags = 1;
    jkPlayer_playerInfos[1].flags = 1;
    jkCoop_StoryVoteBegin();
    jkCoop_StoryVoteCast(0, JK_COOP_VOTE_DARK);
    jkCoop_StoryVoteCast(1, JK_COOP_VOTE_LIGHT);
    jkCoopVoteState st;
    jkCoop_GetVoteState(&st);
    CHECK(st.resolved == 1);
    CHECK(st.lightVotes == 1 && st.darkVotes == 1);
    CHECK(st.winner == JK_COOP_VOTE_DARK);
    CHECK(jkCoop_IsForceAlignmentLocked() == 0);

    /* 3-player majority overrides Host vote */
    jkPlayer_maxPlayers = 3;
    jkPlayer_playerInfos[2].flags = 1;
    jkCoop_StoryVoteBegin();
    jkCoop_StoryVoteCast(0, JK_COOP_VOTE_DARK);
    jkCoop_StoryVoteCast(1, JK_COOP_VOTE_LIGHT);
    jkCoop_StoryVoteCast(2, JK_COOP_VOTE_LIGHT);
    jkCoop_GetVoteState(&st);
    CHECK(st.resolved == 1 && st.winner == JK_COOP_VOTE_LIGHT);
    CHECK(jkCoop_IsForceAlignmentLocked() == 0);
    puts("PASS Story-Only Party Vote tie-breaking and non-locked Force powers");
}

static void test_shared_bin_partials(void)
{
    reset_env();
    sithNet_isMulti = sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);
    sithMessage_g_outputstream = 1;
    sithPlayer_g_pLocalPlayer = &jkPlayer_playerInfos[0];
    SithThing host = {0}, peer = {0};
    jkPlayer_playerInfos[0].pLocalPlayer = &host;
    jkPlayer_playerInfos[1].pLocalPlayer = &peer;
    const int key = SITHBIN_KEYIMPERIAL;
    SithInventoryItem* item = &sithPlayer_g_pLocalPlayer->aItems[key];
    item->state = SITHINVENTORY_ITEM_AVAILABLE;
    jkCoop_ApplySharedBinLocally(key, 2, JK_COOP_INV_FLAG_SET_AMT, -1);
    CHECK(item->amount == 2 && jkPlayer_playerInfos[1].aItems[key].amount == 2);
    jkCoop_SyncAllSharedStateTo(8);
    SithMessage* msg = &sithComm_netMsgTmp;
    CHECK(msg->netMsg.cogMsgId == DSS_COOP_SHARED_INV);
    {
        NETMSG_IN_START(msg);
        CHECK(NETMSG_POPS16() == key);
        CHECK(NETMSG_POPU8() == (JK_COOP_INV_FLAG_SET_AMT | JK_COOP_INV_FLAG_SET_AVAIL));
        CHECK(NETMSG_POPS16() == 1);
        CHECK(NETMSG_POPF32() == 2);
    }
    jkCoop_ResetLevelState();
    sithMessage_g_outputstream = 4;
    item->amount = 3;
    jkCoop_ApplySharedBinLocally(key, 0, JK_COOP_INV_FLAG_SET_AVAIL, 0);
    jkCoop_SaveState();
    CHECK(msg->netMsg.cogMsgId == DSS_COOP_SHARED_INV);
    {
        NETMSG_IN_START(msg);
        CHECK(NETMSG_POPS16() == key);
        (void)NETMSG_POPU8();
        CHECK(NETMSG_POPS16() == 0);
        CHECK(NETMSG_POPF32() == 3);
    }
    Main_bMotsCompat = 1;
    CHECK(!jkCoop_IsSharedQuestBin(SITHBIN_MOTS_NONE + 1));
    CHECK(!jkCoop_IsSharedQuestBin(SITHBIN_MOTS_CARBO_GUN));
    jkCoop_ApplySharedBinLocally(SITHBIN_MOTS_CARBO_GUN, 1, 0, 1);
    CHECK(!jkPlayer_playerInfos[1].aItems[SITHBIN_MOTS_CARBO_GUN].amount);
    puts("PASS partial quest updates preserve other fields in join and save packets");
}

static int cancel_ready(int host, int afterVideo)
{
    CHECK(!afterVideo);
    CHECK(host == 1);
    return -1;
}

static void test_intermission_roster(void)
{
    reset_env();
    sithNet_isMulti = sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);
    jkPlayer_maxPlayers = 3;
    for (int i = 0; i < 3; ++i)
    {
        jkPlayer_playerInfos[i].flags = 1;
        jkPlayer_playerInfos[i].playerNetId = i + 1;
    }
    s_fnUiIntermissionReady = cancel_ready;
    CHECK(jkCoop_RunIntermissionReady(0) == 0);
    s_fnUiIntermissionReady = NULL;
    jkCoop_IntermissionBegin(JK_COOP_STEP_RESULTS, JK_COOP_STAGE_TALLY);
    jkCoop_SetLocalReady(1, JK_COOP_STAGE_READY);
    CHECK(!jkCoop_IsBarrierReleased());

    /* Simulate a peer ready update arriving after its slot was reassigned. */
    SithMessage msg = {0};
    msg.netMsg.msg_size = 16;
    msg.netMsg.idx = 3;
    msg.pktData[0] = 1;
    msg.pktData[1] = 1;
    msg.pktData[2] = JK_COOP_STAGE_READY;
    memcpy(msg.pktData + 4, &s_ready.place, sizeof(int32_t));
    msg.pktData[8] = 2;
    CHECK(!jkCoop_ProcessReady(&msg));
    CHECK(s_ready.readyMask == 1);
    msg.netMsg.idx = 2;
    /* The real intermission pump must dispatch, even with streams closed. */
    queuedReady = &msg;
    sithTime_g_msecGameTime = 7351;
    sithMessage_g_inputstream = 2;
    sithMessage_g_outputstream = 4;
    jkCoop_PumpNetwork();
    CHECK(!queuedReady && s_ready.readyMask == 3);
    CHECK(jkPlayer_playerInfos[1].msecLastCommTime == 7351);
    CHECK(sithMessage_g_inputstream == 2 && sithMessage_g_outputstream == 4);
    jkPlayer_playerInfos[2].flags = 0;
    jkCoop_NotifyPlayerCountChanged();
    CHECK(s_ready.connectedMask == 3 && jkCoop_IsBarrierReleased());
    jkCoop_IntermissionEnd();

    jkPlayer_playerInfos[2].flags = 1;
    jkCoop_StoryVoteBegin();
    jkCoop_StoryVoteCast(0, JK_COOP_VOTE_LIGHT);
    jkCoop_StoryVoteCast(2, JK_COOP_VOTE_DARK);
    jkPlayer_playerInfos[2].flags = 0;
    jkCoop_NotifyPlayerCountChanged();
    CHECK(!s_vote.resolved && s_vote.totalVoters == 2 && s_vote.darkVotes == 0);
    CHECK(s_vote.playerVotes[2] == JK_COOP_VOTE_NONE);
    msg.netMsg.idx = 3;
    msg.pktData[2] = JK_COOP_VOTE_DARK;
    jkCoop_ProcessVote(&msg);
    CHECK(!s_vote.resolved && !s_vote.darkVotes);
    msg.netMsg.idx = 2;
    CHECK(jkCoop_ProcessVote(&msg));
    CHECK(s_vote.resolved && s_vote.winner == JK_COOP_VOTE_LIGHT && s_vote.darkVotes == 1);
    jkCoop_StoryVoteCast(0, JK_COOP_VOTE_DARK);
    CHECK(s_vote.winner == JK_COOP_VOTE_LIGHT);
    jkPlayer_playerInfos[2].flags = 1;
    jkCoop_StoryVoteBegin();
    jkCoop_StoryVoteCast(0, JK_COOP_VOTE_DARK);
    jkCoop_StoryVoteCast(1, JK_COOP_VOTE_LIGHT);
    jkPlayer_playerInfos[2].flags = 0;
    jkCoop_NotifyPlayerCountChanged();
    CHECK(s_vote.resolved && s_vote.winner == JK_COOP_VOTE_DARK);
    CHECK(sithComm_netMsgTmp.netMsg.cogMsgId == DSS_COOP_VOTE);
    CHECK(sithComm_netMsgTmp.pktData[3] == 1 && sithComm_netMsgTmp.pktData[4] == JK_COOP_VOTE_DARK);

    /* Headless clients must never advance without an authoritative result. */
    sithNet_isServer = 0;
    playerThingIdx = 1;
    jkCoop_IntermissionBegin(JK_COOP_STEP_RESULTS, JK_COOP_STAGE_TALLY);
    CHECK(!jkCoop_RunIntermissionReady(0));
    CHECK(jkCoop_RunStoryVote() == JK_COOP_VOTE_NONE);
    jkCoop_IntermissionBegin(JK_COOP_STEP_RESULTS, JK_COOP_STAGE_READY);
    memset(&msg, 0, sizeof(msg));
    msg.netMsg.msg_size = 16;
    msg.netMsg.idx = 3;
    msg.pktData[3] = 1;
    memcpy(msg.pktData + 4, &s_ready.place, sizeof(int32_t));
    CHECK(!jkCoop_ProcessReady(&msg));
    CHECK(!jkCoop_IsBarrierReleased());
    msg.netMsg.idx = sithNet_serverNetId;
    CHECK(jkCoop_ProcessReady(&msg) && jkCoop_IsBarrierReleased());

    jkCoop_StoryVoteBegin();
    memset(&msg, 0, sizeof(msg));
    msg.netMsg.msg_size = 13;
    msg.netMsg.idx = 3;
    msg.pktData[3] = 1;
    msg.pktData[4] = JK_COOP_VOTE_DARK;
    jkCoop_ProcessVote(&msg);
    CHECK(!s_vote.resolved);
    msg.netMsg.idx = sithNet_serverNetId;
    CHECK(jkCoop_ProcessVote(&msg) && s_vote.resolved && s_vote.winner == JK_COOP_VOTE_DARK);
    msg.pktData[3] = 0;
    msg.pktData[4] = JK_COOP_VOTE_LIGHT;
    jkCoop_ProcessVote(&msg);
    CHECK(s_vote.resolved && s_vote.winner == JK_COOP_VOTE_DARK);

    sithMulti_quitGameState = 2;
    uint32_t disconnectTime = g_clock;
    jkCoop_IntermissionBegin(JK_COOP_STEP_RESULTS, JK_COOP_STAGE_TALLY);
    CHECK(!jkCoop_RunIntermissionReady(0));
    CHECK(jkCoop_RunStoryVote() == JK_COOP_VOTE_NONE);
    CHECK(g_clock == disconnectTime);
    puts("PASS ready/vote roster changes, slot reuse, cancellation and client timeout");
}

static void test_movetopos_334_fix(void)
{
    reset_env();
    SithSector sec0 = {0, 0, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}}, sec1 = {1, 0, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};

    /* 1. SITH_MT_PATH (door/elevator): small delta must reliably snap to pPos without corrupting trackParams */
    SithThing door = {0};
    door.moveType = SITH_MT_PATH;
    door.sector = &sec0;
    door.position = (rdVector3){1.0, 2.0, 3.0};
    door.trackParams.flags = 0x1234;
    door.trackParams.vel = (rdVector3){0.1, 0.2, 0.3};
    door.trackParams.sentinel = 0xDEADBEEFu;

    rdVector3 newDoorPos = {1.1, 2.05, 3.0}; /* < 0.5 delta: old uninitialized a1 bug could fail or corrupt */
    sithDSSThing_MoveToPos(&door, &newDoorPos, &sec1);
    CHECK_NEAR(door.position.x, 1.1, 1e-6);
    CHECK_NEAR(door.position.y, 2.05, 1e-6);
    CHECK_NEAR(door.position.z, 3.0, 1e-6);
    CHECK(door.sector == &sec1);
    CHECK(door.trackParams.flags == 0x1234 && door.trackParams.sentinel == 0xDEADBEEFu);

    /* 2. SITH_MT_NONE (static prop): small delta must update position & sector cleanly */
    SithThing prop = {0};
    prop.moveType = SITH_MT_NONE;
    prop.sector = &sec0;
    prop.position = (rdVector3){4.0, 5.0, 6.0};
    rdVector3 newPropPos = {4.05, 5.0, 6.0};
    sithDSSThing_MoveToPos(&prop, &newPropPos, &sec1);
    CHECK_NEAR(prop.position.x, 4.05, 1e-6);
    CHECK(prop.sector == &sec1);

    /* 3. SITH_MT_PHYSICS: small delta sets corrective velocity, large delta >= 0.5 snaps */
    SithThing phys = {0};
    phys.moveType = SITH_MT_PHYSICS;
    phys.sector = &sec0;
    phys.position = (rdVector3){0.0, 0.0, 0.0};
    phys.physicsParams.vel = (rdVector3){0.0, 0.0, 0.0};
    rdVector3 smallStep = {0.2, 0.0, 0.0};
    sithDSSThing_MoveToPos(&phys, &smallStep, &sec1);
    CHECK_NEAR(phys.physicsParams.vel.x, 0.8, 1e-5);

    rdVector3 bigStep = {5.0, 0.0, 0.0};
    sithDSSThing_MoveToPos(&phys, &bigStep, &sec1);
    CHECK_NEAR(phys.position.x, 5.0, 1e-6);
    CHECK(phys.sector == &sec1);
    puts("PASS sithDSSThing_MoveToPos #334 non-physics fix");
}

static void build_aistatus_msg(SithMessage* out, int16_t thingRef, int32_t guidVal, int16_t classIdx, uint32_t loadedFrames, uint32_t actualFramesWritten)
{
    memset(&sithComm_netMsgTmp, 0, sizeof(sithComm_netMsgTmp));
    NETMSG_START;
    NETMSG_PUSHS16(thingRef);
    if (thingRef == -2)
        NETMSG_PUSHS32(guidVal);
    NETMSG_PUSHS16(classIdx);
    NETMSG_PUSHU32(0); /* flags (no MOVING/TURNING/FLEEING) */
    NETMSG_PUSHU32(100); /* nextUpdate */
    NETMSG_PUSHS16(-1); /* pMoveThing */
    rdVector3 z = {0.0, 0.0, 0.0};
    NETMSG_PUSHVEC3(z);
    NETMSG_PUSHVEC3(z);
    NETMSG_PUSHU32(0);
    NETMSG_PUSHS16(-1); /* pDistractor */
    NETMSG_PUSHVEC3(z);
    NETMSG_PUSHVEC3(z);
    NETMSG_PUSHU32(0);
    NETMSG_PUSHF32(1.0f);
    NETMSG_PUSHVEC3(z); /* position */
    NETMSG_PUSHVEC3(z); /* orient */
    NETMSG_PUSHU32(0); /* field_288 */
    NETMSG_PUSHU32(0); /* field_28C */
    NETMSG_PUSHU32(loadedFrames);
    for (uint32_t i = 0; i < actualFramesWritten; ++i)
    {
        rdVector3 f = {(flex_t)i, (flex_t)(i + 1), 0.0};
        NETMSG_PUSHVEC3(f);
    }
    NETMSG_END(DSS_AISTATUS);
    *out = sithComm_netMsgTmp;
}

static void test_aistatus_leak_and_bounds_fix(void)
{
    reset_env();
    SithAIClass classes[2] = {{0, -1.0, 0}, {1, 1.0, 0}};
    SithWorld world = {0};
    world.aAIClasses = classes;
    world.numAIClasses = 2;
    sithWorld_g_pCurrentWorld = &world;

    SithAIControlBlock ai = {0};
    SithThing enemy = {0};
    enemy.idx = 7;
    enemy.guid = 0x10042;
    enemy.type = SITH_THING_ACTOR;
    enemy.controlType = SITH_CT_AI;
    enemy.actor = &ai;
    ai.thing = &enemy;
    g_lookupThings[0] = &enemy;
    g_lookupCount = 1;

    SithMessage msg;
    /* 1. Negative AI class index must be rejected without OOB read */
    build_aistatus_msg(&msg, 7, 0, -1, 0, 0);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 0);

    /* 2. Out-of-bounds AI class index must be rejected */
    build_aistatus_msg(&msg, 7, 0, 2, 0, 0);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 0);

    /* 3. GUID sentinel (-2) resolves dynamically spawned enemy by GUID */
    build_aistatus_msg(&msg, -2, 0x10042, 0, 4, 4);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 1);
    CHECK(ai.loadedFrames == 4 && ai.aFrames != NULL);
    CHECK_NEAR(ai.aFrames[3].x, 3.0, 1e-6);

    /* 4. Repeated packets with aFrames must free previous buffer (verified by ASan/LSan!) */
    build_aistatus_msg(&msg, 7, 0, 1, 2, 2);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 1);
    CHECK(ai.loadedFrames == 2 && ai.aFrames != NULL);
    CHECK(ai.pClass == &classes[1]);

    /* 5. Truncated/oversized frame count rejected cleanly without leak or OOB read */
    build_aistatus_msg(&msg, 7, 0, 1, 50, 1);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 0);
    CHECK(ai.loadedFrames == 0 && ai.aFrames == NULL);

    /* 6. Zero-frame packet frees existing aFrames cleanly (no leak!) */
    build_aistatus_msg(&msg, 7, 0, 1, 3, 3);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 1);
    CHECK(ai.aFrames != NULL);
    build_aistatus_msg(&msg, 7, 0, 1, 0, 0);
    CHECK(sithDSS_ProcessAIStatus(&msg) == 1);
    CHECK(ai.loadedFrames == 0 && ai.aFrames == NULL);
    puts("PASS sithDSS_ProcessAIStatus guid lookup, bounds checks, and zero-leak aFrames handling");
}

// A joiner's game runs the level's own COGs as it starts, as the host's does. What
// they make then comes from the host, so the joiner's game leaves it out.
static void test_things_made_as_a_level_starts(void)
{
    static const struct { uint32_t type; int32_t life; int sent; const char* what; } things[] = {
        {SITH_THING_ACTOR, 0, 1, "an enemy (00_replaceenemy.cog)"}, {SITH_THING_COG, 0, 1, "a crate (02_cratepuzzle_a.cog)"},
        {SITH_THING_ITEM, 0, 1, "an item"}, {SITH_THING_GHOST, 0, 1, "a ghost"}, {SITH_THING_DEBRIS, 0, 1, "debris that stays"},
        {SITH_THING_DEBRIS, 2000, 0, "debris that goes"}, {SITH_THING_PARTICLE, 500, 0, "a puff of smoke"},
        {SITH_THING_WEAPON, 0, 0, "a shot"}, {SITH_THING_EXPLOSION, 100, 0, "an explosion"},
    };
    for (size_t i = 0; i < sizeof(things) / sizeof(things[0]); i++)
    {
        SithThing tmpl;
        memset(&tmpl, 0, sizeof(tmpl));
        tmpl.type = things[i].type;
        tmpl.msecLifeLeft = things[i].life;
        sithCog level = {.trigId = SITH_MESSAGE_STARTUP}, mine = {.flags = SITH_COG_LOCAL, .trigId = SITH_MESSAGE_STARTUP}, later = {.trigId = SITH_MESSAGE_STARTUP + 1};
        // The host's side of it (sithMulti_Update, stage 3).
        int sent = sithThing_CanSync(&tmpl) && tmpl.type != SITH_THING_WEAPON && tmpl.type != SITH_THING_EXPLOSION;
        CHECK(sent == things[i].sent);

        reset_env();
        sithNet_isMulti = 1;
        sithMulti_SetCoopMode(1);
        sithNet_isServer = 0;
        int shared = sent && tmpl.type != SITH_THING_DEBRIS;
        CHECK(sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&level, &tmpl) == shared);
        CHECK(sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&mine, &tmpl) == shared);
        g_starting = 1;
        CHECK(sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&later, &tmpl) == shared);
        g_starting = 0;
        // After the start only enemies are left out, as before.
        CHECK(sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&later, &tmpl) == (tmpl.type == SITH_THING_ACTOR));
        CHECK(!sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&level, NULL));
        sithNet_isServer = 1;
        CHECK(!sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&level, &tmpl));

        // Any other game makes them as it always did.
        sithNet_isServer = 0;
        sithMulti_SetCoopMode(0);
        CHECK(!sithCogFunctionThing_ShouldSkipCoopClientActorCreate(&level, &tmpl));
    }
    puts("PASS a joiner leaves the things a level starts with to the host");
}

/* Three MotS levels set up what the player carries on a timer, which only the
 * host's game runs, for the host's player. A guest's game runs those itself. */
static void test_loadout_timers(void)
{
    enum { KYLE, ORDINARY, MARA, PRISON, NUM_SCRIPTS, OTHER_MESSAGE = SITH_MESSAGE_TIMER + 1 };
    sithCog cogs[NUM_SCRIPTS];
    for (int i = 0; i < NUM_SCRIPTS; ++i)
        cogs[i] = (sithCog){.trigId = SITH_MESSAGE_TIMER, .pScript = &levelScripts[i]};

    /* A guest in a MotS campaign, the host, a JK campaign, and an ordinary MotS match. */
    for (int who = 0; who < 4; ++who)
    {
        reset_env();
        sithNet_isMulti = 1;
        Main_bMotsCompat = who != 2;
        sithNet_isServer = who == 1;
        sithMulti_SetCoopMode(who != 3);
        for (int i = 0; i < NUM_SCRIPTS; ++i)
        {
            sithCog_g_pMasterCog = &cogs[i];
            int own = who == 0 && i != ORDINARY;
            CHECK(sithCog_IsCoopLoadoutTimer(&cogs[i], SITH_MESSAGE_TIMER, 8) == own);
            CHECK(sithCog_IsCoopLoadoutTimer(&cogs[i], SITH_MESSAGE_TIMER, 3) == (own && i != MARA));
            CHECK(!sithCog_IsCoopLoadoutTimer(&cogs[i], OTHER_MESSAGE, 8));
            sithCog copy = cogs[i];
            CHECK(!sithCog_IsCoopLoadoutTimer(&copy, SITH_MESSAGE_TIMER, 8));
        }
        CHECK(!sithCog_IsCoopLoadoutTimer(NULL, SITH_MESSAGE_TIMER, 8));
    }

    /* Mara's loadout on a guest who comes later: hers in full, but the key the party has found stays. */
    reset_env();
    sithNet_isMulti = 1;
    Main_bMotsCompat = 1;
    sithMulti_SetCoopMode(1);
    sithMessage_g_outputstream = 5;
    SithThing guest = {0};
    guest.type = SITH_THING_PLAYER;
    guest.actorParams.pPlayer = &jkPlayer_playerInfos[1];
    jkPlayer_playerInfos[1].pLocalPlayer = &guest;
    sithPlayer_g_pLocalPlayerThing = &guest;
    sithPlayer_g_pLocalPlayer = &jkPlayer_playerInfos[1];
    SithInventoryItem* items = jkPlayer_playerInfos[1].aItems;
    items[SITHBIN_KEYIMPERIAL + 3].amount = 1;
    items[SITHBIN_F_JUMP].amount = 3;
    items[SITHBIN_MOTS_FISTS + 5].amount = 1;
    sithCog_g_pMasterCog = &cogs[MARA];
    cogs[MARA].senderId = 8;
    cogThing = &guest;
    const struct { uint32_t bin; double amount, then; } set[] = {
        {SITHBIN_KEYIMPERIAL + 3, 0, 1}, {SITHBIN_F_JUMP, 1, 1}, {SITHBIN_MOTS_FISTS + 5, 0, 0}, {SITHBIN_ENERGY, 50, 50}};
    for (size_t i = 0; i < sizeof(set) / sizeof(set[0]); ++i)
    {
        cogBin = set[i].bin;
        cogAmount = set[i].amount;
        sithCogFunctionThing_SetInventory(&cogs[MARA]);
        CHECK_NEAR(items[set[i].bin].amount, set[i].then, 1e-6);
    }
    CHECK(g_sentMessages == 0);

    /* Used up in a door, the same key goes for everybody, as before. */
    cogs[MARA].trigId = OTHER_MESSAGE;
    cogBin = SITHBIN_KEYIMPERIAL + 3;
    cogAmount = 0;
    sithCogFunctionThing_SetInventory(&cogs[MARA]);
    CHECK_NEAR(items[SITHBIN_KEYIMPERIAL + 3].amount, 0, 1e-6);
    CHECK(g_sentMessages == 1 && g_recipient == sithNet_serverNetId);
    sithCog_g_pMasterCog = NULL;
    puts("PASS a guest's game sets up its own player's powers and weapons, and leaves the party's keys");
}

/* 00_secretareas.cog counts a level's secrets as it starts: SetInv(player, 70, 0)
 * and SetInv(player, 71, maxSecrets). In a guest's game its count begins with the
 * host's, and a late joiner's comes when some may have been found. */
static void test_shared_things_as_a_level_starts(void)
{
    enum { SECRETS = SITHBIN_SECRETS, IN_LEVEL = SITHBIN_MAXSECRETS, KEY = SITHBIN_KEYIMPERIAL + 3 };
    /* A guest in a campaign, the host, and somebody in an ordinary match, in both games. */
    for (int mots = 0; mots < 2; ++mots)
        for (int who = 0; who < 3; ++who)
        {
            reset_env();
            Main_bMotsCompat = mots;
            sithNet_isMulti = 1;
            sithNet_isServer = who == 1;
            sithMulti_SetCoopMode(who != 2);
            sithMessage_g_outputstream = 5;
            SithThing player = {0};
            player.type = SITH_THING_PLAYER;
            player.actorParams.pPlayer = &jkPlayer_playerInfos[0];
            jkPlayer_playerInfos[0].pLocalPlayer = &player;
            sithPlayer_g_pLocalPlayerThing = &player;
            sithPlayer_g_pLocalPlayer = &jkPlayer_playerInfos[0];
            SithInventoryItem* items = jkPlayer_playerInfos[0].aItems;
            items[SECRETS].amount = 2;
            items[IN_LEVEL].amount = 6;
            items[KEY].amount = 1;

            sithCog secretAreas = {.trigId = SITH_MESSAGE_STARTUP};
            cogThing = &player;
            const struct { uint32_t bin; double amount; } set[] = {{SECRETS, 0}, {IN_LEVEL, 12}, {KEY, 0}, {SITHBIN_STRINGOFFS, 1000}};
            for (size_t i = 0; i < sizeof(set) / sizeof(set[0]); ++i)
            {
                double before = items[set[i].bin].amount;
                int sent = g_sentMessages;
                cogBin = set[i].bin;
                cogAmount = set[i].amount;
                sithCogFunctionThing_SetInventory(&secretAreas);
                CHECK_NEAR(items[set[i].bin].amount, who == 0 ? before : set[i].amount, 1e-6);
                CHECK(g_sentMessages - sent == (who == 1));
            }

            /* The player's own things are set in every game. */
            cogBin = SITHBIN_SHIELDS;
            cogAmount = 50;
            sithCogFunctionThing_SetInventory(&secretAreas);
            CHECK_NEAR(items[SITHBIN_SHIELDS].amount, 50, 1e-6);

            /* After the start, what a guest finds or uses up counts for the party. */
            secretAreas.trigId = SITH_MESSAGE_STARTUP + 1;
            int sent = g_sentMessages;
            cogBin = KEY;
            cogAmount = 3;
            sithCogFunctionThing_SetInventory(&secretAreas);
            CHECK_NEAR(items[KEY].amount, 3, 1e-6);
            CHECK(g_sentMessages - sent == (who != 2));

            /* Only the host sets the secret totals, even after startup. */
            sent = g_sentMessages;
            double oldCount = items[SECRETS].amount;
            cogBin = SECRETS;
            sithCogFunctionThing_SetInventory(&secretAreas);
            CHECK_NEAR(items[SECRETS].amount, who == 0 ? oldCount : 3, 1e-6);
            CHECK(g_sentMessages - sent == (who == 1));
        }
    reset_env();
    puts("PASS a guest's game leaves the party's keys, secrets and objectives to the host as a level starts");
}

/* MotS's Force well counts by single player's rules in a campaign, for host and
 * guest. Every other script, and an ordinary match, still hears of a match. */
static void test_force_well(void)
{
    sithCog well = {.trigId = SITH_MESSAGE_STARTUP, .pScript = &levelScripts[4]}, jump = {.trigId = SITH_MESSAGE_STARTUP, .pScript = &levelScripts[5]};
    reset_env();
    Main_bMotsCompat = sithNet_isMulti = 1;
    sithMulti_SetCoopMode(1);
    jkCoopCall call = {.pCog = &well, .result = -1};
    CHECK(jkCoopVerbs_Alone(&call) && call.result == 0);
    call.pCog = &jump;
    CHECK(!jkCoopVerbs_Alone(&call));
    sithCogFunction_IsMulti(&jump);
    CHECK(cogPushed == 1);
    sithMulti_SetCoopMode(0);
    sithCogFunction_IsMulti(&well);
    CHECK(cogPushed == 1);
    sithNet_isMulti = 0;
    sithCogFunction_IsMulti(&well);
    CHECK(cogPushed == 0);
    puts("PASS the Force well fills by a player's rank in a MotS campaign");
}

/* The campaign's last level leads to the credits, and from there to the main
 * menu. Its game is closed on the way: a guest's at once, the host's when the
 * guest has had time to hear of the end, or when the credits are skipped. */
enum { JK_GAMEMODE_MAIN = 3, JK_GAMEMODE_GAMEPLAY = 5, JK_GAMEMODE_CREDITS = 13 };
static int jkGuiRend_menuNestDepth, jkGuiRend_bStateChangePending, jkSmack_stopTick, jkSmack_nextGuiState;
static int g_creditsThere, g_creditsOver, g_roomsClosed;
static uint32_t sithComm_version;
static int jkCredits_Show(void) { return g_creditsThere; }
static int jkCredits_Tick(void) { return g_creditsOver; }
static void jkCredits_Skip(void) {}
static void sithEvent_RegisterTask(int id, void* fn, uint32_t rate, int mode) { (void)id; (void)fn; (void)rate; (void)mode; }
static void sithDSSThing_ResetRemovedGuids(void) {}
static void stdComm_Close(void) { ++g_roomsClosed; }
static void stdComm_CloseConnection(void) {}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "actual_credits.inc"
#pragma GCC diagnostic pop

static void test_credits_close_the_game(void)
{
    for (int server = 0; server < 2; ++server)
        for (int skipped = 0; skipped < 2; ++skipped)
        {
            reset_env();
            g_clock = 0xfffff000u; /* the clock starts again during the credits */
            g_creditsThere = 1;
            g_creditsOver = g_roomsClosed = jkSmack_nextGuiState = 0;
            sithNet_isMulti = 1;
            sithNet_isServer = server;
            sithMulti_SetCoopMode(1);
            jkPlayer_setDiff = 1;
            jkCoopSessionConfig cfg;
            jkCoop_InitDefaultConfig(&cfg);
            cfg.difficulty = 2;
            jkCoop_ApplySessionConfig(&cfg);
            s_kept = KEPT_MISSION;
            CHECK(jkPlayer_setDiff == 2 && sithMulti_IsCoop());

            jkMain_CreditsShow(JK_GAMEMODE_CREDITS, JK_GAMEMODE_GAMEPLAY);
            CHECK(sithNet_isMulti && !g_roomsClosed);
            if (!skipped)
            {
                jkMain_CreditsTick(JK_GAMEMODE_CREDITS);
                CHECK(sithNet_isMulti == server && g_roomsClosed == !server);
                g_clock += 4999;
                jkMain_CreditsTick(JK_GAMEMODE_CREDITS);
                CHECK(sithNet_isMulti == server);
                ++g_clock;
                jkMain_CreditsTick(JK_GAMEMODE_CREDITS);
                CHECK(!sithNet_isMulti && g_roomsClosed == 1);
                CHECK(jkSmack_nextGuiState == 0); /* the credits go on */
                g_creditsOver = 1;
                jkMain_CreditsTick(JK_GAMEMODE_CREDITS);
                CHECK(jkSmack_nextGuiState == JK_GAMEMODE_MAIN);
            }
            jkMain_CreditsLeave(JK_GAMEMODE_CREDITS, JK_GAMEMODE_MAIN);

            /* Nothing of the campaign is left for the next game. */
            CHECK(!sithNet_isMulti && !sithNet_isServer && !sithMulti_IsCoop());
            CHECK(!jkCoopLoadout_WasInLastMission() && jkPlayer_setDiff == 1);
            CHECK(g_roomsClosed == 1);

            /* The credits from the main menu have no game to close. */
            jkMain_CreditsShow(JK_GAMEMODE_CREDITS, JK_GAMEMODE_MAIN);
            g_clock += 6000;
            jkMain_CreditsTick(JK_GAMEMODE_CREDITS);
            jkMain_CreditsLeave(JK_GAMEMODE_CREDITS, JK_GAMEMODE_MAIN);
            CHECK(g_roomsClosed == 1);
        }

    /* Without the credits' text it goes straight to the main menu. */
    reset_env();
    g_creditsThere = g_roomsClosed = jkSmack_nextGuiState = 0;
    sithNet_isMulti = sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);
    jkMain_CreditsShow(JK_GAMEMODE_CREDITS, JK_GAMEMODE_GAMEPLAY);
    CHECK(jkSmack_nextGuiState == JK_GAMEMODE_MAIN);
    jkMain_CreditsLeave(JK_GAMEMODE_CREDITS, JK_GAMEMODE_MAIN);
    CHECK(!sithNet_isMulti && g_roomsClosed == 1);
    reset_env();
    puts("PASS a finished campaign's game is closed during the credits, and leaves nothing for the next one");
}

/* The lift of the upper temple that takes one player and never came back. */
static void arrive(SithThing* thing)
{
    if (thing->trackParams.flags) { thing->curframe = thing->goalframe; thing->trackParams.flags = 0; }
}
static void test_one_man_lift(void)
{
    reset_env();
    Main_bMotsCompat = sithNet_isMulti = sithNet_isServer = 1;
    sithMulti_SetCoopMode(1);
    enum { FLOOR = 1, ROOF, DOOR, HOST, PEER };
    SithThing things[6];
    memset(things, 0, sizeof(things));
    for (int i = FLOOR; i <= DOOR; ++i)
    {
        things[i].type = 1;
        things[i].moveType = SITH_MT_PATH;
        things[i].trackParams.loadedFrames = 2;
    }
    for (int i = HOST; i <= PEER; ++i)
    {
        things[i].type = SITH_THING_PLAYER;
        things[i].moveType = SITH_MT_PHYSICS;
        things[i].actorParams.health = 100.0;
        things[i].position.x = 9.0;
    }
    SithCogSymbol symbols[6] = {{{{0}}}, {{{515}}}, {{{515}}}, {{{FLOOR}}}, {{{ROOF}}}, {{{DOOR}}}};
    SithCogSymbolTable table = {symbols};
    SithCogScript script = {.aSymRefs = {{1}, {2}, {3}, {4}, {5}}, .numSymbolRefs = 5}, otherScript = {.numSymbolRefs = 1};
    sithCog cogs[2] = {{.pScript = &otherScript, .pSymbolTable = &table}, {.pScript = &script, .pSymbolTable = &table}};
    tHashTable names = {"s5l3_secretelev.cog", &script};
    SithWorld world;
    memset(&world, 0, sizeof(world));
    world.aThings = things;
    world.numThings = 5;
    world.aCogs = cogs;
    world.numCogs = 2;
    sithWorld_g_pCurrentWorld = &world;
    jkPlayer_maxPlayers = 2;
    memset(jkPlayer_playerInfos, 0, sizeof(jkPlayer_playerInfos));
    for (int i = 0; i < 2; ++i) { jkPlayer_playerInfos[i].flags = 1; jkPlayer_playerInfos[i].pLocalPlayer = &things[HOST + i]; }
    memset(&s_oneManLift, 0, sizeof(s_oneManLift));
    sithTime_g_msecGameTime = 50000;
    g_pathMoves = 0;

    /* Another level: nothing of that name. The door shut and nobody away yet: nothing to do. */
    things[FLOOR].curframe = things[ROOF].curframe = things[DOOR].curframe = 1;
    sithCog_g_pHashtable = NULL;
    for (int i = 0; i < 9; ++i, sithTime_g_msecGameTime += 1000) jkCoop_TickOneManLift(0);
    tHashTable others = {"s4l1_fly.cog", &script};
    sithCog_g_pHashtable = &others;
    for (int i = 0; i < 9; ++i, sithTime_g_msecGameTime += 1000) jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 0);
    sithCog_g_pHashtable = &names;
    things[FLOOR].curframe = things[ROOF].curframe = 0;
    for (int i = 0; i < 9; ++i, sithTime_g_msecGameTime += 1000) jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 0 && things[DOOR].curframe == 1);

    /* Down with the host, who takes his time. */
    things[FLOOR].position.z = -4.35;
    things[FLOOR].curframe = things[ROOF].curframe = 1;
    things[HOST].position.x = 0.1;
    things[HOST].position.z = -4.2;
    for (int i = 0; i < 9; ++i, sithTime_g_msecGameTime += 1000) jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 0);
    /* He is off, and once it has been empty for a while it comes up, door last. */
    things[HOST].position.x = 1.0;
    jkCoop_TickOneManLift(0);
    sithTime_g_msecGameTime += JK_COOP_LIFT_REST_MS - 2;
    jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 0);
    sithTime_g_msecGameTime += 4;
    jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 2 && things[FLOOR].goalframe == 0 && things[ROOF].goalframe == 0 && !things[DOOR].trackParams.flags);
    for (int i = 0; i < 9; ++i, sithTime_g_msecGameTime += 1000) jkCoop_TickOneManLift(0); /* on its way */
    CHECK(g_pathMoves == 2);
    arrive(&things[FLOOR]);
    arrive(&things[ROOF]);
    jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 3 && things[DOOR].goalframe == 0 && things[DOOR].trackParams.flags);
    arrive(&things[DOOR]);
    for (int i = 0; i < 9; ++i, sithTime_g_msecGameTime += 1000) jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 3 && things[DOOR].curframe == 0);

    /* It left with nobody aboard, and somebody dead does not hold it. */
    things[FLOOR].curframe = things[ROOF].curframe = things[DOOR].curframe = 1;
    things[PEER].position.x = 0.0;
    things[PEER].position.z = -4.2;
    things[PEER].flags = SITH_TF_DEAD;
    things[PEER].actorParams.health = 0.0;
    jkCoop_TickOneManLift(0);
    sithTime_g_msecGameTime += JK_COOP_LIFT_REST_MS + 1;
    jkCoop_TickOneManLift(0);
    CHECK(g_pathMoves == 5 && things[FLOOR].goalframe == 0);
    sithCog_g_pHashtable = NULL;
    sithWorld_g_pCurrentWorld = NULL;
    printf("PASS lift for one comes back for the other player\n");
}

int main(void)
{
    test_credits_close_the_game();
    test_force_well();
    test_loadout_timers();
    test_shared_things_as_a_level_starts();
    test_things_made_as_a_level_starts();
    test_campaign_end_level();
    test_jkcp_wire_metadata();
    test_sithmulti_iscoop_and_rules();
    test_own_settings();
    test_senders();
    test_seen_enemies();
    test_saved_state();
    test_left_as_a_level_ends();
    test_scaling_and_scoring();
    test_scene_ends_with_host();
    test_checkpoint_respawn_and_living_fallback();
    test_checkpoint_proof();
    test_rooms_that_kill_the_returned();
    test_one_man_lift();
    test_disarmed_entry();
    test_join_before_welcome();
    test_powers_are_rested_in_the_next_level();
    test_story_vote_and_unlocked_force();
    test_shared_bin_partials();
    test_intermission_roster();
    test_movetopos_334_fix();
    test_aistatus_leak_and_bounds_fix();
    printf("coop core: %d checks passed\n", g_checks);
    return 0;
}
