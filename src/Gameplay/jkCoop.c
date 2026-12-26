#include "jkCoop.h"

#include "Devices/sithComm.h"
#include "Devices/sithConsole.h"
#include "Dss/jkDSS.h"
#include "Dss/sithMulti.h"
#include "Dss/sithDSSThing.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "Engine/sithPhysics.h"
#include "Gameplay/jkCoopAlert.h"
#include "Gameplay/jkCoopEntry.h"
#include "Gameplay/jkCoopFoes.h"
#include "Gameplay/jkCoopLoadout.h"
#include "Gameplay/jkCoopLook.h"
#include "Gameplay/jkCoopShow.h"
#include "Gameplay/jkCoopVerbs.h"
#include "Gameplay/jkCoopStart.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithTime.h"
#include "General/stdConffile.h"
#include "General/stdHashtbl.h"
#include "General/stdMath.h"
#include "General/stdString.h"
#include "Main/jkCutscene.h"
#include "Main/jkDev.h"
#include "Main/jkEpisode.h"
#include "Main/jkMain.h"
#include "Main/jkStrings.h"
#include "Main/Main.h"
#include "Win95/stdComm.h"
#include "World/jkPlayer.h"
#include "World/sithItem.h"
#include "World/sithSector.h"
#include "World/sithSoundClass.h"
#include "World/sithSurface.h"
#include "World/sithTemplate.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithWeapon.h"
#include "World/sithWorld.h"
#include "Cog/jkCog.h"
#include "Cog/sithCog.h"
#include "stdPlatform.h"
#include "jk.h"

#include <ctype.h>
#include <math.h>
#include <string.h>
#if defined(SDL2_RENDER)
#include "SDL2_helper.h"
#elif defined(_WIN32)
#include <windows.h>
#elif defined(PLATFORM_POSIX)
#include <unistd.h>
#endif

static void jkCoop_SleepMs(uint32_t ms)
{
#if defined(SDL2_RENDER)
    SDL_Delay(ms);
#elif defined(_WIN32)
    Sleep(ms);
#elif defined(PLATFORM_POSIX)
    usleep(ms * 1000u);
#else
    (void)ms;
#endif
}

#define JK_COOP_INV_FLAG_SET_AMT    (0x01)
#define JK_COOP_INV_FLAG_SET_AVAIL  (0x02)

#define JK_COOP_WIPE_DELAY_MS       (2500u)
#define JK_COOP_CHECKPOINT_MIN_MS   (5000u)
#define JK_COOP_CHECKPOINT_PROOF_MS (2500u)
#define JK_COOP_CHECKPOINT_MAX_OLD  (8)
#define JK_COOP_DEADLY_ROOM_MS      (15000u)
#define JK_COOP_DEADLY_ROOM_MAX     (16)
#define JK_COOP_LIFT_REST_MS        (2000u)
#define JK_COOP_ONE_MAN_LIFTS       (3)

typedef struct jkCoopSharedBinEntry
{
    uint8_t valid;
    uint8_t available;
    flex32_t amount;
} jkCoopSharedBinEntry;

static jkCoopSessionConfig s_cfg;
static int s_cfgInitialized = 0;

static jkCoopCheckpoint s_checkpoint;
static int s_respawnMate = -1;
static uint32_t s_lastAutoCheckpointMs = 0;

// The place that becomes the next checkpoint once it has proved safe.
static struct
{
    int valid;
    int32_t thingIdx;
    int32_t sectorIdx;
    rdVector3 pos;
    rdVector3 pyr;
    flex_t health;
    uint32_t startedMs;
} s_checkpointTrial;

// The checkpoints before the latest one, for when that lies in a room that kills
// whoever comes back to life in it (jkCoop_NoteLocalDeath).
static jkCoopCheckpoint s_aOldCheckpoints[JK_COOP_CHECKPOINT_MAX_OLD];
static int s_numOldCheckpoints = 0;
static int32_t s_aDeadlyRooms[JK_COOP_DEADLY_ROOM_MAX];
static int s_numDeadlyRooms = 0;
static struct
{
    int bDied;           // and hasn't come back yet
    int bCameBack;       // where and when they last did
    int32_t sectorIdx;
    rdVector3 pos;
    uint32_t atMs;
    int deaths;          // in a row, each right where they had come back
} s_comeback;

// A lift that takes one player and never comes back (jkCoop_TickOneManLift).
static struct
{
    uint32_t emptySinceMs;
    uint32_t boardedMs; // somebody has stood on it since, for a ride without the script
    uint8_t bComingBack;
    uint8_t bByHand;    // its script has had its one run
} s_oneManLift[JK_COOP_ONE_MAN_LIFTS];

// Whom this player has warped to of late (jkCoop_WarpToTeammate).
#define JK_COOP_WARP_NEAR ((flex_t)5.0)
#define JK_COOP_WARP_AGAIN_MS (30000u)
static struct
{
    uint32_t beenMask;
    uint32_t atMs;
} s_warp;

// Since when a scene holds the whole party (0: none does).
static int s_bSceneHeld = 0;
static uint32_t s_sceneHoldMs = 0;

static uint32_t s_wipeDetectedAtMs = 0;
static int s_wipeReloadSent = 0;

static int s_endLevelAccepted = 0;
static int s_pendingEndLevelPath = 1;
static int s_levelStart = 0;

// What the host's game last put the players' camera on, for who watches.
#define JK_COOP_SCENE_MAX_MS (90000u) // no scene is that long: its end went missing
static int s_sceneFocusGuid = -1;
static uint32_t s_sceneFocusMs = 0;

static jkCoopSharedBinEntry s_sharedBins[SITHBIN_NUMBINS];

static jkCoopReadyState s_ready;
static jkCoopVoteState s_vote;
static uint32_t s_lastPumpKeepaliveMs = 0;
static uint32_t s_aHeardMs[32]; // when each player last told how far they are
static uint32_t s_hostMs = 0;   // when anything last came from the host

// Everybody tells it once a second. Who is silent for longer has lost the
// connection, or looks at another tab of their browser. After a while the party
// doesn't wait for them any more: they come in beside a teammate later.
#define JK_COOP_AWAY_MS (5000)
#define JK_COOP_GONE_MS (20000)
// Between two missions, where the 30 s of MULTI_TIMEOUT_MS don't pass. The host's
// game can be busy with loading for some of it.
#define JK_COOP_HOST_GONE_MS (60000)

// How long the choice of the story's side takes at most, once somebody has
// chosen and everybody has come to it.
#define JK_COOP_VOTE_MS (60000)

static int (*s_fnUiIntermissionReady)(int bIsHost, int bAfterVideo) = NULL;
static int (*s_fnUiStoryVote)(void) = NULL;

static void jkCoop_EnsureInit(void)
{
    if (!s_cfgInitialized)
    {
        jkCoop_InitDefaultConfig(&s_cfg);
        s_cfgInitialized = 1;
    }
}

// ---------------------------------------------------------------------------
// The player's own settings. jkPlayer_setDiff and jkGuiNetHost_bIsDedicated are
// what the game plays by and also what gets saved, in the profile and the host
// settings. A campaign plays on its host's difficulty, and its host always
// plays too, so the player's own are set aside until the session ends.

static int s_ownSettingsHeld = 0;
static int s_ownDifficulty = 1;
static int s_ownDedicated = 0;

void jkCoop_UseSessionDifficulty(void)
{
    if (!s_ownSettingsHeld)
    {
        s_ownDifficulty = jkPlayer_setDiff;
        s_ownDedicated = jkGuiNetHost_bIsDedicated;
        s_ownSettingsHeld = 1;
    }
    jkPlayer_setDiff = (int)s_cfg.difficulty;
    jkGuiNetHost_bIsDedicated = 0;
}

static void jkCoop_RestoreOwnSettings(void)
{
    if (!s_ownSettingsHeld)
        return;
    s_ownSettingsHeld = 0;
    jkPlayer_setDiff = s_ownDifficulty;
    jkGuiNetHost_bIsDedicated = s_ownDedicated;
}

// What the profile holds, for reading and writing it, during a campaign too.
int jkCoop_GetProfileDifficulty(void)
{
    return s_ownSettingsHeld ? s_ownDifficulty : jkPlayer_setDiff;
}

void jkCoop_SetProfileDifficulty(int diff)
{
    if (s_ownSettingsHeld)
        s_ownDifficulty = diff;
    else
        jkPlayer_setDiff = diff;
}

static uint16_t jkCoop_ReadLe16(const uint8_t* p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t jkCoop_ReadLe32(const uint8_t* p)
{
    return (uint32_t)p[0]
        | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16)
        | ((uint32_t)p[3] << 24);
}

static void jkCoop_WriteLe16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void jkCoop_WriteLe32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static int jkCoop_HexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

void jkCoop_InitDefaultConfig(jkCoopSessionConfig* pOut)
{
    if (!pOut)
        return;
    _memset(pOut, 0, sizeof(*pOut));
    pOut->protocolVersion = JK_COOP_PROTOCOL_VERSION;
    pOut->difficulty = (uint8_t)((jkPlayer_setDiff >= 0 && jkPlayer_setDiff <= 2) ? jkPlayer_setDiff : 1);
    pOut->metaFlags = Main_bMotsCompat ? JK_COOP_METAFLAG_MOTS : 0;
    pOut->rules = JK_COOP_RULES_DEFAULT;
    pOut->reserved = 0;
}

void jkCoop_Startup(void)
{
    jkCoop_EnsureInit();
    sithMulti_ClearCoopFlags(); // the engine can restart in the same page
    jkCoop_ResetSession();
}

void jkCoop_Shutdown(void)
{
    jkCoop_ResetSession();
}

void jkCoop_ResetLevelState(void)
{
    _memset(&s_checkpoint, 0, sizeof(s_checkpoint));
    s_checkpoint.sectorIdx = -1;
    s_respawnMate = -1;
    s_lastAutoCheckpointMs = 0;
    s_checkpointTrial.valid = 0;
    s_numOldCheckpoints = 0;
    s_numDeadlyRooms = 0;
    _memset(&s_comeback, 0, sizeof(s_comeback));
    _memset(s_oneManLift, 0, sizeof(s_oneManLift));
    _memset(&s_warp, 0, sizeof(s_warp));
    s_bSceneHeld = 0;
    s_sceneHoldMs = 0;
    s_wipeDetectedAtMs = 0;
    s_wipeReloadSent = 0;
    s_endLevelAccepted = 0;
    s_pendingEndLevelPath = 1;
    _memset(s_sharedBins, 0, sizeof(s_sharedBins));
    s_sceneFocusGuid = -1;
    s_levelStart++;
    jkCoopAlert_Reset();
    jkCoopFoes_Reset();
    jkCoopEntry_Reset();
    jkCoopLoadout_ResetLevel();
    jkCoopLook_ResetLevel();
}

int jkCoop_GetLevelStart(void)
{
    return s_levelStart;
}

// A desktop host can resume from disk. Capture the initial sector and
// surface state so that joiners get changes even when an older save did
// not carry a "changed" bit. Guest startup is handled by jkCoopStart.
typedef struct jkCoopKeptSurface { rdFace face; uint32_t flags, adjoinFlags; } jkCoopKeptSurface;
static jkCoopKeptSurface* s_keptSurfaces;
static SithSector* s_keptSectors;
static const SithWorld* s_keptWorld;

static void jkCoop_ForgetLevel(void)
{
    if (s_keptSurfaces) SITH_FREE(s_keptSurfaces);
    if (s_keptSectors) SITH_FREE(s_keptSectors);
    s_keptSurfaces = NULL;
    s_keptSectors = NULL;
    s_keptWorld = NULL;
}

void jkCoop_KeepLevel(void)
{
    SithWorld* world = sithWorld_g_pCurrentWorld;

    jkCoop_ForgetLevel();
    if (!sithNet_isServer || !sithMulti_IsCoop() || !world)
        return;

    s_keptSurfaces = (jkCoopKeptSurface*)SITH_ALLOC(sizeof(jkCoopKeptSurface) * (world->numSurfaces + 1));
    s_keptSectors = (SithSector*)SITH_ALLOC(sizeof(SithSector) * (world->numSectors + 1));
    if (!s_keptSurfaces || !s_keptSectors)
    {
        jkCoop_ForgetLevel();
        return;
    }
    s_keptWorld = world;

    for (int i = 0; i < (int)world->numSurfaces; ++i)
    {
        const SithSurface* surface = &world->surfaces[i];
        s_keptSurfaces[i].face = surface->surfaceInfo.face;
        s_keptSurfaces[i].flags = surface->flags;
        s_keptSurfaces[i].adjoinFlags = surface->pAdjoin ? surface->pAdjoin->flags : 0;
    }
    for (int i = 0; i < (int)world->numSectors; ++i)
        s_keptSectors[i] = world->aSectors[i];
}

static void jkCoop_MarkChanges(SithWorld* world)
{
    for (int i = 0; i < (int)world->numSurfaces; ++i)
    {
        SithSurface* surface = &world->surfaces[i];
        const jkCoopKeptSurface* kept = &s_keptSurfaces[i];
        if (surface->flags != kept->flags || (surface->pAdjoin && surface->pAdjoin->flags != kept->adjoinFlags) ||
            _memcmp(&surface->surfaceInfo.face, &kept->face, sizeof(kept->face)))
            surface->flags |= SITH_SURFACE_CHANGED;

        // Keep the startup marks too. A save may put the wall back to its
        // exact file state, but a guest will still run the startup script.
        s_keptSurfaces[i].flags |= surface->flags & SITH_SURFACE_CHANGED;
    }
    for (int i = 0; i < (int)world->numSectors; ++i)
    {
        SithSector* sector = &world->aSectors[i];
        const SithSector* was = &s_keptSectors[i];
        if (sector->flags != was->flags || sector->colormap != was->colormap || sector->ambientLight != was->ambientLight ||
            sector->extraLight != was->extraLight || _memcmp(&sector->thrust, &was->thrust, sizeof(was->thrust)) ||
            _memcmp(&sector->tint, &was->tint, sizeof(was->tint)))
            sector->flags |= SITH_SECTOR_SYNC;
        s_keptSectors[i].flags |= sector->flags & SITH_SECTOR_SYNC;
    }
}

void jkCoop_SettleRestoredLevel(void)
{
    if (sithNet_isServer && s_keptSurfaces && s_keptWorld == sithWorld_g_pCurrentWorld)
        jkCoop_MarkChanges(sithWorld_g_pCurrentWorld);
}

void jkCoop_ResetSession(void)
{
    jkCoop_ForgetLevel();
    jkCoop_EnsureInit();
    jkCoop_RestoreOwnSettings();
    jkCoop_ResetLevelState();
    jkCoopLoadout_ResetSession();
    _memset(&s_ready, 0, sizeof(s_ready));
    _memset(&s_vote, 0, sizeof(s_vote));
    s_lastPumpKeepaliveMs = 0;
}

void jkCoop_GetSessionConfig(jkCoopSessionConfig* pOut)
{
    jkCoop_EnsureInit();
    if (!pOut)
        return;
    *pOut = s_cfg;
    pOut->protocolVersion = JK_COOP_PROTOCOL_VERSION;
    if (Main_bMotsCompat)
        pOut->metaFlags |= JK_COOP_METAFLAG_MOTS;
    else
        pOut->metaFlags &= (uint16_t)~JK_COOP_METAFLAG_MOTS;
}

void jkCoop_SetSessionConfig(const jkCoopSessionConfig* pCfg)
{
    jkCoop_EnsureInit();
    if (!pCfg)
        return;
    s_cfg = *pCfg;
    if (s_cfg.protocolVersion == 0)
        s_cfg.protocolVersion = JK_COOP_PROTOCOL_VERSION;
    if (s_cfg.difficulty > 2)
        s_cfg.difficulty = 1;
}

void jkCoop_ApplySessionConfig(const jkCoopSessionConfig* pCfg)
{
    if (!pCfg)
        return;
    jkCoop_SetSessionConfig(pCfg);
    jkCoop_UseSessionDifficulty();
}

// The host's word for who joins: both sides of Jedi Knight's story end with the
// same levels, and the level's name is all the lobby has.
void jkCoop_SetDarkSide(int bDark)
{
    jkCoop_EnsureInit();
    if (bDark)
        s_cfg.metaFlags |= JK_COOP_METAFLAG_DARK;
    else
        s_cfg.metaFlags &= (uint16_t)~JK_COOP_METAFLAG_DARK;
}

int jkCoop_IsDarkSide(void)
{
    jkCoop_EnsureInit();
    return (s_cfg.metaFlags & JK_COOP_METAFLAG_DARK) != 0;
}

uint32_t jkCoop_GetRules(void)
{
    jkCoop_EnsureInit();
    return s_cfg.rules;
}

void jkCoop_SetRules(uint32_t rules)
{
    jkCoop_EnsureInit();
    s_cfg.rules = rules;
}

int jkCoop_HasRule(uint32_t ruleFlag)
{
    jkCoop_EnsureInit();
    return (s_cfg.rules & ruleFlag) != 0;
}

// Desktop hosts can enforce story characters before forwarding looks.
// A v2 web host does not set bit 8 and still allows player choices.
int jkCoop_IsCustomSkinsAllowed(void)
{
    return !jkCoop_IsActive() || !sithNet_isServer || jkCoop_HasRule(JK_COOP_RULE_ALLOW_CUSTOM_SKINS);
}

int jkCoop_AreNamesOn(void)
{
    return !jkCoop_HasRule(JK_COOP_RULE_NO_NAMES);
}

void jkCoop_SetNamesOn(int bOn)
{
    uint32_t rules = jkCoop_GetRules() & ~(uint32_t)JK_COOP_RULE_NO_NAMES;
    jkCoop_SetRules(bOn ? rules : rules | JK_COOP_RULE_NO_NAMES);
    if (sithNet_isServer)
        jkCoop_SendSessionConfig(-1);
}

int jkCoop_GetDifficulty(void)
{
    jkCoop_EnsureInit();
    return (int)s_cfg.difficulty;
}

void jkCoop_SetDifficulty(int diff)
{
    jkCoop_EnsureInit();
    if (diff < 0) diff = 0;
    if (diff > 2) diff = 2;
    s_cfg.difficulty = (uint8_t)diff;
    jkCoop_UseSessionDifficulty();
}

// ---------------------------------------------------------------------------
// "JKCP" wire metadata encode/decode

size_t jkCoop_EncodeMeta(const jkCoopSessionConfig* pCfg, uint8_t* pOut, size_t outCap)
{
    jkCoopSessionConfig cfg;
    if (!pOut || outCap < JK_COOP_META_WIRE_SIZE)
        return 0;

    if (pCfg)
        cfg = *pCfg;
    else
        jkCoop_GetSessionConfig(&cfg);

    if (cfg.protocolVersion == 0)
        cfg.protocolVersion = JK_COOP_PROTOCOL_VERSION;
    if (cfg.difficulty > 2)
        cfg.difficulty = 1;

    pOut[0] = (uint8_t)JK_COOP_MAGIC_0;
    pOut[1] = (uint8_t)JK_COOP_MAGIC_1;
    pOut[2] = (uint8_t)JK_COOP_MAGIC_2;
    pOut[3] = (uint8_t)JK_COOP_MAGIC_3;
    pOut[4] = cfg.protocolVersion;
    pOut[5] = cfg.difficulty;
    jkCoop_WriteLe16(pOut + 6, cfg.metaFlags);
    jkCoop_WriteLe32(pOut + 8, cfg.rules);
    jkCoop_WriteLe32(pOut + 12, cfg.reserved);
    return JK_COOP_META_WIRE_SIZE;
}

int jkCoop_DecodeMeta(const uint8_t* pBuf, size_t len, jkCoopSessionConfig* pOut)
{
    if (!pBuf || !pOut || len < JK_COOP_META_WIRE_SIZE)
        return 0;

    if (pBuf[0] != (uint8_t)JK_COOP_MAGIC_0 ||
        pBuf[1] != (uint8_t)JK_COOP_MAGIC_1 ||
        pBuf[2] != (uint8_t)JK_COOP_MAGIC_2 ||
        pBuf[3] != (uint8_t)JK_COOP_MAGIC_3)
        return 0;

    uint8_t proto = pBuf[4];
    uint8_t diff = pBuf[5];
    if (proto == 0 || proto > JK_COOP_PROTOCOL_VERSION)
        return 0;
    if (diff > 2)
        return 0;

    pOut->protocolVersion = proto;
    pOut->difficulty = diff;
    pOut->metaFlags = jkCoop_ReadLe16(pBuf + 6);
    pOut->rules = jkCoop_ReadLe32(pBuf + 8);
    pOut->reserved = jkCoop_ReadLe32(pBuf + 12);
    return 1;
}

int jkCoop_FindAndDecodeMeta(const uint8_t* pBuf, size_t len, jkCoopSessionConfig* pOut)
{
    if (!pBuf || !pOut || len < JK_COOP_META_WIRE_SIZE)
        return 0;

    for (size_t i = 0; i + JK_COOP_META_WIRE_SIZE <= len; ++i)
    {
        if (pBuf[i] == (uint8_t)JK_COOP_MAGIC_0 &&
            pBuf[i + 1] == (uint8_t)JK_COOP_MAGIC_1 &&
            pBuf[i + 2] == (uint8_t)JK_COOP_MAGIC_2 &&
            pBuf[i + 3] == (uint8_t)JK_COOP_MAGIC_3)
        {
            if (jkCoop_DecodeMeta(pBuf + i, len - i, pOut))
                return 1;
        }
    }
    return 0;
}

size_t jkCoop_EncodeMetaHex(const jkCoopSessionConfig* pCfg, char* pOutHex, size_t outCap)
{
    static const char kHex[] = "0123456789abcdef";
    uint8_t raw[JK_COOP_META_WIRE_SIZE];
    if (!pOutHex || outCap < JK_COOP_META_HEX_SIZE + 1)
        return 0;

    if (jkCoop_EncodeMeta(pCfg, raw, sizeof(raw)) != JK_COOP_META_WIRE_SIZE)
        return 0;

    for (size_t i = 0; i < JK_COOP_META_WIRE_SIZE; ++i)
    {
        pOutHex[i * 2] = kHex[(raw[i] >> 4) & 0xFu];
        pOutHex[i * 2 + 1] = kHex[raw[i] & 0xFu];
    }
    pOutHex[JK_COOP_META_HEX_SIZE] = '\0';
    return JK_COOP_META_HEX_SIZE;
}

int jkCoop_DecodeMetaFromTailHex(const char* pTailHex, jkCoopSessionConfig* pOut)
{
    if (!pTailHex || !pOut)
        return 0;

    size_t hexLen = strlen(pTailHex);
    if (hexLen < JK_COOP_META_HEX_SIZE || (hexLen & 1u) != 0)
        return 0;

    for (size_t pos = 0; pos + JK_COOP_META_HEX_SIZE <= hexLen; pos += 2)
    {
        int b0h = jkCoop_HexVal(pTailHex[pos]);
        int b0l = jkCoop_HexVal(pTailHex[pos + 1]);
        if (b0h < 0 || b0l < 0)
            return 0;
        if (((b0h << 4) | b0l) != (int)JK_COOP_MAGIC_0)
            continue;

        uint8_t raw[JK_COOP_META_WIRE_SIZE];
        int ok = 1;
        for (size_t i = 0; i < JK_COOP_META_WIRE_SIZE; ++i)
        {
            int hi = jkCoop_HexVal(pTailHex[pos + i * 2]);
            int lo = jkCoop_HexVal(pTailHex[pos + i * 2 + 1]);
            if (hi < 0 || lo < 0)
            {
                ok = 0;
                break;
            }
            raw[i] = (uint8_t)((hi << 4) | lo);
        }
        if (ok && jkCoop_DecodeMeta(raw, sizeof(raw), pOut))
            return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Co-op mode, rule & skin queries

int jkCoop_IsActive(void)
{
    return sithMulti_IsCoop();
}

int jkCoop_IsWatching(void)
{
    return 0;
}

SithThing* jkCoop_GetSceneFocus(void)
{
    if (s_sceneFocusGuid < 0 || !jkCoop_IsWatching())
        return NULL;
    if (stdPlatform_GetTimeMsec() - s_sceneFocusMs >= JK_COOP_SCENE_MAX_MS)
    {
        s_sceneFocusGuid = -1;
        return NULL;
    }
    SithThing* pThing = sithThing_GetGuidThing(s_sceneFocusGuid);
    return pThing && pThing->sector ? pThing : NULL;
}

void jkCoop_SetSceneFocus(const SithThing* pThing)
{
    s_sceneFocusGuid = pThing ? (int)pThing->guid : -1;
    s_sceneFocusMs = stdPlatform_GetTimeMsec();
}

int jkCoop_IsFriendlyFireAllowed(void)
{
    if (!jkCoop_IsActive())
        return 1;
    return jkCoop_HasRule(JK_COOP_RULE_FRIENDLY_FIRE);
}

// Whether two things of a campaign can bump into each other. Up to 16 players
// go through corridors, lifts and doors made for one, so teammates walk
// through each other, and with friendly fire off, when they couldn't hurt
// anyway, their shots and blades go through each other too, and what they blow
// up doesn't throw a teammate off a ledge.
int jkCoop_AllowsContact(SithThing* pThing, SithThing* pOther, int searchFlags)
{
    if (!pThing || !pOther || !jkCoop_IsActive())
        return 1;

    int bPlayer = pThing->type == SITH_THING_PLAYER;
    int bOtherPlayer = pOther->type == SITH_THING_PLAYER;
    if (bPlayer && bOtherPlayer) // a blade's search has no flags, a step and the use key do
        return !searchFlags && jkCoop_IsFriendlyFireAllowed();
    if (!bPlayer && !bOtherPlayer)
        return 1;

    SithThing* pShot = bPlayer ? pOther : pThing;
    SithThing* pPlayer = bPlayer ? pThing : pOther;
    if ((pShot->type != SITH_THING_WEAPON && pShot->type != SITH_THING_EXPLOSION) || jkCoop_IsFriendlyFireAllowed())
        return 1;
    SithThing* pShooter = pShot->pParent ? sithThing_GetThingParent(pShot) : NULL;
    return !pShooter || pShooter == pPlayer || pShooter->type != SITH_THING_PLAYER;
}

// So teammates can stand in the same place, and a camera can end up inside
// another player's body. From in there it would only be pieces of them, all over
// the view: they aren't drawn then.
#define JK_COOP_INSIDE_DIST ((flex_t)0.08)

int jkCoop_IsCameraInside(const SithThing* pThing)
{
    if (pThing->type != SITH_THING_PLAYER || !jkCoop_IsActive() || !sithCamera_g_pCurCamera
        || pThing == sithCamera_g_pCurCamera->pPrimaryFocusThing)
        return 0;
    const rdVector3* pAt = &pThing->transformedPos; // seen from the camera
    return pAt->x * pAt->x + pAt->y * pAt->y + pAt->z * pAt->z < JK_COOP_INSIDE_DIST * JK_COOP_INSIDE_DIST;
}

// An enemy at the water's edge can cross its surface in every step of the
// physics, hundreds of times a second. Each splash goes to every player, and
// that many leave no room in their games for shots and explosions. A splash is
// there for half a second: the next one of the same thing can wait for half of
// that.
#define JK_COOP_SPLASH_MS 250
#define JK_COOP_NUM_SPLASHES 16

int jkCoop_MaySplash(const SithThing* pThing)
{
    static struct { uint32_t signature, ms; } aLast[JK_COOP_NUM_SPLASHES];
    static int next = 0;

    if (!jkCoop_IsActive())
        return 1;
    uint32_t now = sithTime_g_msecGameTime;
    int i = 0;
    while (i < JK_COOP_NUM_SPLASHES && aLast[i].signature != pThing->signature)
        ++i;
    if (i == JK_COOP_NUM_SPLASHES)
    {
        i = next;
        next = (next + 1) % JK_COOP_NUM_SPLASHES;
        aLast[i].signature = pThing->signature;
    }
    else if (now - aLast[i].ms < JK_COOP_SPLASH_MS)
        return 0;
    aLast[i].ms = now;
    return 1;
}

// Kyle comes to Mission 16 without his saber and finds Yun's beside him. In a
// party everyone needs one against Sariss, so it's back for the next at once.
#define JK_COOP_SABER_BACK_MS 1000

// Ammunition, shields and health are there for one player and a party shares
// them: what is taken comes back sooner the more people are in the game, as
// much as its enemies are tougher, down to a quarter of the level's own time.
// Any less, and what Force Pull brings would be gone again while it still
// flies: its script takes the thing away 4.1 seconds after the pull.
#define JK_COOP_ITEMS_FASTER_MAX ((flex_t)4.0)

// What makes somebody stronger for half a minute keeps the game's own time, or
// one player would have it all the time. A level can have its own kind of one:
// the last fight's Light Surge, "rlsurge", is made from "lightside".
static int jkCoop_IsPowerUp(const SithThing* pItem)
{
    static const char* const apNames[] = {"supershield", "powerboost", "lightside", "darkside", "goggles"};
    for (int i = 0; i < (int)(sizeof(apNames) / sizeof(apNames[0])); ++i)
    {
        const SithThing* pKind = sithTemplate_GetTemplate(apNames[i]);
        for (const SithThing* p = pItem->pTemplate; pKind && p; p = p->pTemplate)
        {
            if (p == pKind)
                return 1;
        }
    }
    return 0;
}

int jkCoop_GetItemBackMs(const SithThing* pItem, int ms)
{
    if (!jkCoop_IsActive() || !pItem->pTemplate)
        return ms;
    if (pItem->pTemplate == sithTemplate_GetTemplate("lightsaber"))
        return JK_COOP_SABER_BACK_MS;

    int numPlayers = jkCoop_GetActivePlayerCount();
    if (numPlayers <= 1 || jkCoop_IsPowerUp(pItem))
        return ms;
    flex_t faster = jkCoop_ComputeToughness(numPlayers, 0);
    if (faster > JK_COOP_ITEMS_FASTER_MAX)
        faster = JK_COOP_ITEMS_FASTER_MAX;
    // Mysteries of the Sith has a rule of its own for many players, with some
    // luck in it: never later than that.
    int partyMs = (int)(pItem->itemParams.secRespawnInterval * (flex_t)1000.0 / faster);
    return partyMs < ms ? partyMs : ms;
}

// Force Pull's script and other games set the time themselves; the host's is
// the one that counts.
void jkCoop_HurryItem(SithThing* pItem)
{
    if (jkCoop_IsActive() && sithNet_isServer && pItem->type == SITH_THING_ITEM && (pItem->flags & SITH_TF_DISABLED)
        && pItem->msecLifeLeft > 0 && sithItem_ComesBack(pItem))
        pItem->msecLifeLeft = jkCoop_GetItemBackMs(pItem, pItem->msecLifeLeft);
}

int jkCoop_IsClassicWipeEnabled(void)
{
    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_CLASSIC_WIPE);
}

int jkCoop_IsEnemyScalingEnabled(void)
{
    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_ENEMY_SCALING);
}

int jkCoop_IsCutsceneSyncEnabled(void)
{
    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_SYNC_CUTSCENES);
}

int jkCoop_IsHostCheatsAllowed(void)
{
    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_HOST_CHEATS);
}

int jkCoop_IsForceAlignmentLocked(void)
{
    // Locked-in design decision: NO Force-power alignment lock in Co-op.
    // Every player spends earned Force stars freely across Light/Dark/Neutral.
    if (jkCoop_IsActive())
        return 0;
    return 1;
}

int jkCoop_GetActivePlayerCount(void)
{
    int count = 0;
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        if (i == 0 && jkGuiNetHost_bIsDedicated)
            continue;
        if ((jkPlayer_playerInfos[i].flags & 1) != 0)
            ++count;
    }
    return count > 0 ? count : 1;
}

// ---------------------------------------------------------------------------
// Tougher enemies with more players, Co-op enemy-kill scoreboard & living-party helpers

#define JK_COOP_STATUE_HEALTH ((flex_t)300.0)

int jkCoop_IsBossActor(const SithThing* pThing)
{
    if (!pThing || (pThing->type != SITH_THING_ACTOR && pThing->type != SITH_THING_CORPSE))
        return 0;
    // The Sith statues of the last two missions of Mysteries of the Sith have
    // a lightsaber and the flag too, some thirty of them with 300 health each. A
    // real boss has more. Whoever is a corpse by now had what its template says.
    if (Main_bMotsCompat && pThing->pTemplate && pThing->pTemplate->actorParams.maxHealth <= JK_COOP_STATUE_HEALTH)
        return 0;
    if (pThing->playerInfo != NULL)
        return 1;
    if ((pThing->actorParams.flags & SITH_AF_BOSS) != 0)
        return 1;
    if (pThing->pTemplate && (pThing->pTemplate->actorParams.flags & SITH_AF_BOSS) != 0)
        return 1;
    return 0;
}

// How much tougher an enemy is with this many players in the game, so that a
// fight takes the party about as long as it takes one player alone. Not
// everybody gets to shoot at the same trooper; nearly everybody turns up for a
// boss, but not everybody gets near it: from 13 players on it stays at ten times.
#define JK_COOP_TOUGHNESS_MAX (10.0)

flex_t jkCoop_ComputeToughness(int numPlayers, int bIsBoss)
{
    if (numPlayers <= 1)
        return (flex_t)1.0;
    double toughness = 1.0 + (bIsBoss ? 0.75 : 0.5) * (double)(numPlayers - 1);
    return (flex_t)(toughness < JK_COOP_TOUGHNESS_MAX ? toughness : JK_COOP_TOUGHNESS_MAX);
}

int jkCoop_ComputeActorKillScoreDelta(const SithThing* pVictim)
{
    if (!pVictim || (pVictim->type != SITH_THING_ACTOR && pVictim->type != SITH_THING_CORPSE))
        return 0;

    const SithAIClass* pClass = pVictim->pClass;
    if (!pClass && pVictim->actor)
        pClass = pVictim->actor->pClass;
    if (!pClass && pVictim->pTemplate)
        pClass = pVictim->pTemplate->pClass;

    if (pClass)
    {
        if (pClass->alignment > (flex_t)0.0)
            return -1; // Friendly NPC / civilian penalty
        if (pClass->alignment < (flex_t)0.0)
            return 1;  // Hostile enemy kill
    }

    if (jkCoop_IsBossActor(pVictim))
        return 1;

    if ((pVictim->actorParams.flags & SITH_AF_NOTARGET) != 0)
        return -1;

    return 0;
}

// What to divide a hit by. An enemy's health stays what the level gives it,
// because scripts go by it (a boss leaves to heal at a quarter of it, a trooper
// loses an arm to the last blow), and because traps, falls and other enemies
// should do as much to it as ever: only a player's hits count for less.
flex_t jkCoop_GetToughnessAgainst(SithThing* pVictim, SithThing* pSource)
{
    if (!jkCoop_IsEnemyScalingEnabled() || !pVictim || !pSource || pVictim->type != SITH_THING_ACTOR)
        return (flex_t)1.0;
    SithThing* pAttacker = sithThing_GetThingParent(pSource);
    if (!pAttacker || pAttacker->type != SITH_THING_PLAYER)
        return (flex_t)1.0;
    int bIsBoss = jkCoop_IsBossActor(pVictim);
    if (!bIsBoss && jkCoop_ComputeActorKillScoreDelta(pVictim) <= 0) // friends and bystanders
        return (flex_t)1.0;
    return jkCoop_ComputeToughness(jkCoop_GetActivePlayerCount(), bIsBoss);
}

static SithThing* jkCoop_ResolvePlayerKiller(SithThing* pKiller)
{
    int depth = 0;
    while (pKiller && depth < 4)
    {
        if (pKiller->type == SITH_THING_PLAYER)
            return pKiller;
        if (!pKiller->pParent || pKiller->pParent == pKiller)
            break;
        if (pKiller->pParent->signature != pKiller->parentSignature)
            break;
        pKiller = pKiller->pParent;
        ++depth;
    }
    return NULL;
}

void jkCoop_OnActorKilled(SithThing* pVictim, SithThing* pKiller)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !pVictim)
        return;

    SithThing* pKillerPlayer = jkCoop_ResolvePlayerKiller(pKiller);
    if (pKillerPlayer && pKillerPlayer->actorParams.pPlayer)
    {
        int delta = jkCoop_ComputeActorKillScoreDelta(pVictim);
        if (delta != 0)
        {
            SithPlayer* pInfo = pKillerPlayer->actorParams.pPlayer;
            if (delta > 0)
                pInfo->numKills += delta;
            pInfo->score += delta;
            sithNet_bSyncScores = 1;
        }
    }

    if (jkCoop_IsBossActor(pVictim))
    {
        SithThing* pAlive = jkCoop_GetAnyLivingPlayerThing();
        if (pAlive)
            jkCoop_RecordCheckpointFromThing(pAlive);
    }
}

static int jkCoop_IsThingAlivePlayer(const SithThing* pThing)
{
    if (!pThing || pThing->type != SITH_THING_PLAYER)
        return 0;
    if ((pThing->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) != 0)
        return 0;
    if ((pThing->actorParams.flags & SITH_AF_FALLKILLED) != 0)
        return 0;
    if ((pThing->flags & SITH_TF_INVULN) == 0 && pThing->actorParams.health <= (flex_t)0.0)
        return 0;
    return 1;
}

int jkCoop_IsPlayerAlive(int playerNum)
{
    if (playerNum < 0 || playerNum >= 32 || playerNum >= (int)jkPlayer_maxPlayers)
        return 0;
    if (playerNum == 0 && jkGuiNetHost_bIsDedicated)
        return 0;
    return (jkPlayer_playerInfos[playerNum].flags & 1) != 0
        && jkCoop_IsThingAlivePlayer(jkPlayer_playerInfos[playerNum].pLocalPlayer);
}

int jkCoop_HasAnyLivingPlayer(void)
{
    return jkCoop_GetAnyLivingPlayerThing() != NULL;
}

SithThing* jkCoop_GetAnyLivingPlayerThing(void)
{
    if (sithPlayer_g_pLocalPlayerThing && jkCoop_IsThingAlivePlayer(sithPlayer_g_pLocalPlayerThing))
        return sithPlayer_g_pLocalPlayerThing;

    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        if (i == 0 && jkGuiNetHost_bIsDedicated)
            continue;
        if ((jkPlayer_playerInfos[i].flags & 1) == 0)
            continue;
        SithThing* pThing = jkPlayer_playerInfos[i].pLocalPlayer;
        if (jkCoop_IsThingAlivePlayer(pThing))
            return pThing;
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// Shared quest inventory & objectives

int jkCoop_IsSharedQuestBin(int binIdx)
{
    if (binIdx >= SITHBIN_KEYIMPERIAL && binIdx <= SITHBIN_PRYBAR) // 43..56
        return 1;
    if (binIdx == SITHBIN_SECRETS || binIdx == SITHBIN_MAXSECRETS) // 70..71
        return 1;
    if (binIdx == SITHBIN_STRINGOFFS) // 99
        return 1;
    if (binIdx >= SITHBIN_GOAL00 && binIdx <= 149)
    {
        // In MotS, bins 120..140 are weapons (SITHBIN_MOTS_NONE..CARBO_GUN).
        if (Main_bMotsCompat && binIdx >= SITHBIN_MOTS_NONE && binIdx <= SITHBIN_MOTS_CARBO_GUN)
            return 0;
        return 1;
    }
    return 0;
}

// Whether what a script does to the keys and tools is the whole party's. A
// script that shuts down is about one game only: a key's script takes the key
// from its player as the level closes, and when one player left through the Esc
// menu that took the keys from everybody still playing.
int jkCoop_SharesInvFrom(const sithCog* pCog)
{
    return sithMulti_IsCoop() && !(pCog && pCog->trigId == SITH_MESSAGE_SHUTDOWN);
}

// A teammate has picked up a key or a tool, and now this player has it too: the
// same words that the one who took it reads. They went on looking for it. Not
// for who comes in and is told of everything at once.
static void jkCoop_ShowPartysFind(int binIdx, flex_t amt)
{
    if (!jkCoop_IsActive() || !sithPlayer_g_pLocalPlayer || (g_submodeFlags & 8) || jkCoop_IsWatching()
        || binIdx < SITHBIN_KEYIMPERIAL || binIdx > SITHBIN_PRYBAR
        || amt <= (flex_t)0.0 || sithPlayer_g_pLocalPlayer->aItems[binIdx].amount > (flex_t)0.0)
        return;
    char16_t* pText = jkCog_FindText(binIdx);
    if (pText)
        jkDev_PrintUniString(pText);
}

static void jkCoop_ApplySharedBinLocally(int binIdx, flex_t amt, int flags, int bAvailable)
{
    if (!jkCoop_IsSharedQuestBin(binIdx))
        return;

    int doAmt = (flags == 0) || ((flags & JK_COOP_INV_FLAG_SET_AMT) != 0);
    int doAvail = ((flags & JK_COOP_INV_FLAG_SET_AVAIL) != 0) || (flags == 0 && bAvailable >= 0);

    // The first COG update can be amount-only or availability-only. Join
    // packets send both fields, so seed the other one from play.
    jkCoopSharedBinEntry* entry = &s_sharedBins[binIdx];
    if (!entry->valid && sithPlayer_g_pLocalPlayer)
    {
        const SithInventoryItem* item = &sithPlayer_g_pLocalPlayer->aItems[binIdx];
        entry->amount = (flex32_t)item->amount;
        entry->available = (item->state & SITHINVENTORY_ITEM_AVAILABLE) != 0;
    }
    entry->valid = 1;
    if (doAmt)
    {
        entry->amount = (flex32_t)amt;
        jkCoop_ShowPartysFind(binIdx, amt);
    }
    if (doAvail && bAvailable >= 0)
        entry->available = bAvailable ? 1 : 0;

    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        SithPlayer* pPlr = &jkPlayer_playerInfos[i];
        if (!pPlr->pLocalPlayer)
            continue;
        if (doAmt)
            pPlr->aItems[binIdx].amount = amt;
        if (doAvail && bAvailable >= 0)
        {
            if (bAvailable)
                pPlr->aItems[binIdx].state |= SITHINVENTORY_ITEM_AVAILABLE;
            else
                pPlr->aItems[binIdx].state &= ~SITHINVENTORY_ITEM_AVAILABLE;
        }
    }
}

void jkCoop_SyncSharedInv(int binIdx, flex_t amt, int flags, int bAvailable, int idTo)
{
    if (!jkCoop_IsSharedQuestBin(binIdx))
        return;

    jkCoop_ApplySharedBinLocally(binIdx, amt, flags, bAvailable);

    if (!jkCoop_IsActive() || !(sithMessage_g_outputstream & 5))
        return;

    // Auto-record checkpoint when the party obtains a quest key/wrench/item.
    if (sithNet_isServer && idTo == -1 && binIdx >= SITHBIN_KEYIMPERIAL && binIdx <= SITHBIN_PRYBAR && amt > (flex_t)0.0)
    {
        SithThing* pAlive = jkCoop_GetAnyLivingPlayerThing();
        if (pAlive)
            jkCoop_RecordCheckpointFromThing(pAlive);
    }

    NETMSG_START;
    NETMSG_PUSHS16((int16_t)binIdx);
    NETMSG_PUSHU8((uint8_t)(flags & 0xFF));
    NETMSG_PUSHS16((int16_t)bAvailable);
    NETMSG_PUSHF32((flex32_t)amt);
    NETMSG_END(DSS_COOP_SHARED_INV);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 5, 1);
}

void jkCoop_SyncGoalFlags(int goalIdx, int flags, int bClear, int idTo)
{
    if (goalIdx < 0 || goalIdx >= SITHBIN_NUMBINS - SITHBIN_GOAL00)
        return;
    int binIdx = SITHBIN_GOAL00 + goalIdx;
    if (!jkCoop_IsSharedQuestBin(binIdx))
        return;

    int curVal = 0;
    if (sithPlayer_g_pLocalPlayer)
        curVal = (int)sithPlayer_g_pLocalPlayer->aItems[binIdx].amount;
    else if (s_sharedBins[binIdx].valid)
        curVal = (int)s_sharedBins[binIdx].amount;

    int newVal = bClear ? (curVal & ~flags) : (curVal | flags);
    jkCoop_ApplySharedBinLocally(binIdx, (flex_t)newVal, JK_COOP_INV_FLAG_SET_AMT, -1);

    if (sithNet_isServer && idTo == -1 && !bClear && (flags & GOAL_COMPLETE) != 0)
    {
        SithThing* pAlive = jkCoop_GetAnyLivingPlayerThing();
        if (pAlive)
            jkCoop_RecordCheckpointFromThing(pAlive);
    }

    if (!jkCoop_IsActive() || !(sithMessage_g_outputstream & 5))
        return;

    NETMSG_START;
    NETMSG_PUSHS16((int16_t)goalIdx);
    NETMSG_PUSHU32((uint32_t)flags);
    NETMSG_PUSHU8((uint8_t)(bClear ? 1 : 0));
    NETMSG_PUSHS32(newVal);
    NETMSG_END(DSS_COOP_GOAL);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 5, 1);
}

void jkCoop_SyncGoalBase(int goalBase, int idTo)
{
    jkCoop_SyncSharedInv(SITHBIN_STRINGOFFS, (flex_t)goalBase, JK_COOP_INV_FLAG_SET_AMT, -1, idTo);
}

void jkCoop_SendSessionConfig(int idTo)
{
    if (!jkCoop_IsActive() || !(sithMessage_g_outputstream & 5))
        return;

    jkCoopSessionConfig cfg;
    jkCoop_GetSessionConfig(&cfg);
    uint8_t meta[JK_COOP_META_WIRE_SIZE];
    jkCoop_EncodeMeta(&cfg, meta, sizeof(meta));

    NETMSG_START;
    for (size_t i = 0; i < JK_COOP_META_WIRE_SIZE; ++i)
        NETMSG_PUSHU8(meta[i]);
    NETMSG_END(DSS_COOP_CONFIG);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 5, 1);
}

void jkCoop_SyncAllSharedStateTo(int idTo)
{
    if (!jkCoop_IsActive())
        return;

    jkCoop_SendSessionConfig(idTo);

    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (!jkCoop_IsSharedQuestBin(i))
            continue;
        flex_t amt = (flex_t)0.0;
        int avail = -1;
        if (s_sharedBins[i].valid)
        {
            amt = s_sharedBins[i].amount;
            avail = s_sharedBins[i].available ? 1 : 0;
        }
        else if (sithPlayer_g_pLocalPlayer)
        {
            amt = sithPlayer_g_pLocalPlayer->aItems[i].amount;
            avail = (sithPlayer_g_pLocalPlayer->aItems[i].state & SITHINVENTORY_ITEM_AVAILABLE) ? 1 : 0;
        }
        if (amt != (flex_t)0.0 || avail == 1 || s_sharedBins[i].valid)
        {
            NETMSG_START;
            NETMSG_PUSHS16((int16_t)i);
            NETMSG_PUSHU8((uint8_t)(JK_COOP_INV_FLAG_SET_AMT | (avail >= 0 ? JK_COOP_INV_FLAG_SET_AVAIL : 0)));
            NETMSG_PUSHS16((int16_t)avail);
            NETMSG_PUSHF32((flex32_t)amt);
            NETMSG_END(DSS_COOP_SHARED_INV);
            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 5, 1);
        }
    }

    if (s_checkpoint.valid)
    {
        NETMSG_START;
        NETMSG_PUSHU8(JK_COOP_CHECKPOINT_SYNC);
        NETMSG_PUSHS32(s_checkpoint.sectorIdx);
        NETMSG_PUSHVEC3(s_checkpoint.pos);
        NETMSG_PUSHVEC3(s_checkpoint.pyr);
        NETMSG_PUSHU32(s_checkpoint.seq);
        NETMSG_END(DSS_COOP_CHECKPOINT);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 5, 1);
    }

    jkCoopEntry_SendFights(idTo);
    jkCoopLoadout_SendWeapons(idTo);
}

// Who joins hears what the party holds before their own player is set up for
// the level.
void jkCoop_GiveSharedBins(SithThing* pPlayerThing)
{
    if (!jkCoop_IsActive() || sithNet_isServer || !pPlayerThing || !pPlayerThing->actorParams.pPlayer)
        return;

    SithInventoryItem* pItems = pPlayerThing->actorParams.pPlayer->aItems;
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (!s_sharedBins[i].valid)
            continue;
        pItems[i].amount = (flex_t)s_sharedBins[i].amount;
        if (s_sharedBins[i].available)
            pItems[i].state |= SITHINVENTORY_ITEM_AVAILABLE;
        else
            pItems[i].state &= ~SITHINVENTORY_ITEM_AVAILABLE;
    }
}

// ---------------------------------------------------------------------------
// Cutscene, camera, party teleport & level-verb fan-out

void jkCoop_BroadcastCameraFocus(int cameraIdx, SithThing* pFocusThing)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !jkCoop_IsCutsceneSyncEnabled())
        return;

    int32_t focusGuid = pFocusThing ? (int32_t)pFocusThing->guid : -1;
    int bIsHostPlayer = (pFocusThing != NULL && pFocusThing == sithPlayer_g_pLocalPlayerThing) ? 1 : 0;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_CUT_CAMERA_FOCUS);
    NETMSG_PUSHS32(cameraIdx);
    NETMSG_PUSHS32(focusGuid);
    NETMSG_PUSHU8((uint8_t)bIsHostPlayer);
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_BroadcastCurrentCamera(int cameraIdx)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !jkCoop_IsCutsceneSyncEnabled())
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_CUT_CURRENT_CAMERA);
    NETMSG_PUSHS32(cameraIdx);
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

static void jkCoop_ApplyActorLockFlagsLocally(uint32_t lockFlags, int bClear)
{
    uint32_t masked = lockFlags & JK_COOP_ACTOR_LOCK_MASK;
    if (!masked)
        return;

    if (masked & SITH_AF_CONTROLSDISABLED)
    {
        // An even timestamp rounded up to a nonzero sentinel would already
        // appear expired in unsigned arithmetic during that same tick.
        s_bSceneHeld = !bClear;
        s_sceneHoldMs = stdPlatform_GetTimeMsec();
    }

    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        SithThing* pPlr = jkPlayer_playerInfos[i].pLocalPlayer;
        if (!pPlr)
            continue;
        if (bClear)
            pPlr->actorParams.flags &= ~masked;
        else
            pPlr->actorParams.flags |= masked;
    }
    if (sithPlayer_g_pLocalPlayerThing)
    {
        if (bClear)
            sithPlayer_g_pLocalPlayerThing->actorParams.flags &= ~masked;
        else
            sithPlayer_g_pLocalPlayerThing->actorParams.flags |= masked;
    }
}

// A scene holds the whole party, wherever they are. For the one player it was made
// for, it switches off the enemies nearby, but others may be in a fight elsewhere
// and can't do anything about it: nobody hurts them until it's over. What a script
// does to them still happens.
int jkCoop_IsHeldByScene(const SithThing* pThing, const SithThing* pBy)
{
    return s_bSceneHeld && pThing && pThing == sithPlayer_g_pLocalPlayerThing && pBy && pBy != pThing
        && (pThing->actorParams.flags & SITH_AF_CONTROLSDISABLED) && jkCoop_IsActive()
        && stdPlatform_GetTimeMsec() - s_sceneHoldMs < JK_COOP_SCENE_MAX_MS;
}

// Who comes back isn't held any more by what held them as they died: the rancor
// that ate them took their controls and their gauges. A scene that holds the whole
// party goes on holding them too.
void jkCoop_FreeWhoIsBack(SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || !pPlayer)
        return;

    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < 32; ++i)
    {
        const SithThing* pMate = jkPlayer_playerInfos[i].pLocalPlayer;
        if ((jkPlayer_playerInfos[i].flags & 1) && pMate && pMate != pPlayer
            && (pMate->actorParams.flags & SITH_AF_CONTROLSDISABLED))
            return;
    }
    pPlayer->actorParams.flags &= ~JK_COOP_ACTOR_LOCK_MASK;
}

void jkCoop_BroadcastActorLockFlags(uint32_t lockFlags, int bClear)
{
    uint32_t masked = lockFlags & JK_COOP_ACTOR_LOCK_MASK;
    if (!jkCoop_IsActive() || !sithNet_isServer || !masked)
        return;

    jkCoop_ApplyActorLockFlagsLocally(masked, bClear);

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_CUT_ACTOR_LOCK);
    NETMSG_PUSHU32(masked);
    NETMSG_PUSHU8((uint8_t)(bClear ? 1 : 0));
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_BroadcastPartyTeleport(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !pSector || !pPos)
        return;

    rdVector3 pyr;
    if (pPyr)
        pyr = *pPyr;
    else
        rdVector_Zero3(&pyr);

    jkCoop_RecordCheckpoint(pSector, pPos, &pyr);

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_CUT_PARTY_TELEPORT);
    NETMSG_PUSHS32(pSector->id);
    NETMSG_PUSHVEC3(*pPos);
    NETMSG_PUSHVEC3(pyr);
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_BroadcastMotsCutscene(int bBegin, int bStartup)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !jkCoop_IsCutsceneSyncEnabled())
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)(bBegin ? JK_COOP_CUT_MOTS_BEGIN : JK_COOP_CUT_MOTS_END));
    NETMSG_PUSHU8((uint8_t)(bStartup ? 1 : 0));
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_SendSceneOver(int idTo)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_CUT_OPENING_OVER);
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

// After a scene, each player's own view again: from behind for who has set that
// for the lightsaber (the scripts ask for the host's setting), as weap_saber.cog
// does when it's drawn.
void jkCoop_GiveOwnView(void)
{
    SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;
    int saberBin = Main_bMotsCompat ? SITHBIN_MOTS_LIGHTSABER : SITHBIN_LIGHTSABER;
    if (jkPlayer_setSaberCam && !sithCamera_g_curCycleCamNum && pPlayer && pPlayer->actorParams.pPlayer
        && pPlayer->actorParams.pPlayer->curWeaponID == saberBin)
        sithCamera_CycleCamera();
    else
        sithCamera_SetCurrentToCycleCamera();
}

void jkCoop_SendLevelVerbThing(int op, SithThing* pThing, int i0, int i1, flex_t f0, flex_t f1, const rdVector3* pVec)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !pThing)
        return;

    rdVector3 vec;
    if (pVec)
        vec = *pVec;
    else
        rdVector_Zero3(&vec);

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)op);
    NETMSG_PUSHS32((int32_t)pThing->guid);
    NETMSG_PUSHS32(i0);
    NETMSG_PUSHS32(i1);
    NETMSG_PUSHF32((flex32_t)f0);
    NETMSG_PUSHF32((flex32_t)f1);
    NETMSG_PUSHVEC3(vec);
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_SendLevelVerbSurface(int op, SithSurface* pSurf, int i0, int i1, flex_t f0, flex_t f1, const rdVector3* pVec)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !pSurf)
        return;

    rdVector3 vec;
    if (pVec)
        vec = *pVec;
    else
        rdVector_Zero3(&vec);

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)op);
    NETMSG_PUSHS32((int32_t)pSurf->index);
    NETMSG_PUSHS32(i0);
    NETMSG_PUSHS32(i1);
    NETMSG_PUSHF32((flex32_t)f0);
    NETMSG_PUSHF32((flex32_t)f1);
    NETMSG_PUSHVEC3(vec);
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_SendLevelVerbParseArg(SithThing* pThing, const char* pArgs)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !pThing || !pArgs || !pArgs[0])
        return;

    size_t len = strlen(pArgs) + 1;
    if (len > 256)
        len = 256;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_VERB_PARSE_ARG);
    NETMSG_PUSHS32((int32_t)pThing->guid);
    NETMSG_PUSHU16((uint16_t)len);
    NETMSG_PUSHSTR(pArgs, len);
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_SendLevelVerbGravity(flex_t gravity)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_VERB_SET_GRAVITY);
    NETMSG_PUSHF32((flex32_t)gravity);
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

void jkCoop_SendAnimSync(int idTo, int bBegin)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_VERB_ANIM_SYNC);
    NETMSG_PUSHU8((uint8_t)(bBegin ? 1 : 0));
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

void jkCoop_SendLaidBy(SithThing* pThing, int idTo)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;
    SithThing* pOwner = sithThing_GetThingParent(pThing);
    if (pOwner == pThing)
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_VERB_LAID_BY);
    NETMSG_PUSHS32((int32_t)pThing->guid);
    NETMSG_PUSHS32((int32_t)pOwner->guid);
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

void jkCoop_SendWeight(SithThing* pThing, int idTo, int bOnlyChanged)
{
    // A player's is their own game's business (weap_eweb_m.cog).
    if (!jkCoop_IsActive() || !sithNet_isServer || pThing->moveType != SITH_MT_PHYSICS || pThing->type == SITH_THING_PLAYER)
        return;
    if (bOnlyChanged && (!pThing->pTemplate || pThing->physicsParams.mass == pThing->pTemplate->physicsParams.mass))
        return;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)JK_COOP_VERB_WEIGHT);
    NETMSG_PUSHS32((int32_t)pThing->guid);
    NETMSG_PUSHF32((flex32_t)pThing->physicsParams.mass);
    NETMSG_END(DSS_COOP_LEVEL_VERB);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

static int jkCoop_TakeWeight(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    NETMSG_POPU8();
    if (NETMSG_IN_LEFT(pMsg) < 8)
        return 0;
    SithThing* pThing = sithThing_GetGuidThing(NETMSG_POPS32());
    flex32_t mass = NETMSG_POPF32();
    if (!pThing || pThing->moveType != SITH_MT_PHYSICS || pThing->type == SITH_THING_PLAYER || !(mass >= 0.0f && mass < 1000000.0f))
        return 0;
    pThing->physicsParams.mass = mass;
    return 1;
}

// Added: a mine somebody steps on, or a charge that is hit, goes off in every game
// at once, when the host's game says so, or the one whose player (or their shot)
// did it. Each game by itself would set off its own copy, by where it has things
// at that moment, and miss a mine that the others still have, or keep one that is
// gone. Returns 0 if this game has to wait for the word.
int jkCoop_SetOffCharge(SithThing* pWeapon, SithThing* pBy, int fuseMs)
{
    if (!jkCoop_IsActive() || !pWeapon)
        return 1;
    if (!sithNet_isServer)
    {
        SithThing* pLocal = sithPlayer_g_pLocalPlayerThing;
        if (jkCoop_IsWatching() || !pBy || !pLocal || (pBy != pLocal && sithThing_GetThingParent(pBy) != pLocal))
            return 0;
    }

    // Once is enough.
    if ((pWeapon->weaponParams.flags & SITH_WF_PROXIMITY) || !pWeapon->msecLifeLeft || pWeapon->msecLifeLeft > fuseMs)
    {
        NETMSG_START;
        NETMSG_PUSHU8((uint8_t)JK_COOP_VERB_SET_OFF);
        NETMSG_PUSHS32((int32_t)pWeapon->guid);
        NETMSG_PUSHS32(fuseMs);
        NETMSG_END(DSS_COOP_LEVEL_VERB);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_isServer ? -1 : sithNet_serverNetId, 1, 1);
    }
    return 1;
}

static int jkCoop_TakeSetOff(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    NETMSG_POPU8();
    if (NETMSG_IN_LEFT(pMsg) < 8)
        return 0;
    SithThing* pWeapon = sithThing_GetGuidThing(NETMSG_POPS32());
    int fuseMs = NETMSG_POPS32();
    if (!pWeapon || pWeapon->type != SITH_THING_WEAPON || (pWeapon->flags & SITH_TF_DESTROYED) || fuseMs < 1 || fuseMs > 1000)
        return 0;

    // From who set it off: the host tells everyone.
    if (sithNet_isServer)
        jkCoop_SetOffCharge(pWeapon, NULL, fuseMs);

    // As sithWeapon_ThingCollisionHandler and sithWeapon_DamageWeapon do it.
    if (pWeapon->weaponParams.flags & SITH_WF_PROXIMITY)
    {
        pWeapon->weaponParams.flags &= ~SITH_WF_PROXIMITY;
        pWeapon->weaponParams.flags |= SITH_WF_EXPLODE;
        pWeapon->collideSize = 0.0;
        sithSoundClass_PlayModeFirst(pWeapon, SITH_SC_ACTIVATE);
    }
    if (!pWeapon->msecLifeLeft || pWeapon->msecLifeLeft > fuseMs)
        pWeapon->msecLifeLeft = fuseMs;
    return 1;
}

// ---------------------------------------------------------------------------
// Checkpoints, teammate-safe respawn, Classic Wipe & /warp

// Water that pulls whoever is in it down to the bottom and holds them there. Whoever
// came back beside them would drown as well, and then the first one beside them, and
// so on.
static int jkCoop_IsSinkhole(const SithSector* pSector)
{
    const uint32_t pulls = SITH_SECTOR_UNDERWATER | SITH_SECTOR_USETHRUST;
    return (pSector->flags & pulls) == pulls && pSector->thrust.z < (flex_t)-0.05;
}

static int jkCoop_IsDeadlyRoom(int32_t sectorIdx)
{
    for (int i = 0; i < s_numDeadlyRooms; ++i)
        if (s_aDeadlyRooms[i] == sectorIdx)
            return 1;
    return 0;
}

static void jkCoop_AddDeadlyRoom(int32_t sectorIdx)
{
    if (sectorIdx < 0 || jkCoop_IsDeadlyRoom(sectorIdx) || s_numDeadlyRooms >= JK_COOP_DEADLY_ROOM_MAX)
        return;
    s_aDeadlyRooms[s_numDeadlyRooms++] = sectorIdx;
}

// This game's player died. A floor that burns again after a few seconds in which it
// seemed safe, or the bottom of a pit with something in it: whoever comes back to life
// there dies, somebody else comes back beside them and dies as well, and then they
// beside the other, for ever. After two deaths in a row right where they had come
// back, with no enemy about it, nobody comes back in that room again.
void jkCoop_NoteLocalDeath(const SithThing* pPlayer, const SithThing* pKiller)
{
    // Scripts that hurt whoever stands in a room name a player, the room itself or
    // nobody as the source. An enemy, or its shot, is an actor's.
    const int bByEnemy = pKiller && (pKiller->type == SITH_THING_ACTOR || pKiller->type == SITH_THING_WEAPON);
    int bRightThere = 0;

    s_comeback.bDied = 1;
    if (s_comeback.bCameBack && !bByEnemy && pPlayer->sector && !(pPlayer->sector->flags & SITH_SECTOR_FALLDEATH)
        && sithTime_g_msecGameTime - s_comeback.atMs < JK_COOP_DEADLY_ROOM_MS)
    {
        rdVector3 away;
        rdVector_Sub3(&away, &pPlayer->position, &s_comeback.pos);
        bRightThere = fabs((double)away.z) < 0.4 && away.x * away.x + away.y * away.y < (flex_t)(1.5 * 1.5);
    }
    if (!bRightThere)
    {
        s_comeback.deaths = 0;
        return;
    }
    if (++s_comeback.deaths < 2)
        return;
    s_comeback.deaths = 0;
    jkCoop_AddDeadlyRoom(s_comeback.sectorIdx);
    jkCoop_AddDeadlyRoom((int32_t)pPlayer->sector->id);
}

// Before another checkpoint takes the latest one's place.
static void jkCoop_KeepOldCheckpoint(int32_t newSectorIdx)
{
    if (!s_checkpoint.valid || s_checkpoint.sectorIdx == newSectorIdx)
        return;
    if (s_numOldCheckpoints == JK_COOP_CHECKPOINT_MAX_OLD)
    {
        for (int i = 1; i < s_numOldCheckpoints; ++i)
            s_aOldCheckpoints[i - 1] = s_aOldCheckpoints[i];
        --s_numOldCheckpoints;
    }
    s_aOldCheckpoints[s_numOldCheckpoints++] = s_checkpoint;
}

// The latest checkpoint that isn't in a room known to kill.
static const jkCoopCheckpoint* jkCoop_GetUsableCheckpoint(void)
{
    if (!s_checkpoint.valid)
        return NULL;
    if (!jkCoop_IsDeadlyRoom(s_checkpoint.sectorIdx))
        return &s_checkpoint;
    for (int i = s_numOldCheckpoints - 1; i >= 0; --i)
        if (!jkCoop_IsDeadlyRoom(s_aOldCheckpoints[i].sectorIdx))
            return &s_aOldCheckpoints[i];
    return NULL;
}

static int jkCoop_IsGroundedSafeThing(const SithThing* pThing)
{
    if (!jkCoop_IsThingAlivePlayer(pThing))
        return 0;
    if (!pThing->sector)
        return 0;
    if ((pThing->sector->flags & SITH_SECTOR_FALLDEATH) != 0 || jkCoop_IsSinkhole(pThing->sector)
        || jkCoop_IsDeadlyRoom((int32_t)pThing->sector->id))
        return 0;
    if (pThing->moveType == SITH_MT_PHYSICS)
    {
        if (!pThing->attach_flags && fabs((double)pThing->physicsParams.vel.z) > 0.75)
            return 0;
    }
    return 1;
}

// Up to 16 players begin a mission, or come back, around one place, in rooms
// that were built for one player.
#define JK_COOP_STEP ((flex_t)0.07)  // a player is 0.13 wide
#define JK_COOP_GRID 33              // steps across, the place itself in the middle
#define JK_COOP_MAX_STEPS 256
#define JK_COOP_MAX_SPOTS 36

typedef struct jkCoopSpot
{
    SithSector* pSector;
    rdVector3 pos;
    int8_t x, y; // steps from the first
    int8_t room; // in how many of the four directions there's room for a step
} jkCoopSpot;

// How far below a place the floor is, up to maxDist, or -1.
static flex_t jkCoop_FloorBelow(SithSector* pSector, const rdVector3* pPos, flex_t maxDist)
{
    rdVector3 from = *pPos;
    rdVector3 down = {0, 0, -1};
    flex_t dist = (flex_t)-1.0;
    sithCollision_SearchForCollisions(pSector, NULL, &from, &down, maxDist, 0,
        RAYCAST_2000 | RAYCAST_800 | RAYCAST_10 | RAYCAST_2);
    for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
    {
        if (dist < (flex_t)0.0 && (pHit->type & (SITHCOLLISION_WORLD | SITHCOLLISION_THING)) != 0)
            dist = pHit->distance;
    }
    sithCollision_DecreaseStackLevel();
    return dist;
}

// Whether something this wide can go a step from a place: no wall, closed door
// or piece of furniture in the way.
static int jkCoop_CanStep(const jkCoopSpot* pFrom, const rdVector3* pDir, flex_t radius)
{
    rdVector3 from = pFrom->pos;
    rdVector3 dir = *pDir;
    int blocked = 0;
    sithCollision_SearchForCollisions(pFrom->pSector, NULL, &from, &dir, JK_COOP_STEP, radius,
        RAYCAST_2000 | RAYCAST_800 | RAYCAST_2);
    for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
    {
        if ((pHit->type & (SITHCOLLISION_WORLD | SITHCOLLISION_THING)) != 0)
            blocked = 1;
    }
    sithCollision_DecreaseStackLevel();
    return !blocked;
}

// Where a step leads: 0 if it's over a ledge or a shaft, or into a sector that
// kills or is under water. floorDist: how high above the floor the first place
// is, or -1 if that's under water.
static int jkCoop_Step(const jkCoopSpot* pFrom, const rdVector3* pDir, flex_t floorDist, jkCoopSpot* pOut)
{
    rdVector3 from = pFrom->pos;
    rdVector3 dir = *pDir;
    rdVector3 to = from;
    rdVector_ScaleAdd3Acc(&to, &dir, JK_COOP_STEP);
    SithSector* pSector = sithCollision_FindSectorInRadius(pFrom->pSector, &from, &to, (flex_t)0.0);
    if (!pSector || (pSector->flags & SITH_SECTOR_FALLDEATH) != 0)
        return 0;

    if (floorDist >= (flex_t)0.0)
    {
        if ((pSector->flags & SITH_SECTOR_UNDERWATER) != 0)
            return 0;
        // The same floor, a slope, or a stair up or down.
        flex_t dist = jkCoop_FloorBelow(pSector, &to, floorDist + (flex_t)0.1);
        if (dist < (flex_t)0.0 || dist < floorDist - (flex_t)0.1)
            return 0;
        rdVector3 onFloor = to;
        onFloor.z += floorDist - dist;
        pSector = sithCollision_FindSectorInRadius(pSector, &to, &onFloor, (flex_t)0.0);
        if (!pSector)
            return 0;
        to = onFloor;
    }
    pOut->pSector = pSector;
    pOut->pos = to;
    return 1;
}

static int jkCoop_IsApart(const rdVector3* pPos, const jkCoopSpot* aSpots, int num, flex_t gap)
{
    for (int i = 0; i < num; ++i)
    {
        rdVector3 d;
        rdVector_Sub3(&d, pPos, &aSpots[i].pos);
        if (d.x * d.x + d.y * d.y < gap * gap)
            return 0;
    }
    return 1;
}

// At least `need` places around a spot, or all there are, the nearest first.
// Walks out from the spot in small steps, so nobody ends up behind a wall, in a
// door or over a shaft, and takes places with room around them, a little apart.
// Only where there aren't enough of those it takes closer and tighter ones. The
// spot itself is the first, and the only one if it has no floor within maxFall
// below it. Every player's game finds the same ones.
static int jkCoop_FindSpots(SithSector* pBaseSector, const rdVector3* pBasePos, flex_t radius, flex_t maxFall, int need, jkCoopSpot* aSpots)
{
    static const int8_t kDirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    static const flex_t kGaps[4] = { 0.20f, 0.135f, 0.135f, 0.065f };
    static const int8_t kRoom[4] = { 4, 4, 2, 0 };
    static jkCoopSpot aSteps[JK_COOP_MAX_STEPS];
    static uint8_t aSeen[JK_COOP_GRID][JK_COOP_GRID];
    const int mid = JK_COOP_GRID / 2;

    if (need > JK_COOP_MAX_SPOTS)
        need = JK_COOP_MAX_SPOTS;
    memset(aSeen, 0, sizeof(aSeen));
    memset(&aSteps[0], 0, sizeof(aSteps[0]));
    aSteps[0].pSector = pBaseSector;
    aSteps[0].pos = *pBasePos;
    aSeen[mid][mid] = 1;
    int numSteps = 1;
    aSpots[0] = aSteps[0];
    int num = 1;

    flex_t floorDist = (flex_t)-1.0;
    if ((pBaseSector->flags & SITH_SECTOR_UNDERWATER) == 0)
    {
        floorDist = jkCoop_FloorBelow(pBaseSector, pBasePos, maxFall);
        if (floorDist < (flex_t)0.0)
            return num;
    }

    for (int i = 0; i < numSteps && num < need; ++i)
    {
        for (int d = 0; d < 4; ++d)
        {
            rdVector3 dir = { kDirs[d][0], kDirs[d][1], 0 };
            int bRoom = jkCoop_CanStep(&aSteps[i], &dir, radius);
            if (bRoom)
                ++aSteps[i].room;
            int x = aSteps[i].x + kDirs[d][0];
            int y = aSteps[i].y + kDirs[d][1];
            if (numSteps == JK_COOP_MAX_STEPS || x < -mid || x > mid || y < -mid || y > mid || aSeen[mid + y][mid + x])
                continue;
            // The spot itself can be a tight squeeze, as beside the table that
            // Mission 1 of Jedi Knight begins at.
            if (!bRoom && !jkCoop_CanStep(&aSteps[i], &dir, radius * (flex_t)0.7))
                continue;
            if (!jkCoop_Step(&aSteps[i], &dir, floorDist, &aSteps[numSteps]))
                continue;
            aSteps[numSteps].x = (int8_t)x;
            aSteps[numSteps].y = (int8_t)y;
            aSteps[numSteps].room = 0;
            aSeen[mid + y][mid + x] = 1;
            ++numSteps;
        }
        if (aSteps[i].room >= kRoom[0] && jkCoop_IsApart(&aSteps[i].pos, aSpots, num, kGaps[0]))
            aSpots[num++] = aSteps[i];
    }
    for (int pass = 1; pass < 4; ++pass)
    {
        for (int i = 1; i < numSteps && num < need; ++i)
        {
            if (aSteps[i].room >= kRoom[pass] && jkCoop_IsApart(&aSteps[i].pos, aSpots, num, kGaps[pass]))
                aSpots[num++] = aSteps[i];
        }
    }
    return num;
}

// Whether someone else, a player or a character of the level, stands there.
static int jkCoop_IsSpotTaken(const SithThing* pMover, const jkCoopSpot* pSpot, flex_t radius)
{
    rdVector3 at = pSpot->pos;
    rdVector3 zero;
    int taken = 0;
    rdVector_Zero3(&zero);
    sithCollision_SearchForCollisions(pSpot->pSector, NULL, &at, &zero, 0, radius,
        RAYCAST_400 | RAYCAST_80 | RAYCAST_2);
    for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
    {
        const SithThing* pThing = (pHit->type & SITHCOLLISION_THING) != 0 ? pHit->pThingCollided : NULL;
        if (pThing && pThing != pMover && (pThing->type == SITH_THING_PLAYER || pThing->type == SITH_THING_ACTOR)
            && (pThing->flags & SITH_TF_DEAD) == 0)
            taken = 1;
    }
    sithCollision_DecreaseStackLevel();
    return taken;
}

// Where a player goes around a spot. Players who are put down at the same
// moment don't see each other there yet, so each takes a place by their number
// in the game: the host's is the spot itself. If someone stands on theirs they
// take one past everyone's. standsOnIt: the number of the player who already
// stands on the spot, or -1. Returns how good it is: 2 a place of their own, 1
// one they may share, 0 none beside who stands there.
static int jkCoop_PickSpotAround(SithThing* pPlayer, SithSector* pBaseSector, const rdVector3* pBasePos, int standsOnIt, rdVector3* pOutPos, SithSector** ppOutSector)
{
    static jkCoopSpot aSpots[JK_COOP_MAX_SPOTS];

    int first = standsOnIt >= 0 ? 1 : 0;
    int own = first;
    int past = first; // the first place that isn't anyone's
    for (int i = 0; i < JKPLAYER_NUM_INFOS; ++i)
    {
        int place = i < standsOnIt ? i + 1 : i;
        if (jkPlayer_playerInfos[i].pLocalPlayer == pPlayer && place >= first)
            own = place;
        if ((jkPlayer_playerInfos[i].flags & 1) != 0 && place >= past)
            past = place + 1;
    }
    if (own >= past)
        past = own + 1;

    flex_t radius = pPlayer->moveSize > (flex_t)0.01 ? pPlayer->moveSize : (flex_t)0.065;
    // A teammate may be in the middle of a jump over a shaft; a level may begin
    // with a fall.
    int num = jkCoop_FindSpots(pBaseSector, pBasePos, radius, standsOnIt >= 0 ? (flex_t)0.35 : (flex_t)3.0, past + 4, aSpots);
    if (num <= first)
        return 0;

    int pick = first + (own - first) % (num - first);
    int bFree = !jkCoop_IsSpotTaken(pPlayer, &aSpots[pick], radius);
    for (int n = 0; n < num - first && !bFree; ++n)
    {
        int i = first + (past - first + n) % (num - first);
        if (!jkCoop_IsSpotTaken(pPlayer, &aSpots[i], radius))
        {
            pick = i;
            bFree = 1;
        }
    }
    // When every offset is occupied, try another teammate or the
    // checkpoint. A blocked checkpoint has only its authored center left.
    if (!bFree)
    {
        if (standsOnIt >= 0)
            return 0;
        pick = 0;
    }
    *pOutPos = aSpots[pick].pos;
    *ppOutSector = aSpots[pick].pSector;
    return bFree && own < num ? 2 : 1;
}

void jkCoop_RecordCheckpoint(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr)
{
    if (!pSector || !pPos)
        return;
    if ((pSector->flags & SITH_SECTOR_FALLDEATH) != 0)
        return;

    jkCoop_KeepOldCheckpoint((int32_t)pSector->id);
    s_checkpoint.valid = 1;
    s_checkpoint.sectorIdx = pSector->id;
    s_checkpoint.pos = *pPos;
    if (pPyr)
        s_checkpoint.pyr = *pPyr;
    else
        rdVector_Zero3(&s_checkpoint.pyr);
    s_checkpoint.seq++;

    if (jkCoop_IsActive() && sithNet_isServer && (sithMessage_g_outputstream & 5))
    {
        NETMSG_START;
        NETMSG_PUSHU8(JK_COOP_CHECKPOINT_SYNC);
        NETMSG_PUSHS32(s_checkpoint.sectorIdx);
        NETMSG_PUSHVEC3(s_checkpoint.pos);
        NETMSG_PUSHVEC3(s_checkpoint.pyr);
        NETMSG_PUSHU32(s_checkpoint.seq);
        NETMSG_END(DSS_COOP_CHECKPOINT);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 5, 1);
    }
}

// A checkpoint outlives the moment it's taken. A lift that has moved on, or the top of
// a jump, would drop whoever comes back into an open shaft, and a running belt carries
// them into whatever is at its end.
static int jkCoop_HasLastingFooting(const SithThing* pThing)
{
    if ((pThing->sector->flags & SITH_SECTOR_UNDERWATER) != 0 || pThing->moveType != SITH_MT_PHYSICS)
        return 1;
    if (!pThing->attach_flags)
        return 0;
    if ((pThing->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE)) != 0)
    {
        const SithThing* pBase = pThing->attachedThing;
        if (pBase && pBase->moveType == SITH_MT_PATH && pBase->trackParams.loadedFrames > 0)
            return 0;
    }
    if ((pThing->attach_flags & SITH_ATTACH_SURFACE) != 0 && pThing->attachedSurface
        && (pThing->attachedSurface->flags & SITH_SURFACE_SCROLLING) != 0)
        return 0;
    return 1;
}

void jkCoop_RecordCheckpointFromThing(SithThing* pThing)
{
    if (!jkCoop_IsGroundedSafeThing(pThing) || !jkCoop_HasLastingFooting(pThing))
        return;
    rdVector3 pyr;
    rdMatrix_ExtractAngles34(&pThing->orient, &pyr);
    jkCoop_RecordCheckpoint(pThing->sector, &pThing->position, &pyr);
}

int jkCoop_GetLatestCheckpoint(jkCoopCheckpoint* pOut)
{
    if (!pOut)
        return 0;
    *pOut = s_checkpoint;
    return s_checkpoint.valid != 0;
}

// A place beside this teammate, if they stand on the ground, facing where they
// face. As good as jkCoop_PickSpotAround says, or 0.
int jkCoop_FindSpotBeside(SithThing* pPlayer, int mate, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr)
{
    if (!pPlayer || !jkCoop_IsPlayerAlive(mate))
        return 0;
    SithThing* pMate = jkPlayer_playerInfos[mate].pLocalPlayer;
    if (pMate == pPlayer || !jkCoop_IsGroundedSafeThing(pMate))
        return 0;
    int found = jkCoop_PickSpotAround(pPlayer, pMate->sector, &pMate->position, mate, pOutPos, ppOutSector);
    if (found)
        rdMatrix_ExtractAngles34(&pMate->orient, pOutPyr);
    return found;
}

int jkCoop_GetRespawnMate(void)
{
    return s_respawnMate;
}

static int jkCoop_SearchRespawnSpot(SithThing* pDeadPlayer, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr)
{
    // 1. Beside a living teammate who stands on the ground: the one this player
    // waits to join, else the first with a place for each of us around them, or
    // the first with any.
    int wanted = pDeadPlayer == sithPlayer_g_pLocalPlayerThing ? jkCoopEntry_GetMate() : -1;
    s_respawnMate = wanted;
    if (jkCoop_FindSpotBeside(pDeadPlayer, wanted, ppOutSector, pOutPos, pOutPyr))
        return 1;
    s_respawnMate = -1;
    int bFound = 0;
    int numTried = 0;
    for (int i = 0; i < 32 && (numTried < 4 || !bFound) && bFound < 2; ++i)
    {
        SithSector* pSector = NULL;
        rdVector3 pos, pyr;
        if (!jkCoop_IsPlayerAlive(i) || jkPlayer_playerInfos[i].pLocalPlayer == pDeadPlayer
            || !jkCoop_IsGroundedSafeThing(jkPlayer_playerInfos[i].pLocalPlayer))
            continue;
        ++numTried;
        int found = jkCoop_FindSpotBeside(pDeadPlayer, i, &pSector, &pos, &pyr);
        if (found > bFound)
        {
            bFound = found;
            s_respawnMate = i;
            *ppOutSector = pSector;
            *pOutPos = pos;
            *pOutPyr = pyr;
        }
    }
    if (bFound)
        return 1;

    // 2. Latest validated checkpoint, or start 0 (the real level entrance).
    rdVector3 base;
    const jkCoopCheckpoint* pCheckpoint = jkCoop_GetUsableCheckpoint();
    SithSector* pBase = pCheckpoint && sithWorld_g_pCurrentWorld
        ? sithSector_GetPtrFromIdx(pCheckpoint->sectorIdx) : NULL;
    if (pBase && !(pBase->flags & SITH_SECTOR_FALLDEATH))
    {
        base = pCheckpoint->pos;
        *pOutPyr = pCheckpoint->pyr;
    }
    else
    {
        pBase = jkPlayer_playerInfos[0].pInSector;
        if (!pBase)
            return 0;
        base = jkPlayer_playerInfos[0].orient.scale;
        rdMatrix_ExtractAngles34(&jkPlayer_playerInfos[0].orient, pOutPyr);
    }
    return jkCoop_PickSpotAround(pDeadPlayer, pBase, &base, -1, pOutPos, ppOutSector) != 0;
}

int jkCoop_FindSafeRespawnSpot(SithThing* pDeadPlayer, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr)
{
    if (!pDeadPlayer || !ppOutSector || !pOutPos || !pOutPyr
        || !jkCoop_SearchRespawnSpot(pDeadPlayer, ppOutSector, pOutPos, pOutPyr))
        return 0;

    // /warp looks for a place here as well, but only the dead come back.
    if (pDeadPlayer == sithPlayer_g_pLocalPlayerThing && s_comeback.bDied)
    {
        s_comeback.bDied = 0;
        s_comeback.bCameBack = 1;
        s_comeback.sectorIdx = (int32_t)(*ppOutSector)->id;
        s_comeback.pos = *pOutPos;
        s_comeback.atMs = sithTime_g_msecGameTime;
    }
    return 1;
}

static void jkCoop_TeleportLocalPlayerTo(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr)
{
    SithThing* pPlr = sithPlayer_g_pLocalPlayerThing;
    if (!pPlr || !pSector || !pPos || jkCoop_IsWatching())
        return;

    rdVector3 posCopy = *pPos;
    rdMatrix34 orient;
    if (pPyr)
    {
        rdVector3 pyrCopy = *pPyr;
        rdMatrix_BuildRotate34(&orient, &pyrCopy);
    }
    else
        orient = pPlr->orient;

    sithThing_ExitSector(pPlr);
    sithThing_SetPositionAndOrient(pPlr, &posCopy, &orient);
    sithThing_EnterSector(pPlr, pSector, 1, 0);
    if (pPlr->moveType == SITH_MT_PHYSICS)
    {
        // SITH_PF_800 (stands upright) stays as the template has it (sithPlayer_NewPlayer).
        pPlr->physicsParams.flags &= ~(SITH_PF_CROUCHING | SITH_PF_NOTHRUST | SITH_PF_100);
        pPlr->physicsParams.flags |= (SITH_PF_USEGRAVITY | SITH_PF_USETHRUST);
        sithPhysics_ResetThingMovement(pPlr);
    }
    if (sithMessage_g_outputstream)
        sithDSSThing_Pos(pPlr, -1, 1);
}

static int jkCoop_IsNear(const SithThing* pA, const SithThing* pB)
{
    rdVector3 d;
    rdVector_Sub3(&d, &pA->position, &pB->position);
    return rdVector_Dot3(&d, &d) < JK_COOP_WARP_NEAR * JK_COOP_WARP_NEAR;
}

// Whom a player who warps goes to: the teammate with the most others around them.
// Those right here come last, as somebody shut in with them wants to get out, and
// so do those that they have just been to, so that warping again goes on to the
// next.
static int jkCoop_GetWarpMate(const SithThing* pPlayer, uint32_t notMask)
{
    int best = -1;
    int bestScore = 0;
    for (int i = 0; i < 32; ++i)
    {
        const SithThing* pMate = jkPlayer_playerInfos[i].pLocalPlayer;
        if ((notMask & (1u << i)) || !jkCoop_IsPlayerAlive(i) || pMate == pPlayer || !jkCoop_IsGroundedSafeThing(pMate))
            continue;
        int score = 1;
        for (int j = 0; j < 32; ++j)
        {
            if (j != i && jkCoop_IsPlayerAlive(j) && jkPlayer_playerInfos[j].pLocalPlayer != pPlayer
                && jkCoop_IsNear(pMate, jkPlayer_playerInfos[j].pLocalPlayer))
                ++score;
        }
        if (!jkCoop_IsNear(pMate, pPlayer))
            score += 100;
        if (score > bestScore)
        {
            best = i;
            bestScore = score;
        }
    }
    return best;
}

static int jkCoop_WarpToTeammate(SithThing* pPlayer)
{
    const uint32_t nowMs = stdPlatform_GetTimeMsec();
    if (nowMs - s_warp.atMs >= JK_COOP_WARP_AGAIN_MS)
        s_warp.beenMask = 0;

    uint32_t notMask = s_warp.beenMask;
    for (int num = 0; num < 64; ++num)
    {
        const int mate = jkCoop_GetWarpMate(pPlayer, notMask);
        if (mate < 0)
        {
            if (!s_warp.beenMask)
                return 0;
            notMask &= ~s_warp.beenMask; // from the first one again
            s_warp.beenMask = 0;
            continue;
        }
        SithSector* pSec = NULL;
        rdVector3 pos, pyr;
        notMask |= 1u << mate;
        if (!jkCoop_FindSpotBeside(pPlayer, mate, &pSec, &pos, &pyr))
            continue;

        s_warp.beenMask |= 1u << mate;
        s_warp.atMs = nowMs;
        jkCoop_TeleportLocalPlayerTo(pSec, &pos, &pyr);
        char16_t wText[128];
        jk_snwprintf(wText, 128, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_IN_BESIDE"), jkPlayer_playerInfos[mate].player_name);
        sithConsole_PrintWString(wText);
        return 1;
    }
    return 0;
}

int jkCoop_WarpToHostOrTeammate(SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || !pPlayer || pPlayer != sithPlayer_g_pLocalPlayerThing)
        return 0;
    if (jkCoop_WarpToTeammate(pPlayer))
        return 1;

    SithSector* pSec = NULL;
    rdVector3 pos, pyr;
    if (!jkCoop_FindSafeRespawnSpot(pPlayer, &pSec, &pos, &pyr))
        return 0;
    jkCoop_TeleportLocalPlayerTo(pSec, &pos, &pyr);
    sithConsole_PrintWString(jkStrings_GetUniStringWithFallback("GUIEXT_COOP_IN_ALONE"));
    return 1;
}

void jkCoop_RequestWarpToHost(void)
{
    if (!jkCoop_IsActive() || !sithPlayer_g_pLocalPlayerThing || jkCoop_IsWatching())
        return;

    if (jkCoopEntry_IsWaiting())
    {
        jkCoopEntry_GoNow();
        return;
    }
    if (!jkCoop_IsThingAlivePlayer(sithPlayer_g_pLocalPlayerThing)) // Fire brings them back
        return;

    if (jkCoop_WarpToHostOrTeammate(sithPlayer_g_pLocalPlayerThing))
        return;

    if (!sithNet_isServer && (sithMessage_g_outputstream & 1))
    {
        NETMSG_START;
        NETMSG_PUSHU8(JK_COOP_CHECKPOINT_WARP);
        NETMSG_PUSHS32(playerThingIdx);
        NETMSG_END(DSS_COOP_CHECKPOINT);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_serverNetId, 1, 1);
    }
}

void jkCoop_CheckPartyWipe(void)
{
    if (!jkCoop_IsClassicWipeEnabled() || !sithNet_isServer || !sithWorld_g_pCurrentWorld)
        return;
    if (sithMulti_quitGameState || s_wipeReloadSent)
        return;

    int activeCount = 0;
    int aliveCount = 0;
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;

    for (uint32_t i = 0; i < limit; ++i)
    {
        if (i == 0 && jkGuiNetHost_bIsDedicated)
            continue;
        if ((jkPlayer_playerInfos[i].flags & 1) == 0)
            continue;
        ++activeCount;
        if (jkCoop_IsThingAlivePlayer(jkPlayer_playerInfos[i].pLocalPlayer))
            ++aliveCount;
    }

    if (activeCount > 0 && aliveCount == 0)
    {
        if (!s_wipeDetectedAtMs)
        {
            s_wipeDetectedAtMs = sithTime_g_msecGameTime;
            sithMulti_SendChat("Party wiped! Reloading mission...", -1, -1);
            sithConsole_PrintString("Party wiped! Reloading mission...");
        }
        else if (sithTime_g_msecGameTime >= s_wipeDetectedAtMs + JK_COOP_WIPE_DELAY_MS)
        {
            s_wipeReloadSent = 1;
            jkCoop_OnEndLevel(0);
        }
    }
    else
    {
        s_wipeDetectedAtMs = 0;
    }
}

// Refresh the checkpoint as the party explores. Whether a spot is safe only shows with
// time: a script may hurt whoever stands there once a second, and a player who fell into
// such a pit looks fine until it does. So a new spot counts only after its player has
// lived through the next few seconds unhurt.
static void jkCoop_TickCheckpoint(void)
{
    const uint32_t nowMs = sithTime_g_msecGameTime;
    SithThing* pLead = jkCoop_GetAnyLivingPlayerThing();

    if (s_checkpointTrial.valid)
    {
        if (!pLead || pLead->idx != s_checkpointTrial.thingIdx
            || pLead->actorParams.health < s_checkpointTrial.health - (flex_t)0.5)
            s_checkpointTrial.valid = 0;
        else if (nowMs - s_checkpointTrial.startedMs >= JK_COOP_CHECKPOINT_PROOF_MS)
        {
            s_checkpointTrial.valid = 0;
            s_lastAutoCheckpointMs = nowMs;
            jkCoop_RecordCheckpoint(sithSector_GetPtrFromIdx(s_checkpointTrial.sectorIdx),
                &s_checkpointTrial.pos, &s_checkpointTrial.pyr);
        }
        else if (pLead->actorParams.health > s_checkpointTrial.health)
            s_checkpointTrial.health = pLead->actorParams.health;
        return;
    }

    if (nowMs < s_lastAutoCheckpointMs + JK_COOP_CHECKPOINT_MIN_MS - JK_COOP_CHECKPOINT_PROOF_MS)
        return;
    if (!pLead || !jkCoop_IsGroundedSafeThing(pLead) || !jkCoop_HasLastingFooting(pLead))
        return;
    if (s_checkpoint.valid && s_checkpoint.sectorIdx == (int32_t)pLead->sector->id)
        return;
    s_checkpointTrial.valid = 1;
    s_checkpointTrial.thingIdx = pLead->idx;
    s_checkpointTrial.sectorIdx = (int32_t)pLead->sector->id;
    s_checkpointTrial.pos = pLead->position;
    rdMatrix_ExtractAngles34(&pLead->orient, &s_checkpointTrial.pyr);
    s_checkpointTrial.health = pLead->actorParams.health;
    s_checkpointTrial.startedMs = nowMs;
}

// The lift or door that a script was given for one of its symbols, counted in the order
// in which the script declares them.
static SithThing* jkCoop_GetScriptMover(const sithCog* pCog, uint32_t symbol)
{
    if (symbol >= pCog->pScript->numSymbolRefs)
        return NULL;
    const int32_t idx = (int32_t)pCog->pSymbolTable->aSymbols[pCog->pScript->aSymRefs[symbol].hash].val.data[0];
    if (idx < 0 || idx > sithWorld_g_pCurrentWorld->numThings)
        return NULL;
    SithThing* pThing = &sithWorld_g_pCurrentWorld->aThings[idx];
    return pThing->type && pThing->moveType == SITH_MT_PATH && pThing->trackParams.loadedFrames > 1 ? pThing : NULL;
}

static int jkCoop_IsSomebodyOnLift(const SithThing* pFloor)
{
    for (int i = 0; i < 32; ++i)
    {
        if (!jkCoop_IsPlayerAlive(i))
            continue;
        const SithThing* pPlayer = jkPlayer_playerInfos[i].pLocalPlayer;
        const double dx = (double)(pPlayer->position.x - pFloor->position.x);
        const double dy = (double)(pPlayer->position.y - pFloor->position.y);
        const double dz = (double)(pPlayer->position.z - pFloor->position.z);
        if (fabs(dx) < 0.25 && fabs(dy) < 0.25 && dz > -0.1 && dz < 0.6)
            return 1;
    }
    return 0;
}

static void jkCoop_MoveToFrame(SithThing* pThing, int frame, flex_t speed)
{
    sithDSSThing_PathMove(pThing, (int16_t)frame, speed, 0, -1, 255);
    sithTrackThing_MoveToFrame(pThing, frame, speed);
}

// Three lifts of Mysteries of the Sith's temples are as wide as a player or two, go down
// with the first and stay there. Nobody else could ever follow, and nobody at all if it
// left empty. In a campaign they come up again, once nobody is on them anymore.
static const struct
{
    const char* pName;
    int8_t floor;      // which of the script's symbols it is
    int8_t roof;       // what goes with it, or -1
    int8_t atTheTop;   // what opens or comes back once it's up again, or -1
    int8_t topFrame;   // where that is then
    int8_t bScriptOnce; // the script runs only once, and does more than move the lift
    float speed;
    float topSpeed;
} s_aOneManLifts[JK_COOP_ONE_MAN_LIFTS] = {
    // sector vator, sector boo, thing elev1, thing elev2, thing door: it shuts behind them
    { "s5l3_secretelev.cog",  2,  3,  4, 0, 0, 0.8f, 0.8f },
    // surface lower_adjoin0 to 3, surface button, thing elevator
    { "s5l4_elev_throne.cog", 5, -1, -1, 0, 0, 2.0f, 0.0f },
    // thing elevator, thing catwalk, which is in the floor, out across the pit, or down
    // in it: with the last fight's first words, and everybody's Force gone. Those who
    // follow just ride.
    { "s5l4_elev_disc2.cog",  0, -1,  1, 1, 1, 2.0f, 5.0f },
};

static sithCog* jkCoop_FindScriptsCog(const char* pName)
{
    const void* pScript = sithCog_g_pHashtable ? stdHashtbl_Find(sithCog_g_pHashtable, pName) : NULL;
    for (int32_t i = 0; pScript && i < sithWorld_g_pCurrentWorld->numCogs; ++i)
    {
        if (sithWorld_g_pCurrentWorld->aCogs[i].pScript == pScript)
            return &sithWorld_g_pCurrentWorld->aCogs[i];
    }
    return NULL;
}

static void jkCoop_TickOneManLift(int num)
{
    sithCog* pCog = Main_bMotsCompat ? jkCoop_FindScriptsCog(s_aOneManLifts[num].pName) : NULL;
    if (!pCog)
        return;

    SithThing* pFloor = jkCoop_GetScriptMover(pCog, s_aOneManLifts[num].floor);
    SithThing* pRoof = s_aOneManLifts[num].roof >= 0 ? jkCoop_GetScriptMover(pCog, s_aOneManLifts[num].roof) : NULL;
    SithThing* pTop = s_aOneManLifts[num].atTheTop >= 0 ? jkCoop_GetScriptMover(pCog, s_aOneManLifts[num].atTheTop) : NULL;
    if (!pFloor || (!pRoof && s_aOneManLifts[num].roof >= 0) || (!pTop && s_aOneManLifts[num].atTheTop >= 0)
        || pFloor->trackParams.flags)
        return;
    if (pFloor->curframe == 0)
    {
        if (s_oneManLift[num].bComingBack)
        {
            if (pTop)
                jkCoop_MoveToFrame(pTop, s_aOneManLifts[num].topFrame, (flex_t)s_aOneManLifts[num].topSpeed);
            s_oneManLift[num].bByHand = s_aOneManLifts[num].bScriptOnce;
            s_oneManLift[num].boardedMs = 0;
        }
        s_oneManLift[num].bComingBack = 0;
        s_oneManLift[num].emptySinceMs = 0;
        if (!s_oneManLift[num].bByHand)
            return;
        if (!jkCoop_IsSomebodyOnLift(pFloor))
            s_oneManLift[num].boardedMs = 0;
        else if (!s_oneManLift[num].boardedMs)
            s_oneManLift[num].boardedMs = sithTime_g_msecGameTime | 1;
        else if (sithTime_g_msecGameTime - s_oneManLift[num].boardedMs >= JK_COOP_LIFT_REST_MS)
        {
            if (pTop)
                jkCoop_MoveToFrame(pTop, (int)pTop->trackParams.loadedFrames - 1, (flex_t)s_aOneManLifts[num].topSpeed);
            jkCoop_MoveToFrame(pFloor, 1, (flex_t)s_aOneManLifts[num].speed);
        }
    }
    else if (jkCoop_IsSomebodyOnLift(pFloor))
        s_oneManLift[num].emptySinceMs = 0;
    else if (!s_oneManLift[num].emptySinceMs)
        s_oneManLift[num].emptySinceMs = sithTime_g_msecGameTime | 1;
    else if (sithTime_g_msecGameTime - s_oneManLift[num].emptySinceMs >= JK_COOP_LIFT_REST_MS)
    {
        s_oneManLift[num].bComingBack = 1;
        jkCoop_MoveToFrame(pFloor, 0, (flex_t)s_aOneManLifts[num].speed);
        if (pRoof)
            jkCoop_MoveToFrame(pRoof, 0, (flex_t)s_aOneManLifts[num].speed);
    }
}

void jkCoop_Tick(void)
{
    if (!jkCoop_IsActive() || !sithWorld_g_pCurrentWorld)
        return;

    if (sithNet_isServer)
    {
        jkCoopFoes_LookAtWhatFalls();
        jkCoop_TickCheckpoint();
        for (int i = 0; i < JK_COOP_ONE_MAN_LIFTS; ++i)
            jkCoop_TickOneManLift(i);
        jkCoop_CheckPartyWipe();
    }
    jkCoopAlert_Tick();
    jkCoopEntry_Tick();
    jkCoopVerbs_Tick();
    jkCoopLoadout_Tick();
}

// ---------------------------------------------------------------------------
// End-level debounce & bIsAPath

int jkCoop_ShouldAcceptEndLevel(int bIsAPath)
{
    (void)bIsAPath;
    if (!jkCoop_IsActive())
        return 1;
    if (s_endLevelAccepted)
        return 0;
    s_endLevelAccepted = 1;
    return 1;
}

int jkCoop_GetPendingEndLevelPath(void)
{
    return s_pendingEndLevelPath;
}

void jkCoop_SetPendingEndLevelPath(int bIsAPath)
{
    s_pendingEndLevelPath = bIsAPath ? 1 : 0;
}

void jkCoop_OnEndLevel(int bIsAPath)
{
    int pathVal = bIsAPath ? 1 : 0;
    if (jkCoop_IsActive())
    {
        if (!jkCoop_ShouldAcceptEndLevel(pathVal))
            return;
        s_pendingEndLevelPath = pathVal;
        if (sithNet_isServer)
            jkDSS_SendEndLevelEx(pathVal);
    }
    else if (sithNet_isMulti)
    {
        if (sithNet_isServer)
            jkDSS_SendEndLevelEx(pathVal);
    }
    else
    {
        jkMain_EndLevel(pathVal);
    }
}

// ---------------------------------------------------------------------------
// Inter-level network-pumped Ready Barrier & Story-Only Party Vote

static uint32_t jkCoop_ComputeConnectedMask(void)
{
    uint32_t mask = 0;
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        if (i == 0 && jkGuiNetHost_bIsDedicated)
            continue;
        if ((jkPlayer_playerInfos[i].flags & 1) != 0)
            mask |= (1u << i);
    }
    if (!mask && playerThingIdx >= 0 && playerThingIdx < 32)
        mask = (1u << playerThingIdx);
    return mask;
}

// Between two missions only the host is told who leaves, so the others go by
// the host's word once they have it.
static void jkCoop_CountParty(void)
{
    if (sithNet_isServer || !s_ready.connectedMask)
        s_ready.connectedMask = jkCoop_ComputeConnectedMask();
}

// How far a player is on the way from one mission to the next. Everybody goes
// through the same steps, but nobody waits at the end of the first one, and the
// host needn't wait for anybody.
static int jkCoop_PlaceOf(int episodeIdx, int step)
{
    return (episodeIdx + 1) * 4 + step;
}

#define JK_COOP_PLACE_PLAYING (0x7FFFFFFF) // the host's, once the next one has begun

static int jkCoop_IsSameWay(int place, int other)
{
    return place / 4 == other / 4;
}

static void jkCoop_SendReadyPacket(int idTo, uint8_t subOp)
{
    if (!jkCoop_IsActive())
        return;

    uint32_t savedOut = sithMessage_g_outputstream;
    sithMessage_g_outputstream |= 1u;

    NETMSG_START;
    NETMSG_PUSHU8(subOp); // 0=state broadcast, 1=client ready update, 3=keepalive
    NETMSG_PUSHU8((uint8_t)(playerThingIdx >= 0 && playerThingIdx < 32 ? playerThingIdx : 0));
    NETMSG_PUSHU8((uint8_t)s_ready.playerStages[playerThingIdx >= 0 && playerThingIdx < 32 ? playerThingIdx : 0]);
    NETMSG_PUSHU8((uint8_t)(s_ready.released ? 1 : 0));
    NETMSG_PUSHS32(s_ready.place);
    NETMSG_PUSHU32(s_ready.readyMask);
    NETMSG_PUSHU32(s_ready.connectedMask);
    if (sithNet_isServer)
    {
        // What each player is doing, for the others' lists: a joiner tells
        // only the host.
        uint32_t num = jkPlayer_maxPlayers < 32 ? jkPlayer_maxPlayers : 32;
        NETMSG_PUSHU8((uint8_t)num);
        for (uint32_t i = 0; i < num; ++i)
            NETMSG_PUSHU8(s_ready.playerStages[i]);
    }
    NETMSG_END(DSS_COOP_READY);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, subOp == 3 ? 0 : 1);
    sithMessage_g_outputstream = savedOut;
}

static void jkCoop_SendVotePacket(int idTo, uint8_t subOp, int playerIdx, int choice)
{
    if (!jkCoop_IsActive())
        return;

    uint32_t savedOut = sithMessage_g_outputstream;
    sithMessage_g_outputstream |= 1u;

    NETMSG_START;
    NETMSG_PUSHU8(subOp); // 0=tally broadcast, 1=client vote cast
    NETMSG_PUSHU8((uint8_t)(playerIdx & 0x1F));
    NETMSG_PUSHU8((uint8_t)(choice & 0xFF));
    NETMSG_PUSHU8((uint8_t)(s_vote.resolved ? 1 : 0));
    NETMSG_PUSHU8((uint8_t)(s_vote.winner & 0xFF));
    NETMSG_PUSHU8((uint8_t)(s_vote.lightVotes & 0xFF));
    NETMSG_PUSHU8((uint8_t)(s_vote.darkVotes & 0xFF));
    NETMSG_PUSHU8((uint8_t)(s_vote.totalVoters & 0xFF));
    NETMSG_PUSHU8((uint8_t)(s_vote.hostVote & 0xFF));
    NETMSG_END(DSS_COOP_VOTE);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
    sithMessage_g_outputstream = savedOut;
}

// Lets one player on, who waits for a host that plays the next mission already.
static void jkCoop_SendReleaseTo(int idTo)
{
    jkCoopReadyState saved = s_ready;
    s_ready.released = 1;
    s_ready.place = JK_COOP_PLACE_PLAYING;
    jkCoop_SendReadyPacket(idTo, 0);
    s_ready = saved;
}

static void jkCoop_RecountVotes(void);

// The question before a player leaves a mission. A campaign ends for everybody
// with its host.
char16_t* jkCoop_GetAbortText(void)
{
    const int bEndsForAll = jkCoop_IsActive() && sithNet_isServer && jkCoop_GetActivePlayerCount() > 1;
    return jkStrings_GetUniStringWithFallback(bEndsForAll ? "GUIEXT_COOP_ABORT_HOST" : "GUI_CONFIRM_ABORT");
}

void jkCoop_HeardFrom(int playerNum)
{
    if (playerNum == 0)
        s_hostMs = stdPlatform_GetTimeMsec();
}

// When this player leaves the game because the host has gone silent between two
// missions, or 0 while it's there.
uint32_t jkCoop_GetHostGoneMs(void)
{
    if (!s_ready.active || sithNet_isServer || stdPlatform_GetTimeMsec() - s_hostMs < JK_COOP_AWAY_MS)
        return 0;
    return (s_hostMs + JK_COOP_HOST_GONE_MS) | 1;
}

// The host sees which of its friends are away, and they whether the host is.
static void jkCoop_MarkAway(uint32_t nowMs)
{
    if (!s_ready.active)
        return;
    if (!sithNet_isServer && nowMs - s_hostMs >= JK_COOP_HOST_GONE_MS && sithMulti_quitGameState != 2)
    {
        stdPlatform_Printf("OpenJKDF2: Leaving the game: no packets from the host for %d s between two missions.\n", JK_COOP_HOST_GONE_MS / 1000);
        sithMulti_quitGameState = 2;
        sithMulti_msecQuitGameTime = sithTime_g_msecGameTime;
    }
    int num = sithNet_isServer ? 32 : 1; // the host is player 0
    for (int i = sithNet_isServer ? 1 : 0; i < num; ++i)
    {
        if (!(s_ready.connectedMask & (1u << i)) || nowMs - s_aHeardMs[i] < JK_COOP_AWAY_MS)
            continue;
        s_ready.playerStages[i] = JK_COOP_STAGE_AWAY;
        if (!sithNet_isServer)
            s_ready.readyMask &= ~(1u << i);
        else if (nowMs - s_aHeardMs[i] >= JK_COOP_GONE_MS)
            s_ready.leftMask |= 1u << i; // until they're back (jkCoop_TakeReady)
    }
}

// Once a second while the party chooses the story's side. Every game knows when
// that ends, and the host ends it.
static void jkCoop_HurryVote(uint32_t nowMs)
{
    if (!s_vote.active || s_vote.resolved)
        return;
    if (sithNet_isServer)
    {
        int voters = s_vote.totalVoters;
        jkCoop_RecountVotes(); // without whoever has gone away
        if (s_vote.resolved || s_vote.totalVoters != voters)
            jkCoop_SendVotePacket(-1, 0, 0, s_vote.hostVote);
    }
    if (s_vote.endMs)
    {
        if ((int32_t)(nowMs - s_vote.endMs) >= 0)
            jkCoop_StoryVoteClose();
        return;
    }
    if (s_vote.lightVotes + s_vote.darkVotes == 0)
        return;
    for (int i = 0; i < 32; ++i)
    {
        uint8_t stage = s_ready.playerStages[i];
        if ((s_ready.connectedMask & (1u << i)) && stage != JK_COOP_STAGE_VOTE && stage != JK_COOP_STAGE_AWAY)
            return;
    }
    s_vote.endMs = nowMs + JK_COOP_VOTE_MS;
}

void jkCoop_PumpNetwork(void)
{
    // Who watches a match takes no part in what's between its levels, and its
    // feed waits for the next one.
    if (!jkCoop_IsActive() || jkCoop_IsWatching())
        return;

    uint32_t savedIn = sithMessage_g_inputstream;
    uint32_t savedOut = sithMessage_g_outputstream;
    sithMessage_g_inputstream |= 1u;
    sithMessage_g_outputstream |= 1u;

    // ProcessMessages owns the receive loop. stdComm_DoReceive drains the
    // queue without dispatch, losing ready, skip and vote packets.
    sithMessage_ProcessMessages();

    // Refresh peer communication timestamps while in intermission so peers
    // spending Force stars or watching cutscenes never time out.
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        if ((jkPlayer_playerInfos[i].flags & 1) != 0)
            jkPlayer_playerInfos[i].msecLastCommTime = sithTime_g_msecGameTime;
    }

    uint32_t nowMs = stdPlatform_GetTimeMsec();
    if (nowMs >= s_lastPumpKeepaliveMs + 1000u)
    {
        // This game itself stood still, on a phone that was locked or behind a
        // video: it has heard from nobody, whether the host is there or not.
        if (nowMs - s_lastPumpKeepaliveMs >= 5000u)
            s_hostMs = nowMs;
        s_lastPumpKeepaliveMs = nowMs;
        jkCoop_MarkAway(nowMs);
        jkCoop_HurryVote(nowMs);
        if (sithNet_isServer)
            jkCoop_SendReadyPacket(-1, 3);
        else if (sithNet_serverNetId)
        {
            jkCoop_SendReadyPacket(sithNet_serverNetId, 3);
            // The vote again too, or JK_COOP_VOTE_NONE to ask how it stands:
            // the host may not have been at the vote yet, or may be past it.
            if (s_vote.active && !s_vote.resolved && playerThingIdx >= 0 && playerThingIdx < 32)
                jkCoop_SendVotePacket(sithNet_serverNetId, 1, playerThingIdx, s_vote.localVote);
        }
    }

    sithMessage_g_inputstream = savedIn;
    sithMessage_g_outputstream = savedOut;
}

void jkCoop_SetIntermissionUiHooks(int (*fnReady)(int bIsHost, int bAfterVideo), int (*fnStoryVote)(void))
{
    s_fnUiIntermissionReady = fnReady;
    s_fnUiStoryVote = fnStoryVote;
}

void jkCoop_MissionDone(int episodeIdx)
{
    _memset(&s_ready, 0, sizeof(s_ready));
    s_ready.place = jkCoop_PlaceOf(episodeIdx, JK_COOP_STEP_MISSION_END);
    s_ready.hostPlace = s_ready.place;
}

void jkCoop_IntermissionBegin(int step, int stage)
{
    s_ready.active = 1;
    s_ready.released = 0;
    s_ready.place = s_ready.place / 4 * 4 + step;
    s_ready.readyMask = 0;
    jkCoop_CountParty();
    if (playerThingIdx >= 0 && playerThingIdx < 32)
        s_ready.playerStages[playerThingIdx] = (uint8_t)stage;
    for (int i = 0; i < 32; ++i)
        s_aHeardMs[i] = stdPlatform_GetTimeMsec();
    s_hostMs = stdPlatform_GetTimeMsec();
    if (jkCoop_IsActive())
    {
        if (sithNet_isServer)
            jkCoop_SendReadyPacket(-1, 0);
        else if (sithNet_serverNetId)
            jkCoop_SendReadyPacket(sithNet_serverNetId, 1);
    }
}

void jkCoop_IntermissionEnd(void)
{
    s_ready.active = 0;
    s_ready.released = 0;
    s_ready.readyMask = 0;
}

// The host's: everybody goes on now. Whoever isn't ready is on their own from
// here, or the host would have to wait for them again after the next video.
static void jkCoop_Release(void)
{
    s_ready.released = 1;
    s_ready.leftMask = s_ready.connectedMask & ~s_ready.readyMask;
}

void jkCoop_SetLocalReady(int bReady, int stage)
{
    int idx = (playerThingIdx >= 0 && playerThingIdx < 32) ? playerThingIdx : 0;
    s_ready.active = 1;
    jkCoop_CountParty();
    s_ready.playerStages[idx] = (uint8_t)stage;
    if (bReady)
        s_ready.readyMask |= (1u << idx);
    else
        s_ready.readyMask &= ~(1u << idx);

    if (sithNet_isServer)
    {
        if (jkCoop_AreAllPlayersReady())
            jkCoop_Release();
        jkCoop_SendReadyPacket(-1, 0);
    }
    else if (sithNet_serverNetId)
    {
        jkCoop_SendReadyPacket(sithNet_serverNetId, 1);
    }
}

int jkCoop_AreAllPlayersReady(void)
{
    uint32_t connected = s_ready.connectedMask ? s_ready.connectedMask : jkCoop_ComputeConnectedMask();
    return !(connected & ~s_ready.leftMask & ~s_ready.readyMask);
}

void jkCoop_DontWaitFor(int netId)
{
    int idx = sithPlayer_GetPlayerNum(netId);
    if (idx >= 0 && idx < 32)
        s_ready.leftMask |= 1u << idx;
}

int jkCoop_HasPartyGoneOn(void)
{
    return s_ready.active && !jkCoop_IsSameWay(s_ready.hostPlace, s_ready.place);
}

void jkCoop_GetReadyState(jkCoopReadyState* pOut)
{
    if (!pOut)
        return;
    *pOut = s_ready;
}

void jkCoop_HostReleaseBarrier(void)
{
    if (!sithNet_isServer)
        return;
    jkCoop_Release();
    jkCoop_SendReadyPacket(-1, 0);
}

int jkCoop_IsBarrierReleased(void)
{
    return s_ready.released != 0;
}

int jkCoop_IsBetweenMissions(void)
{
    return jkCoop_IsActive() && s_ready.active;
}

int jkCoop_SecondsUntil(uint32_t endMs, const char* pKey, char16_t* pOut, int num)
{
    int32_t leftMs = (int32_t)(endMs - stdPlatform_GetTimeMsec());
    int secs = leftMs > 0 ? (leftMs + 999) / 1000 : 0;
    jk_snwprintf(pOut, num, jkStrings_GetUniStringWithFallback(pKey), secs,
                 jkStrings_GetUniStringWithFallback(secs == 1 ? "GUIEXT_COOP_SECOND" : "GUIEXT_COOP_SECONDS"));
    return secs;
}

// Waits until everybody has let this player go on, for at most waitMs: the ready
// flags of all, or the host's word. Returns 0 if the game is over meanwhile.
static int jkCoop_WaitForBarrier(uint32_t waitMs)
{
    uint32_t startMs = stdPlatform_GetTimeMsec();
    while (!jkCoop_IsBarrierReleased())
    {
        jkCoop_PumpNetwork();
        if (!jkCoop_IsActive() || sithMulti_quitGameState == 2)
            return 0;
        if (sithNet_isServer && jkCoop_AreAllPlayersReady())
        {
            jkCoop_HostReleaseBarrier();
            break;
        }
        if (stdPlatform_GetTimeMsec() - startMs > waitMs)
            break;
        jkCoop_SleepMs(10);
    }
    return 1;
}

int jkCoop_RunIntermissionReady(int bAfterVideo)
{
    if (!jkCoop_IsActive())
        return 1;

    if (s_fnUiIntermissionReady && !Main_bHeadless)
    {
        // Whoever has come this far is ready: nobody has to say so (Antonio,
        // 2026-12-23). They see the others only if those take a while: not
        // the last one, who has just the host's word to wait for, and not a
        // party whose results have closed by themselves all at once.
        jkCoop_SetLocalReady(1, JK_COOP_STAGE_READY);
        if (!jkCoop_WaitForBarrier(bAfterVideo || jkCoop_AreAllPlayersReady() ? 1500 : 600))
            return 0;
        if (jkCoop_IsBarrierReleased())
            return 1;
        return s_fnUiIntermissionReady(sithNet_isServer ? 1 : 0, bAfterVideo) > 0;
    }

    // Headless / fallback network-pumped barrier
    jkCoop_SetLocalReady(1, JK_COOP_STAGE_READY);
    // Let the host force-release first and allow time for delivery.
    if (!jkCoop_WaitForBarrier(sithNet_isServer ? 15000u : 20000u))
        return 0;
    if (sithNet_isServer && !jkCoop_IsBarrierReleased())
        jkCoop_HostReleaseBarrier();
    // A timeout can force a host release, never a unilateral client advance.
    return jkCoop_IsBarrierReleased();
}

static void jkCoop_RecountVotes(void)
{
    int light = 0;
    int dark = 0;
    int total = 0;
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;

    for (uint32_t i = 0; i < limit; ++i)
    {
        if ((i == 0 && jkGuiNetHost_bIsDedicated) || !(jkPlayer_playerInfos[i].flags & 1))
        {
            s_vote.playerVotes[i] = JK_COOP_VOTE_NONE;
            continue;
        }
        // Nobody waits for a vote of somebody who has been away for a while.
        // Who is only behind will still come to it.
        if ((s_ready.leftMask & (1u << i)) && s_ready.playerStages[i] == JK_COOP_STAGE_AWAY && s_vote.playerVotes[i] == JK_COOP_VOTE_NONE)
            continue;
        ++total;
        if (s_vote.playerVotes[i] == JK_COOP_VOTE_LIGHT)
            ++light;
        else if (s_vote.playerVotes[i] == JK_COOP_VOTE_DARK)
            ++dark;
    }
    if (total <= 0)
        total = 1;

    s_vote.lightVotes = light;
    s_vote.darkVotes = dark;
    s_vote.totalVoters = total;
    s_vote.hostVote = (int)s_vote.playerVotes[0];
    s_vote.winner = jkCoop_StoryVoteResolve(light, dark, s_vote.hostVote);
    if (light + dark >= total)
        s_vote.resolved = 1;
}

void jkCoop_NotifyPlayerCountChanged(void)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;
    // A departing player may be the last one the party was waiting for.
    // Clear their participation before the slot can be reused.
    if (s_ready.active && !s_ready.released)
    {
        s_ready.connectedMask = jkCoop_ComputeConnectedMask();
        s_ready.readyMask &= s_ready.connectedMask;
        for (unsigned i = 0; i < 32; ++i)
            if (!(s_ready.connectedMask & (1u << i)))
                s_ready.playerStages[i] = JK_COOP_STAGE_NONE;
        if (jkCoop_AreAllPlayersReady())
            jkCoop_Release();
        jkCoop_SendReadyPacket(-1, 0);
    }
    if (s_vote.active && !s_vote.resolved)
    {
        jkCoop_RecountVotes();
        jkCoop_SendVotePacket(-1, 0, 0, s_vote.hostVote);
    }
}

void jkCoop_StoryVoteBegin(void)
{
    _memset(&s_vote, 0, sizeof(s_vote));
    s_vote.active = 1;
    s_vote.totalVoters = jkCoop_GetActivePlayerCount();
    s_vote.winner = JK_COOP_VOTE_LIGHT;
}

void jkCoop_StoryVoteCast(int playerIdx, int choice)
{
    if (!s_vote.active || s_vote.resolved || playerIdx < 0 || playerIdx >= JKPLAYER_NUM_INFOS ||
        (uint32_t)playerIdx >= jkPlayer_maxPlayers || !(jkPlayer_playerInfos[playerIdx].flags & 1) ||
        (playerIdx == 0 && jkGuiNetHost_bIsDedicated))
        return;
    if (choice != JK_COOP_VOTE_LIGHT && choice != JK_COOP_VOTE_DARK)
        return;

    s_vote.playerVotes[playerIdx] = (uint8_t)choice;
    if (playerIdx == playerThingIdx)
        s_vote.localVote = choice;
    jkCoop_RecountVotes();

    if (jkCoop_IsActive() && sithNet_isServer)
        jkCoop_SendVotePacket(-1, 0, playerIdx, choice);
}

void jkCoop_StoryVoteSubmitLocal(int choice)
{
    int idx = (playerThingIdx >= 0 && playerThingIdx < 32) ? playerThingIdx : 0;
    if (choice != JK_COOP_VOTE_LIGHT && choice != JK_COOP_VOTE_DARK)
        return;

    if (!s_vote.active || s_vote.resolved)
        return;
    s_vote.localVote = choice;
    s_vote.playerVotes[idx] = (uint8_t)choice;

    if (!jkCoop_IsActive() || sithNet_isServer)
    {
        jkCoop_StoryVoteCast(idx, choice);
    }
    else if (sithNet_serverNetId)
    {
        jkCoop_SendVotePacket(sithNet_serverNetId, 1, idx, choice);
    }
}

// The host needn't wait for somebody who doesn't vote.
void jkCoop_StoryVoteClose(void)
{
    if (!s_vote.active || s_vote.resolved || !sithNet_isServer)
        return;
    jkCoop_RecountVotes();
    s_vote.resolved = 1;
    if (jkCoop_IsActive())
        jkCoop_SendVotePacket(-1, 0, 0, s_vote.hostVote);
}

int jkCoop_StoryVoteResolve(int lightVotes, int darkVotes, int hostVote)
{
    if (lightVotes > darkVotes)
        return JK_COOP_VOTE_LIGHT;
    if (darkVotes > lightVotes)
        return JK_COOP_VOTE_DARK;
    // Tie: host breaks ties (default Light if host abstained)
    return (hostVote == JK_COOP_VOTE_DARK) ? JK_COOP_VOTE_DARK : JK_COOP_VOTE_LIGHT;
}

void jkCoop_GetVoteState(jkCoopVoteState* pOut)
{
    if (!pOut)
        return;
    *pOut = s_vote;
}

int jkCoop_RunStoryVote(void)
{
    jkCoop_StoryVoteBegin();
    if (s_fnUiStoryVote && !Main_bHeadless)
    {
        int result = s_fnUiStoryVote();
        s_vote.active = 0;
        return result;
    }

    // Headless / fallback: submit Light vote and pump until resolved
    jkCoop_StoryVoteSubmitLocal(JK_COOP_VOTE_LIGHT);
    uint32_t startMs = stdPlatform_GetTimeMsec();
    while (!s_vote.resolved)
    {
        jkCoop_PumpNetwork();
        if (!jkCoop_IsActive() || sithMulti_quitGameState == 2)
        {
            s_vote.active = 0;
            return JK_COOP_VOTE_NONE;
        }
        if (stdPlatform_GetTimeMsec() - startMs > (sithNet_isServer ? 10000u : 15000u))
        {
            if (sithNet_isServer)
            {
                s_vote.resolved = 1;
                jkCoop_SendVotePacket(-1, 0, 0, s_vote.hostVote);
            }
            break;
        }
        jkCoop_SleepMs(10);
    }
    s_vote.active = 0;
    return s_vote.resolved ? s_vote.winner : JK_COOP_VOTE_NONE;
}

// ---------------------------------------------------------------------------
// DSS packet processing

static int jkCoop_ProcessConfig(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < (intptr_t)JK_COOP_META_WIRE_SIZE)
        return 0;

    uint8_t meta[JK_COOP_META_WIRE_SIZE];
    for (size_t i = 0; i < JK_COOP_META_WIRE_SIZE; ++i)
        meta[i] = NETMSG_POPU8();

    jkCoopSessionConfig cfg;
    if (!jkCoop_DecodeMeta(meta, sizeof(meta), &cfg))
        return 0;

    jkCoop_ApplySessionConfig(&cfg);
    return 1;
}

static int jkCoop_ProcessSharedInv(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 9)
        return 0;

    int16_t binIdx = NETMSG_POPS16();
    uint8_t flags = NETMSG_POPU8();
    int16_t bAvail = NETMSG_POPS16();
    flex32_t amt = NETMSG_POPF32();

    if (binIdx < 0 || binIdx >= SITHBIN_NUMBINS)
        return 0;

    if (!jkCoop_IsSharedQuestBin(binIdx))
        return 0;

    // When a client picks up a shared quest item/key (pow_key*.cog runs on taker),
    // host mirrors it across all players and re-broadcasts to all peers.
    if (sithNet_isServer && pMsg->netMsg.idx != 0 && pMsg->netMsg.idx != (uint32_t)stdComm_dplayIdSelf)
        jkCoop_SyncSharedInv(binIdx, (flex_t)amt, (int)flags, (int)bAvail, -1);
    else
        jkCoop_ApplySharedBinLocally(binIdx, (flex_t)amt, (int)flags, (int)bAvail);
    return 1;
}

static int jkCoop_ProcessGoal(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 11)
        return 0;

    int16_t goalIdx = NETMSG_POPS16();
    uint32_t flags = NETMSG_POPU32();
    uint8_t bClear = NETMSG_POPU8();
    int32_t newVal = NETMSG_POPS32();
    (void)flags;
    (void)bClear;

    int binIdx = SITHBIN_GOAL00 + (int)goalIdx;
    if (goalIdx < 0 || !jkCoop_IsSharedQuestBin(binIdx))
        return 0;

    jkCoop_ApplySharedBinLocally(binIdx, (flex_t)newVal, JK_COOP_INV_FLAG_SET_AMT, -1);
    return 1;
}

static int jkCoop_ProcessCheckpoint(SithMessage* pMsg, int fromSave)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 1)
        return 0;

    uint8_t subOp = NETMSG_POPU8();
    if (subOp == JK_COOP_CHECKPOINT_SYNC && (fromSave || !sithNet_isServer))
    {
        if (NETMSG_IN_LEFT(pMsg) < (intptr_t)(4 + sizeof(rdVector3) * 2 + 4))
            return 0;
        int32_t secIdx = NETMSG_POPS32();
        rdVector3 pos = NETMSG_POPVEC3();
        rdVector3 pyr = NETMSG_POPVEC3();
        uint32_t seq = NETMSG_POPU32();
        jkCoop_KeepOldCheckpoint(secIdx);
        s_checkpoint.valid = 1;
        s_checkpoint.sectorIdx = secIdx;
        s_checkpoint.pos = pos;
        s_checkpoint.pyr = pyr;
        s_checkpoint.seq = seq;
        return 1;
    }
    else if (subOp == JK_COOP_CHECKPOINT_WARP && sithNet_isServer && !fromSave)
    {
        if (NETMSG_IN_LEFT(pMsg) < 4)
            return 0;
        (void)NETMSG_POPS32();
        SithThing* pAnchor = jkCoop_GetAnyLivingPlayerThing();
        if (pAnchor && pAnchor->sector)
        {
            rdVector3 pyr;
            rdMatrix_ExtractAngles34(&pAnchor->orient, &pyr);
            NETMSG_START;
            NETMSG_PUSHU8(JK_COOP_CHECKPOINT_WARP_TO);
            NETMSG_PUSHS32(pAnchor->sector->id);
            NETMSG_PUSHVEC3(pAnchor->position);
            NETMSG_PUSHVEC3(pyr);
            NETMSG_END(DSS_COOP_CHECKPOINT);
            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, (int)pMsg->netMsg.idx, 1, 1);
        }
        return 1;
    }
    else if (subOp == JK_COOP_CHECKPOINT_WARP_TO && !sithNet_isServer)
    {
        if (NETMSG_IN_LEFT(pMsg) < (intptr_t)(4 + sizeof(rdVector3) * 2))
            return 0;
        int32_t secIdx = NETMSG_POPS32();
        rdVector3 pos = NETMSG_POPVEC3();
        rdVector3 pyr = NETMSG_POPVEC3();
        SithSector* pSec = sithSector_GetPtrFromIdx(secIdx);
        if (pSec && sithPlayer_g_pLocalPlayerThing)
        {
            rdVector3 beside = pos;
            jkCoop_PickSpotAround(sithPlayer_g_pLocalPlayerThing, pSec, &pos, 0, &beside, &pSec);
            jkCoop_TeleportLocalPlayerTo(pSec, &beside, &pyr);
        }
        return 1;
    }
    else if (subOp == JK_COOP_CHECKPOINT_FIGHTS && !sithNet_isServer)
    {
        if (NETMSG_IN_LEFT(pMsg) < 4)
            return 0;
        jkCoopEntry_SetFights(NETMSG_POPU32());
        return 1;
    }
    return 0;
}

static int jkCoop_ProcessCutscene(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 1)
        return 0;

    uint8_t op = NETMSG_POPU8();
    switch (op)
    {
        case JK_COOP_CUT_CAMERA_FOCUS:
        {
            if (NETMSG_IN_LEFT(pMsg) < 9)
                return 0;
            int32_t camIdx = NETMSG_POPS32();
            int32_t guid = NETMSG_POPS32();
            uint8_t bIsHostPlayer = NETMSG_POPU8();
            if (camIdx < 0 || camIdx >= 7)
                return 0;
            if (jkCoop_IsWatching())
            {
                // Their camera is on whom they follow (sithControl.c), but for
                // a scene: both games run theirs through the first camera.
                if (camIdx == 0)
                    jkCoop_SetSceneFocus(bIsHostPlayer ? NULL : sithThing_GetGuidThing(guid));
                return 1;
            }
            SithThing* pFocus = bIsHostPlayer
                ? sithPlayer_g_pLocalPlayerThing
                : (guid >= 0 ? sithThing_GetGuidThing(guid) : NULL);
            if (!pFocus) // not in this game (yet): keep what the camera follows
                return 0;
            sithCamera_SetCameraFocus(&sithCamera_g_aCameras[camIdx], pFocus, NULL);
            return 1;
        }
        case JK_COOP_CUT_CURRENT_CAMERA:
        {
            if (NETMSG_IN_LEFT(pMsg) < 4)
                return 0;
            int32_t camIdx = NETMSG_POPS32();
            if (camIdx < 0 || camIdx >= 7)
                return 0;
            if (jkCoop_IsWatching())
            {
                if (camIdx != 0)
                    s_sceneFocusGuid = -1;
                return 1;
            }
            sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[camIdx]);
            if (camIdx == 0 && sithCamera_g_aCameras[0].pPrimaryFocusThing == sithPlayer_g_pLocalPlayerThing)
                jkCoop_GiveOwnView(); // a scene's end
            return 1;
        }
        case JK_COOP_CUT_OPENING_OVER:
            jkCoopStart_SceneOver();
            return 1;
        case JK_COOP_CUT_ACTOR_LOCK:
        {
            if (NETMSG_IN_LEFT(pMsg) < 5)
                return 0;
            uint32_t lockFlags = NETMSG_POPU32();
            uint8_t bClear = NETMSG_POPU8();
            if (!jkCoop_IsWatching())
                jkCoop_ApplyActorLockFlagsLocally(lockFlags, bClear != 0);
            return 1;
        }
        case JK_COOP_CUT_PARTY_TELEPORT:
        {
            if (NETMSG_IN_LEFT(pMsg) < (intptr_t)(4 + sizeof(rdVector3) * 2))
                return 0;
            int32_t secIdx = NETMSG_POPS32();
            rdVector3 pos = NETMSG_POPVEC3();
            rdVector3 pyr = NETMSG_POPVEC3();
            SithSector* pSec = sithSector_GetPtrFromIdx(secIdx);
            if (pSec && !jkCoop_IsWatching())
            {
                rdVector3 safePos = pos;
                SithSector* pSafeSec = pSec;
                if (sithPlayer_g_pLocalPlayerThing)
                    jkCoop_PickSpotAround(sithPlayer_g_pLocalPlayerThing, pSec, &pos, 0, &safePos, &pSafeSec);
                jkCoop_TeleportLocalPlayerTo(pSafeSec, &safePos, &pyr);
            }
            return 1;
        }
        case JK_COOP_CUT_MOTS_BEGIN:
        case JK_COOP_CUT_MOTS_END:
        {
            if (NETMSG_IN_LEFT(pMsg) < 1)
                return 0;
            (void)NETMSG_POPU8();
            // Apply/clear cutscene control lock on client for MotS in-engine cutscenes
            if (!jkCoop_IsWatching())
                jkCoop_ApplyActorLockFlagsLocally(SITH_AF_IMMOBILE | SITH_AF_CONTROLSDISABLED, op == JK_COOP_CUT_MOTS_END);
            return 1;
        }
        default:
            return 0;
    }
}

static int jkCoop_ProcessLevelVerb(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 1)
        return 0;

    uint8_t op = NETMSG_POPU8();
    if (op == JK_COOP_VERB_ROTATE_PIVOT)
        return sithDSSThing_ProcessPivot(pMsg);
    if (op == JK_COOP_VERB_SET_OFF)
        return jkCoop_TakeSetOff(pMsg);
    if (op == JK_COOP_VERB_WEIGHT)
        return jkCoop_TakeWeight(pMsg);
    if (op == JK_COOP_VERB_SET_GRAVITY)
    {
        if (NETMSG_IN_LEFT(pMsg) < 4)
            return 0;
        flex32_t g = NETMSG_POPF32();
        if (sithWorld_g_pCurrentWorld)
            sithWorld_g_pCurrentWorld->gravity = (flex_t)g;
        return 1;
    }
    if (op == JK_COOP_VERB_ANIM_SYNC)
    {
        if (NETMSG_IN_LEFT(pMsg) < 1)
            return 0;
        if (NETMSG_POPU8())
            sithSurface_CoopSyncBegin();
        else
            sithSurface_CoopSyncEnd();
        return 1;
    }
    if (op == JK_COOP_VERB_LAID_BY)
    {
        if (NETMSG_IN_LEFT(pMsg) < 8)
            return 0;
        SithThing* pMine = sithThing_GetGuidThing(NETMSG_POPS32());
        SithThing* pOwner = sithThing_GetGuidThing(NETMSG_POPS32());
        if (!pMine || !pOwner || pMine == pOwner)
            return 0;
        pMine->pParent = pOwner;
        pMine->parentSignature = pOwner->signature;
        return 1;
    }
    if (op == JK_COOP_VERB_PARSE_ARG)
    {
        if (NETMSG_IN_LEFT(pMsg) < 6)
            return 0;
        int32_t guid = NETMSG_POPS32();
        uint16_t len = NETMSG_POPU16();
        if (len == 0 || len > 256 || NETMSG_IN_LEFT(pMsg) < (intptr_t)len)
            return 0;
        char argBuf[257];
        NETMSG_POPSTR(argBuf, len);
        argBuf[len - 1] = '\0';
        SithThing* pThing = sithThing_GetGuidThing(guid);
        if (!pThing)
            return 0;
        _strncpy(std_g_genBuffer, argBuf, 0x3FFu);
        std_g_genBuffer[1023] = 0;
        stdConffile_ReadArgsFromStr(std_g_genBuffer);
        for (int i = 0; i < stdConffile_g_entry.numArgs; ++i)
            sithThing_ParseArg(&stdConffile_g_entry.aArgs[i], pThing);
        return 1;
    }

    if (NETMSG_IN_LEFT(pMsg) < (intptr_t)(4 + 4 + 4 + 4 + 4 + sizeof(rdVector3)))
        return 0;

    int32_t targetId = NETMSG_POPS32();
    int32_t i0 = NETMSG_POPS32();
    int32_t i1 = NETMSG_POPS32();
    flex32_t f0 = NETMSG_POPF32();
    flex32_t f1 = NETMSG_POPF32();
    rdVector3 vec = NETMSG_POPVEC3();

    if (op == JK_COOP_VERB_SURFACE_ANIM || op == JK_COOP_VERB_SLIDE_WALL)
    {
        if (!sithWorld_g_pCurrentWorld || targetId < 0 || targetId >= (int32_t)sithWorld_g_pCurrentWorld->numSurfaces)
            return 0;
        SithSurface* pSurf = &sithWorld_g_pCurrentWorld->surfaces[targetId];
        // Under the host's number for it, which its stop names.
        if (op == JK_COOP_VERB_SURFACE_ANIM)
            sithSurface_CoopNumber(sithSurface_SurfaceAnim(pSurf, (flex_t)f0, (uint16_t)i0), i1);
        else
            sithSurface_CoopNumber(sithSurface_SlideWall(pSurf, &vec), i1);
        return 1;
    }

    SithThing* pThing = sithThing_GetGuidThing(targetId);
    if (!pThing)
        return 0;

    switch (op)
    {
        case JK_COOP_VERB_JUMP_TO_FRAME:
            if (pThing->moveType == SITH_MT_PATH && i0 >= 0 && i0 < pThing->trackParams.loadedFrames && pThing->trackParams.aFrames)
            {
                SithSector* pSec = (i1 >= 0) ? sithSector_GetPtrFromIdx(i1) : pThing->sector;
                if (pThing->sector && pSec && pSec != pThing->sector)
                    sithThing_ExitSector(pThing);
                if (pThing->attach_flags)
                    sithThing_DetachThing(pThing);
                rdMatrix_BuildRotate34(&pThing->orient, &pThing->trackParams.aFrames[i0].rot);
                rdVector_Copy3(&pThing->position, &pThing->trackParams.aFrames[i0].pos);
                if (!pThing->sector && pSec)
                    sithThing_EnterSector(pThing, pSec, 1, 0);
            }
            return 1;
        case JK_COOP_VERB_ROTATE:
            if (pThing->moveType == SITH_MT_PATH)
                sithTrackThing_Rotate(pThing, &vec);
            return 1;
        case JK_COOP_VERB_PATH_PAUSE:
            if (pThing->moveType == SITH_MT_PATH)
                sithTrackThing_PathMovePause(pThing);
            return 1;
        case JK_COOP_VERB_PATH_RESUME:
            if (pThing->moveType == SITH_MT_PATH)
                sithTrackThing_PathMoveResume(pThing);
            return 1;
        case JK_COOP_VERB_CLEAR_PHYS_FLAGS:
            if (pThing->moveType == SITH_MT_PHYSICS)
                pThing->physicsParams.flags &= ~(uint32_t)i0;
            return 1;
        case JK_COOP_VERB_THING_LIGHT:
            if (i0 == 1)
            {
                if (vec.x != (flex_t)0.0)
                    pThing->light = vec.x;
                sithSurface_SetThingLight(pThing, (flex_t)f0, (flex_t)f1, 1);
            }
            else if (f1 == 0.0f)
            {
                pThing->light = (flex_t)f0;
#ifndef TARGET_RETRO_HOMEBREW
                pThing->bExplicitThingLight = 1;
#endif
                if (f0 > 0.0f)
                    pThing->flags |= SITH_TF_EMITLIGHT;
                else
                    pThing->flags &= ~SITH_TF_EMITLIGHT;
            }
            else
            {
                sithSurface_SetThingLight(pThing, (flex_t)f0, (flex_t)f1, 0);
            }
            return 1;
        case JK_COOP_VERB_AMPUTATE_JOINT:
            if (pThing->pPuppetClass && i0 >= 0 && i0 < 10)
            {
                int jointIdx = pThing->pPuppetClass->aJoints[i0];
                if (jointIdx >= 0 && pThing->renderData.model3 &&
                    pThing->renderData.paJointAmputationFlags &&
                    (uint32_t)jointIdx < pThing->renderData.model3->numHNodes)
                {
                    pThing->renderData.paJointAmputationFlags[jointIdx] = 1;
                }
            }
            return 1;
        case JK_COOP_VERB_BUBBLE:
#ifdef JKM_DSS
            if (Main_bMotsCompat)
            {
                if (i0)
                    jkEpisode_CreateBubble(pThing, (flex_t)f0, (uint32_t)i1);
                else
                    jkEpisode_DestroyBubble(pThing);
            }
#endif
            return 1;
        default:
            return 0;
    }
}

// How far a player of this host is, and whether they're ready for what's next.
static int jkCoop_TakeReady(int playerIdx, uint8_t subOp, uint8_t stage, int place, int bReady)
{
    uint32_t bit = 1u << playerIdx;
    uint32_t readyMask = s_ready.readyMask;
    int bNews = subOp == 1 || s_ready.playerStages[playerIdx] != stage;

    s_aHeardMs[playerIdx] = stdPlatform_GetTimeMsec();
    // A heartbeat can be older than the Ready that came before it.
    if (subOp == 3 && place == s_ready.place && !bReady && (readyMask & bit))
        return 1;
    s_ready.playerStages[playerIdx] = stage;
    // One who is ready at another step isn't for this one. The heartbeats say it
    // again until the host is there too.
    if (place == s_ready.place)
    {
        s_ready.leftMask &= ~bit;
        readyMask = bReady ? readyMask | bit : readyMask & ~bit;
    }
    if (readyMask != s_ready.readyMask)
        bNews = 1;
    s_ready.readyMask = readyMask;
    s_ready.connectedMask = jkCoop_ComputeConnectedMask();
    if (!s_ready.released && jkCoop_AreAllPlayersReady())
    {
        jkCoop_Release();
        bNews = 1;
    }
    if (bNews)
        jkCoop_SendReadyPacket(-1, 0);
    return 1;
}

static int jkCoop_ProcessReady(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 16)
        return 0;

    uint8_t subOp = NETMSG_POPU8();
    uint8_t pIdx = NETMSG_POPU8();
    uint8_t stage = NETMSG_POPU8();
    uint8_t released = NETMSG_POPU8();
    int place = NETMSG_POPS32();
    uint32_t readyMask = NETMSG_POPU32();
    uint32_t connectedMask = NETMSG_POPU32();

    if (sithNet_isServer)
    {
        if (subOp != 1 && subOp != 3)
            return 0;
        if (!s_ready.active)
        {
            // The host is playing the next mission already (it doesn't have to
            // wait for everybody), so nothing holds up a player who's still
            // between the two. Unless this player was the quicker one to leave
            // the last mission: then the host is there in a moment.
            if (!s_endLevelAccepted)
                jkCoop_SendReleaseTo((int)pMsg->netMsg.idx);
            return 1;
        }
        if (pIdx >= JKPLAYER_NUM_INFOS || pIdx >= jkPlayer_maxPlayers ||
            !(jkPlayer_playerInfos[pIdx].flags & 1) ||
            jkPlayer_playerInfos[pIdx].playerNetId != (uint32_t)pMsg->netMsg.idx)
            return 0;
        return jkCoop_TakeReady(pIdx, subOp, stage, place, (readyMask >> pIdx) & 1);
    }

    if (pMsg->netMsg.idx != sithNet_serverNetId)
        return 0;
    if (!s_ready.active)
        return 1;
    s_aHeardMs[0] = stdPlatform_GetTimeMsec();

    // What this player does and whether they're ready is their own word: the
    // host's may be older.
    uint32_t own = playerThingIdx >= 0 && playerThingIdx < 32 ? 1u << playerThingIdx : 0;
    uint32_t num = NETMSG_IN_LEFT(pMsg) > 0 ? NETMSG_POPU8() : 0;
    for (uint32_t i = 0; i < num && i < 32 && NETMSG_IN_LEFT(pMsg) > 0; ++i)
    {
        uint8_t theirs = NETMSG_POPU8();
        if (!(own & (1u << i)))
            s_ready.playerStages[i] = theirs;
    }
    s_ready.hostPlace = place;
    s_ready.connectedMask = connectedMask;
    if (place == s_ready.place)
    {
        s_ready.readyMask = (readyMask & ~own) | (s_ready.readyMask & own);
        if (released)
            s_ready.released = 1;
    }
    else if (place > s_ready.place || !jkCoop_IsSameWay(place, s_ready.place))
        s_ready.released = 1; // the host has gone on
    else
        s_ready.readyMask &= own; // the host isn't here yet, and counts nobody
    return 1;
}

static int jkCoop_ProcessVote(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 9)
        return 0;

    uint8_t subOp = NETMSG_POPU8();
    uint8_t pIdx = NETMSG_POPU8();
    uint8_t choice = NETMSG_POPU8();
    uint8_t resolved = NETMSG_POPU8();
    uint8_t winner = NETMSG_POPU8();
    uint8_t lightVotes = NETMSG_POPU8();
    uint8_t darkVotes = NETMSG_POPU8();
    uint8_t totalVoters = NETMSG_POPU8();
    uint8_t hostVote = NETMSG_POPU8();

    if (sithNet_isServer && subOp == 1)
    {
        // Decided without this player, who came to the vote later: say how it went.
        if (!s_vote.active)
        {
            if (s_vote.resolved)
                jkCoop_SendVotePacket((int)pMsg->netMsg.idx, 0, 0, s_vote.hostVote);
            return 1;
        }
        if (pIdx >= JKPLAYER_NUM_INFOS || pIdx >= jkPlayer_maxPlayers ||
            jkPlayer_playerInfos[pIdx].playerNetId != (uint32_t)pMsg->netMsg.idx)
            return 0;
        if (choice == JK_COOP_VOTE_NONE || choice == s_vote.playerVotes[pIdx])
            jkCoop_SendVotePacket((int)pMsg->netMsg.idx, 0, 0, s_vote.hostVote);
        else
            jkCoop_StoryVoteCast((int)pIdx, (int)choice);
        return 1;
    }

    if (!sithNet_isServer && subOp == 0)
    {
        if (!s_vote.active || s_vote.resolved || pMsg->netMsg.idx != sithNet_serverNetId)
            return 0;
        if (winner != JK_COOP_VOTE_LIGHT && winner != JK_COOP_VOTE_DARK)
            return 0;
        if (pIdx < 32 && (choice == JK_COOP_VOTE_LIGHT || choice == JK_COOP_VOTE_DARK))
            s_vote.playerVotes[pIdx] = choice;
        s_vote.lightVotes = lightVotes;
        s_vote.darkVotes = darkVotes;
        s_vote.totalVoters = totalVoters;
        s_vote.hostVote = hostVote;
        s_vote.winner = winner;
        s_vote.resolved = resolved != 0;
        return 1;
    }
    return 1;
}

// Who may send what. The host owns the campaign's state: a joiner takes it from
// the host alone, and the host from nobody. Only quest items, warp requests
// (CHECKPOINT), what their powers do to enemies, the mines they step on and what
// they see also go from a joiner to the host. READY and VOTE check their senders
// themselves.
static int jkCoop_SenderAllowed(const SithMessage* pMsg)
{
    int isFromHost = !sithNet_isServer && (int)pMsg->netMsg.idx == (int)sithNet_serverNetId;

    switch (pMsg->netMsg.cogMsgId)
    {
        case DSS_COOP_LEVEL_VERB:
            return isFromHost || (sithNet_isServer && pMsg->netMsg.msg_size > 0
                                  && *(const uint8_t*)pMsg->pktData == JK_COOP_VERB_SET_OFF);
        case DSS_COOP_CONFIG:
        case DSS_COOP_GOAL:
        case DSS_COOP_CUTSCENE:
        case DSS_COOP_SHOW:
        case DSS_COOP_WEAPONS:
        case DSS_COOP_FOES:
            return isFromHost;
        case DSS_COOP_HOLDS:
        case DSS_COOP_SKILL_TARGET:
        case DSS_COOP_SEEN:
            return sithNet_isServer;
        case DSS_COOP_SHARED_INV:
        case DSS_COOP_CHECKPOINT:
        case DSS_COOP_PLAYER_VERB:
            return sithNet_isServer || isFromHost;
        default:
            return 1;
    }
}

// The records written by jkCoop_SaveState have no network sender. Decode
// only those three records, without allowing live packets to impersonate a save.
int jkCoop_RestoreRecord(SithMessage* pMsg)
{
    if (!pMsg || pMsg->netMsg.idx || !jkCoop_IsActive() || !sithNet_isServer)
        return 0;
    switch (pMsg->netMsg.cogMsgId)
    {
        case DSS_COOP_CONFIG:       return jkCoop_ProcessConfig(pMsg);
        case DSS_COOP_SHARED_INV:   return jkCoop_ProcessSharedInv(pMsg);
        case DSS_COOP_CHECKPOINT:   return jkCoop_ProcessCheckpoint(pMsg, 1);
        default:                    return 0;
    }
}

int jkCoop_ProcessMessage(SithMessage* pMsg)
{
    if (!pMsg || !jkCoop_SenderAllowed(pMsg))
        return 0;

    switch (pMsg->netMsg.cogMsgId)
    {
        case DSS_COOP_CONFIG:       return jkCoop_ProcessConfig(pMsg);
        case DSS_COOP_SHARED_INV:   return jkCoop_ProcessSharedInv(pMsg);
        case DSS_COOP_GOAL:         return jkCoop_ProcessGoal(pMsg);
        case DSS_COOP_CHECKPOINT:   return jkCoop_ProcessCheckpoint(pMsg, 0);
        case DSS_COOP_CUTSCENE:     return jkCoop_ProcessCutscene(pMsg);
        case DSS_COOP_LEVEL_VERB:   return jkCoop_ProcessLevelVerb(pMsg);
        case DSS_COOP_READY:        return jkCoop_ProcessReady(pMsg);
        case DSS_COOP_VOTE:         return jkCoop_ProcessVote(pMsg);
        case DSS_COOP_SHOW:         return jkCoopShow_Process(pMsg);
        case DSS_COOP_PLAYER_VERB:
        case DSS_COOP_HOLDS:
        case DSS_COOP_SKILL_TARGET: return jkCoopVerbs_Process(pMsg);
        case DSS_COOP_WEAPONS:      return jkCoopLoadout_ProcessWeapons(pMsg);
        case DSS_COOP_SEEN:         return jkCoopAlert_Process(pMsg);
        case DSS_COOP_FOES:         return jkCoopFoes_Process(pMsg);
        default:                    return 0;
    }
}

void jkCoop_SaveState(void)
{
    if (!jkCoop_IsActive())
        return;

    // Called during sithGamesave_SaveCurrentWorld(4) when outputstream == 4
    jkCoop_SendSessionConfig(0);
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (!jkCoop_IsSharedQuestBin(i) || !s_sharedBins[i].valid)
            continue;
        NETMSG_START;
        NETMSG_PUSHS16((int16_t)i);
        NETMSG_PUSHU8((uint8_t)(JK_COOP_INV_FLAG_SET_AMT | JK_COOP_INV_FLAG_SET_AVAIL));
        NETMSG_PUSHS16((int16_t)s_sharedBins[i].available);
        NETMSG_PUSHF32(s_sharedBins[i].amount);
        NETMSG_END(DSS_COOP_SHARED_INV);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, 0, 4, 1);
    }
    if (s_checkpoint.valid)
    {
        NETMSG_START;
        NETMSG_PUSHU8(0);
        NETMSG_PUSHS32(s_checkpoint.sectorIdx);
        NETMSG_PUSHVEC3(s_checkpoint.pos);
        NETMSG_PUSHVEC3(s_checkpoint.pyr);
        NETMSG_PUSHU32(s_checkpoint.seq);
        NETMSG_END(DSS_COOP_CHECKPOINT);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, 0, 4, 1);
    }
}
