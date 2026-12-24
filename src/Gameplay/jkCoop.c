#include "jkCoop.h"

#include "Devices/sithComm.h"
#include "Devices/sithConsole.h"
#include "Dss/jkDSS.h"
#include "Dss/sithMulti.h"
#include "Dss/sithDSS.h"
#include "Dss/sithDSSThing.h"
#include "Engine/sithCamera.h"
#include "Engine/sithCollision.h"
#include "Engine/sithPhysics.h"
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
#include "Main/Main.h"
#include "Win95/stdComm.h"
#include "World/jkPlayer.h"
#include "World/sithSector.h"
#include "World/sithSoundClass.h"
#include "World/sithSurface.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithWeapon.h"
#include "World/sithWorld.h"
#include "Cog/sithCog.h"
#include "stdPlatform.h"
#include "jk.h"

#include <ctype.h>
#include <math.h>
#include <string.h>
#ifdef SDL2_RENDER
#include "SDL2_helper.h"
#elif defined(_WIN32)
#include <windows.h>
#elif defined(PLATFORM_POSIX)
#include <unistd.h>
#endif

static void jkCoop_SleepMs(uint32_t ms)
{
#ifdef SDL2_RENDER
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
#define JK_COOP_INV_FLAG_BASELINE   (0x80)

#define JK_COOP_ACTOR_LOCK_MASK \
    (SITH_AF_IMMOBILE | SITH_AF_CONTROLSDISABLED | SITH_AF_NOIDLECAMERA | SITH_AF_FREEZE_MOVEMENT)

#define JK_COOP_WIPE_DELAY_MS       (2500u)
#define JK_COOP_CHECKPOINT_MIN_MS   (5000u)
#define JK_COOP_CHECKPOINT_PROOF_MS (2500u)
#define JK_COOP_CHECKPOINT_MAX_OLD  (8)
#define JK_COOP_DEADLY_ROOM_MS      (15000u)
#define JK_COOP_DEADLY_ROOM_MAX     (16)

typedef struct jkCoopSharedBinEntry
{
    uint8_t valid;
    uint8_t available;
    flex32_t amount;
} jkCoopSharedBinEntry;

typedef struct jkCoopLoadoutSnapshot
{
    int valid;
    int32_t curWeaponID;
    int32_t curItemID;
    int32_t curPower;
    SithInventoryItem items[SITHBIN_NUMBINS];
} jkCoopLoadoutSnapshot;

static jkCoopSessionConfig s_cfg;
static int s_cfgInitialized = 0;

static int s_useCampaignDefaultSkin = 1;
static char s_selectedSkinModel[32] = "ky.3do";
static char s_selectedSkinSnd[32] = "ky.snd";

static jkCoopCheckpoint s_checkpoint;
static uint32_t s_lastAutoCheckpointMs = 0;
// The place that becomes the next checkpoint once it has proved safe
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

// Rooms that kill whoever comes back to life in them, see jkCoop_JudgeComeback,
// and the checkpoints before the latest one, for when that lies in such a room
static struct
{
    int bCameBack;       // by a co-op respawn, and where and when
    int32_t sectorIdx;
    rdVector3 pos;
    uint32_t atMs;
    int deaths;          // in a row, each right where he had come back
    int bDied;           // since then, when, and whether an enemy did it
    int bByEnemy;
    uint32_t diedMs;
} s_comeback;
static int32_t s_aDeadlyRooms[JK_COOP_DEADLY_ROOM_MAX];
static int s_numDeadlyRooms = 0;
static jkCoopCheckpoint s_aOldCheckpoints[JK_COOP_CHECKPOINT_MAX_OLD];
static int s_numOldCheckpoints = 0;

// A lift that takes one person and never comes back, see jkCoop_TickOneManLift.
static struct
{
    uint32_t emptySinceMs;
    int comingBack;
} s_oneManLift;
static uint32_t s_wipeDetectedAtMs = 0;
static int s_wipeReloadSent = 0;

static int s_endLevelAccepted = 0;
static int s_pendingEndLevelPath = 1;

// The scene the level's scripts are playing, as far as the guests were told
static struct
{
    uint32_t locks;
    int bRunning;
    int bHostDied;
} s_scene;

static jkCoopSharedBinEntry s_sharedBins[SITHBIN_NUMBINS];

static jkCoopLoadoutSnapshot s_carryoverLoadout;
static jkCoopLoadoutSnapshot s_baselineLoadout;
static jkCoopLoadoutSnapshot s_newPlayerGuard;
static int s_newPlayerGuardActive = 0;

static jkCoopReadyState s_ready;
static jkCoopVoteState s_vote;
static uint32_t s_lastPumpKeepaliveMs = 0;

// The body or item in each slot, and when the host last told where it's falling: 0 for one at rest.
typedef struct jkCoopFalling { int32_t guid; uint32_t toldMs; } jkCoopFalling;
static jkCoopFalling s_aFalling[SITH_MAX_THINGS];

static void jkCoop_ForgetLevel(void);

static void (*s_fnRescaleActors)(int numPlayers) = NULL;
static int (*s_fnUiIntermissionReady)(int bIsHost) = NULL;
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
    jkCoop_ResetSession();
}

void jkCoop_Shutdown(void)
{
    jkCoop_ResetSession();
}

void jkCoop_ResetLevelState(void)
{
    jkCoop_ForgetLevel();
    _memset(&s_checkpoint, 0, sizeof(s_checkpoint));
    s_checkpoint.sectorIdx = -1;
    s_lastAutoCheckpointMs = 0;
    s_checkpointTrial.valid = 0;
    _memset(&s_comeback, 0, sizeof(s_comeback));
    s_numDeadlyRooms = 0;
    s_numOldCheckpoints = 0;
    _memset(&s_oneManLift, 0, sizeof(s_oneManLift));
    s_wipeDetectedAtMs = 0;
    s_wipeReloadSent = 0;
    s_endLevelAccepted = 0;
    s_pendingEndLevelPath = 1;
    _memset(&s_scene, 0, sizeof(s_scene));
    _memset(s_sharedBins, 0, sizeof(s_sharedBins));
    _memset(&s_baselineLoadout, 0, sizeof(s_baselineLoadout));
    _memset(&s_newPlayerGuard, 0, sizeof(s_newPlayerGuard));
    s_newPlayerGuardActive = 0;
    _memset(s_aFalling, 0xFF, sizeof(s_aFalling));
}

void jkCoop_ResetSession(void)
{
    jkCoop_EnsureInit();
    jkCoop_RestoreOwnSettings();
    jkCoop_ResetLevelState();
    _memset(&s_carryoverLoadout, 0, sizeof(s_carryoverLoadout));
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

int jkCoop_IsFriendlyFireAllowed(void)
{
    if (!jkCoop_IsActive())
        return 1;
    return jkCoop_HasRule(JK_COOP_RULE_FRIENDLY_FIRE);
}

int jkCoop_IsClassicWipeEnabled(void)
{
    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_CLASSIC_WIPE);
}

int jkCoop_IsEnemyScalingEnabled(void)
{
    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_ENEMY_SCALING);
}

int jkCoop_IsCustomSkinsAllowed(void)
{
    return !jkCoop_IsActive() || jkCoop_HasRule(JK_COOP_RULE_ALLOW_CUSTOM_SKINS);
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

int jkCoop_GetUseCampaignDefaultSkin(void)
{
    return s_useCampaignDefaultSkin;
}

void jkCoop_SetUseCampaignDefaultSkin(int bDefault)
{
    s_useCampaignDefaultSkin = bDefault ? 1 : 0;
}

const char* jkCoop_GetSelectedSkinModel(void)
{
    return s_selectedSkinModel;
}

const char* jkCoop_GetSelectedSkinSoundClass(void)
{
    return s_selectedSkinSnd;
}

void jkCoop_SetSelectedSkinModel(const char* pModel3do, const char* pSndClass)
{
    if (pModel3do && pModel3do[0])
        stdString_SafeStrCopy(s_selectedSkinModel, pModel3do, sizeof(s_selectedSkinModel));
    if (pSndClass && pSndClass[0])
        stdString_SafeStrCopy(s_selectedSkinSnd, pSndClass, sizeof(s_selectedSkinSnd));
}

const char* jkCoop_GetCampaignHeroModel(void)
{
    // Prefer Start 0's template model so JK1 (Kyle), MotS M1-M4 (Kyle),
    // MotS M5-M14 (Mara), and custom SP episodes all follow canonical hero.
    if (jkPlayer_playerInfos[0].pLocalPlayer &&
        jkPlayer_playerInfos[0].pLocalPlayer->pTemplate &&
        jkPlayer_playerInfos[0].pLocalPlayer->pTemplate->renderData.model3 &&
        jkPlayer_playerInfos[0].pLocalPlayer->pTemplate->renderData.model3->filename[0])
    {
        return jkPlayer_playerInfos[0].pLocalPlayer->pTemplate->renderData.model3->filename;
    }
    if (Main_bMotsCompat)
    {
        const char* pMap = (sithWorld_g_pCurrentWorld && sithWorld_g_pCurrentWorld->map_jkl_fname[0])
            ? sithWorld_g_pCurrentWorld->map_jkl_fname
            : jkMain_aLevelJklFname;
        if (pMap && (pMap[0] == 's' || pMap[0] == 'S') && pMap[1] >= '2' && pMap[1] <= '5')
            return "mj.3do";
    }
    return "ky.3do";
}

const char* jkCoop_GetEffectivePlayerModel(void)
{
    if (!jkCoop_IsActive())
        return jkGuiMultiplayer_mpcInfo.model;
    if (s_useCampaignDefaultSkin || !jkCoop_IsCustomSkinsAllowed() || !s_selectedSkinModel[0])
        return jkCoop_GetCampaignHeroModel();
    return s_selectedSkinModel;
}

const char* jkCoop_GetEffectivePlayerSoundClass(void)
{
    if (!jkCoop_IsActive())
        return jkGuiMultiplayer_mpcInfo.soundClass;
    if (s_useCampaignDefaultSkin || !jkCoop_IsCustomSkinsAllowed() || !s_selectedSkinSnd[0])
    {
#ifdef SITH_DEBUG_STRUCT_NAMES
        if (jkPlayer_playerInfos[0].pLocalPlayer &&
            jkPlayer_playerInfos[0].pLocalPlayer->pTemplate &&
            jkPlayer_playerInfos[0].pLocalPlayer->pTemplate->pSoundClass &&
            jkPlayer_playerInfos[0].pLocalPlayer->pTemplate->pSoundClass->aName[0])
        {
            return jkPlayer_playerInfos[0].pLocalPlayer->pTemplate->pSoundClass->aName;
        }
#endif
        if (Main_bMotsCompat)
        {
            const char* pMap = (sithWorld_g_pCurrentWorld && sithWorld_g_pCurrentWorld->map_jkl_fname[0])
                ? sithWorld_g_pCurrentWorld->map_jkl_fname
                : jkMain_aLevelJklFname;
            if (pMap && (pMap[0] == 's' || pMap[0] == 'S') && pMap[1] >= '2' && pMap[1] <= '5')
                return "mj.snd";
        }
        return "ky.snd";
    }
    return s_selectedSkinSnd;
}

// ---------------------------------------------------------------------------
// Enemy/boss HP scaling, Co-op enemy-kill scoreboard & living-party helpers

int jkCoop_IsBossActor(const SithThing* pThing)
{
    if (!pThing || (pThing->type != SITH_THING_ACTOR && pThing->type != SITH_THING_CORPSE))
        return 0;
    if ((pThing->actorParams.flags & SITH_AF_BOSS) != 0)
        return 1;
    if (pThing->playerInfo != NULL)
        return 1;
    if (pThing->pTemplate && (pThing->pTemplate->actorParams.flags & SITH_AF_BOSS) != 0)
        return 1;
    return 0;
}

flex_t jkCoop_ComputeEnemyHealthScale(int numPlayers, int bIsBoss)
{
    if (numPlayers <= 1)
        return (flex_t)1.0;
    if (numPlayers > 32)
        numPlayers = 32;
    if (bIsBoss)
        return (flex_t)(1.0 + 0.50 * (double)(numPlayers - 1));
    return (flex_t)(1.0 + 0.20 * (double)(numPlayers - 1));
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

void jkCoop_SetRescaleCallback(void (*fnRescale)(int numPlayers))
{
    s_fnRescaleActors = fnRescale;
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

flex_t jkCoop_GetPartyAliveHealthFallback(const SithThing* pQueriedThing)
{
    if (!pQueriedThing)
        return (flex_t)0.0;
    if (!jkCoop_IsActive())
        return pQueriedThing->actorParams.health;

    if (pQueriedThing == sithPlayer_g_pLocalPlayerThing &&
        (pQueriedThing->actorParams.health <= (flex_t)0.0 || (pQueriedThing->flags & SITH_TF_DEAD) != 0))
    {
        SithThing* pAlive = jkCoop_GetAnyLivingPlayerThing();
        if (pAlive)
            return (pAlive->actorParams.health > (flex_t)0.0) ? pAlive->actorParams.health : (flex_t)100.0;
    }

    // A teammate's copy keeps the 0 of the first death: a respawn doesn't say how
    // much there is again. To a dark Jedi's script that teammate was dead from then
    // on. It let go of him at once and never pulled the weapon out of his hand.
    if (pQueriedThing != sithPlayer_g_pLocalPlayerThing && pQueriedThing->actorParams.health <= (flex_t)0.0
        && jkCoop_IsThingAlivePlayer(pQueriedThing))
        return (pQueriedThing->actorParams.maxHealth > (flex_t)0.0) ? pQueriedThing->actorParams.maxHealth : (flex_t)100.0;

    return pQueriedThing->actorParams.health;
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

static void jkCoop_ApplySharedBinLocally(int binIdx, flex_t amt, int flags, int bAvailable)
{
    if (!jkCoop_IsSharedQuestBin(binIdx))
        return;

    int doAmt = (flags == 0) || ((flags & JK_COOP_INV_FLAG_SET_AMT) != 0);
    int doAvail = ((flags & JK_COOP_INV_FLAG_SET_AVAIL) != 0) || (flags == 0 && bAvailable >= 0);

    // The first COG update can be amount-only or availability-only. Join
    // and save packets send both fields, so seed the other one from play.
    jkCoopSharedBinEntry* entry = &s_sharedBins[binIdx];
    if (!entry->valid && sithPlayer_g_pLocalPlayer)
    {
        const SithInventoryItem* item = &sithPlayer_g_pLocalPlayer->aItems[binIdx];
        entry->amount = (flex32_t)item->amount;
        entry->available = (item->state & SITHINVENTORY_ITEM_AVAILABLE) != 0;
    }
    entry->valid = 1;
    if (doAmt)
        entry->amount = (flex32_t)amt;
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

// What a key is moving as somebody joins, such as the Moldy Crow taking off, and where in the key it is.
void jkCoop_SendRunningKeysTo(int idTo)
{
    SithWorld* world = sithWorld_g_pCurrentWorld;
    if (!jkCoop_IsActive() || !sithNet_isServer || !world)
        return;

    for (int i = 0; i <= world->numThings; ++i)
    {
        SithThing* thing = &world->aThings[i];
        const rdPuppet* puppet = thing->type && thing->moveType == SITH_MT_PATH ? thing->renderData.puppet : NULL;
        int running = 0;
        for (int k = 0; puppet && k < RDPUPPET_MAX_TRACKS; ++k)
            running |= puppet->aTracks[k].status && puppet->aTracks[k].keyframe;
        if (running)
            sithDSS_PuppetStatus(thing, idTo, 1);
    }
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
        NETMSG_PUSHU8(0); // checkpoint sync
        NETMSG_PUSHS32(s_checkpoint.sectorIdx);
        NETMSG_PUSHVEC3(s_checkpoint.pos);
        NETMSG_PUSHVEC3(s_checkpoint.pyr);
        NETMSG_PUSHU32(s_checkpoint.seq);
        NETMSG_END(DSS_COOP_CHECKPOINT);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 5, 1);
    }

    jkCoop_SyncLevelBaselineTo(idTo);
}

// ---------------------------------------------------------------------------
// A level's start, for the host and for a guest

// Every game runs the level's own scripts as the level starts (SITH_MESSAGE_STARTUP).
// A guest has to as well: the host doesn't send all that they set up. But by then the
// guest has the level as it is in the host's game, and the scripts begin it over again:
// doors that stood open were shut, switches unused, forcefields on, lifts at their
// first stop. One that goes by where a door is now even shut off another room. So a
// guest puts the level back afterwards as the host sent it. For that to be all of it,
// the host marks what the scripts changed in its own game, to be sent like the rest.
//
// The host keeps the level as it was loaded until it's over. When it goes on from a saved
// game, that says once more what isn't as it was: single player doesn't mark everything.
typedef struct jkCoopKeptSurface { rdFace face; uint32_t flags, adjoinFlags; } jkCoopKeptSurface;
typedef struct jkCoopKeptThing { SithThing* thing; SithThing was; } jkCoopKeptThing;
static jkCoopKeptSurface* s_keptSurfaces;
static SithSector* s_keptSectors;
static jkCoopKeptThing* s_keptThings;
static int s_numKeptThings;
static const SithWorld* s_keptWorld;
static int s_bLevelStarts; // its scripts are starting it just now

// Not the guest's own player, nor what the host doesn't send: things in no sector.
static int jkCoop_IsHostsThing(SithThing* thing)
{
    return thing->type != SITH_THING_PLAYER && thing->sector && sithThing_CanSync(thing);
}

static void jkCoop_ForgetLevel(void)
{
    if (s_keptSurfaces) SITH_FREE(s_keptSurfaces);
    if (s_keptSectors) SITH_FREE(s_keptSectors);
    if (s_keptThings) SITH_FREE(s_keptThings);
    s_keptSurfaces = NULL;
    s_keptSectors = NULL;
    s_keptThings = NULL;
    s_numKeptThings = 0;
    s_keptWorld = NULL;
}

// Whether this script, which every game runs as the level starts, has waited since and goes on by
// itself now. Jedi Knight's eighth level has three lifts that go up and down that way, as fast as
// chance has it each time, and they were somewhere else in every game. But a scene that plays as
// a level starts is each game's own, with all that moves in it.
int jkCoop_GoesOnFromStart(const sithCog* cog)
{
    const SithCamera* camera = sithCamera_g_pCurCamera;
    const int bInScene = jkGuiMultiplayer_mpcInfo.pCutsceneCog || (camera && camera->pPrimaryFocusThing != sithPlayer_g_pLocalPlayerThing);

    return sithMulti_IsCoop() && !s_bLevelStarts && !bInScene && cog->trigId == SITH_MESSAGE_STARTUP &&
        !(cog->flags & (SITH_COG_LOCAL | SITHCOG_NOSYNC));
}

// Before the scripts start the level.
void jkCoop_KeepLevel(void)
{
    SithWorld* world = sithWorld_g_pCurrentWorld;
    int things = 0;

    jkCoop_ForgetLevel();
    s_bLevelStarts = 1;
    if (!sithMulti_IsCoop() || !world)
        return;

    for (int i = 0; !sithNet_isServer && i <= world->numThings; ++i)
        things += jkCoop_IsHostsThing(&world->aThings[i]);
    s_keptSurfaces = (jkCoopKeptSurface*)SITH_ALLOC(sizeof(jkCoopKeptSurface) * (world->numSurfaces + 1));
    s_keptSectors = (SithSector*)SITH_ALLOC(sizeof(SithSector) * (world->numSectors + 1));
    s_keptThings = (jkCoopKeptThing*)SITH_ALLOC(sizeof(jkCoopKeptThing) * (things + 1));
    if (!s_keptSurfaces || !s_keptSectors || !s_keptThings)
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
    for (int i = 0; things && i <= world->numThings; ++i)
    {
        if (!jkCoop_IsHostsThing(&world->aThings[i]))
            continue;
        s_keptThings[s_numKeptThings].thing = &world->aThings[i];
        s_keptThings[s_numKeptThings++].was = world->aThings[i];
    }
}

// What isn't as it was in the host's level goes to whoever joins.
static void jkCoop_MarkChanges(SithWorld* world)
{
    for (int i = 0; i < (int)world->numSurfaces; ++i)
    {
        SithSurface* surface = &world->surfaces[i];
        const jkCoopKeptSurface* kept = &s_keptSurfaces[i];
        if (surface->flags != kept->flags || (surface->pAdjoin && surface->pAdjoin->flags != kept->adjoinFlags) ||
            _memcmp(&surface->surfaceInfo.face, &kept->face, sizeof(kept->face)))
            surface->flags |= SITH_SURFACE_CHANGED;
    }
    for (int i = 0; i < (int)world->numSectors; ++i)
    {
        SithSector* sector = &world->aSectors[i];
        const SithSector* was = &s_keptSectors[i];
        if (sector->flags != was->flags || sector->colormap != was->colormap || sector->ambientLight != was->ambientLight ||
            sector->extraLight != was->extraLight || _memcmp(&sector->thrust, &was->thrust, sizeof(was->thrust)) ||
            _memcmp(&sector->tint, &was->tint, sizeof(was->tint)))
            sector->flags |= SITH_SECTOR_SYNC;
    }
}

// The host has put a saved game's level in place of its own.
void jkCoop_SettleRestoredLevel(void)
{
    if (sithNet_isServer && s_keptSurfaces && s_keptWorld == sithWorld_g_pCurrentWorld)
        jkCoop_MarkChanges(sithWorld_g_pCurrentWorld);
}

// After them.
void jkCoop_SettleLevel(void)
{
    SithWorld* world = sithWorld_g_pCurrentWorld;
    s_bLevelStarts = 0;
    if (!s_keptSurfaces)
        return;
    if (sithNet_isServer)
    {
        jkCoop_MarkChanges(world);
        return;
    }

    // What a shut door hides goes by its walls' flags.
    for (int i = 0; i < (int)world->numSectors; ++i)
    {
        SithSector* sector = &world->aSectors[i];
        const SithSector* was = &s_keptSectors[i];
        sector->flags = was->flags;
        sector->colormap = was->colormap;
        sector->ambientLight = was->ambientLight;
        sector->extraLight = was->extraLight;
        sector->thrust = was->thrust;
        sector->tint = was->tint;
    }
    for (int i = 0; i < (int)world->numSurfaces; ++i)
    {
        SithSurface* surface = &world->surfaces[i];
        surface->surfaceInfo.face = s_keptSurfaces[i].face;
        surface->flags = s_keptSurfaces[i].flags;
        if (surface->pAdjoin)
            surface->pAdjoin->flags = s_keptSurfaces[i].adjoinFlags;
    }
    for (int i = 0; i < s_numKeptThings; ++i)
    {
        SithThing* thing = s_keptThings[i].thing;
        const SithThing* was = &s_keptThings[i].was;
        if (thing->type != was->type || thing->guid != was->guid)
            continue;
        if (was->moveType == SITH_MT_PATH && thing->moveType == SITH_MT_PATH)
        {
            if ((thing->trackParams.flags & 3) && !(was->trackParams.flags & 3))
                sithSoundClass_StopMode(thing, SITH_SC_MOVING);
            thing->trackParams = was->trackParams;
            thing->field_24C = was->field_24C;
            thing->field_250 = was->field_250;
            thing->curframe = was->curframe;
            thing->field_258 = was->field_258;
            thing->goalframe = was->goalframe;
            if (was->sector && (thing->sector != was->sector || _memcmp(&thing->position, &was->position, sizeof(was->position))))
            {
                // Hidden for the moment, so that no script hears of it.
                thing->flags |= SITH_TF_DISABLED;
                sithThing_SetSector(thing, was->sector, 1);
                thing->position = was->position;
                thing->orient = was->orient;
            }
        }
        thing->flags = was->flags;
        thing->light = was->light;
    }

    // Walls and skies that move, and lights that flicker: the host sends its own, with
    // the numbers it stops them by. What these scripts began is the same once more.
    for (int i = 0; i <= sithSurface_numSurfaces; ++i)
    {
        rdSurface* anim = &sithSurface_aSurfaces[i];
        if (anim->flags && (int)(anim->index >> 16) == playerThingIdx + 1)
            sithSurface_StopAnim(anim);
    }
    for (int i = 0; i <= sithSurface_numSurfaces; ++i)
    {
        rdSurface* anim = &sithSurface_aSurfaces[i];
        if ((anim->flags & 0x120000) == 0x120000 && anim->sithSurfaceParent)
            anim->sithSurfaceParent->flags |= SITH_SURFACE_SCROLLING;
        // The next picture of one is due by the host's clock. This one has just begun.
        if ((anim->flags & 0x200000) && anim->field_30 > sithTime_g_msecGameTime + anim->field_34)
            anim->field_30 = sithTime_g_msecGameTime + anim->field_34;
    }
    jkCoop_ForgetLevel();
}

// ---------------------------------------------------------------------------
// SP campaign loadout persistence & kyle/mara init_multi_* guard

void jkCoop_SnapshotCarryoverLoadout(void)
{
    if (!jkCoop_IsActive())
        return;

    SithPlayer* pPlr = sithPlayer_g_pLocalPlayer;
    if (!pPlr && playerThingIdx >= 0 && playerThingIdx < 32)
        pPlr = &jkPlayer_playerInfos[playerThingIdx];
    if (!pPlr)
        return;

    s_carryoverLoadout.valid = 1;
    s_carryoverLoadout.curWeaponID = pPlr->curWeaponID;
    s_carryoverLoadout.curItemID = pPlr->curItemID;
    s_carryoverLoadout.curPower = pPlr->curPower;
    _memcpy(s_carryoverLoadout.items, pPlr->aItems, sizeof(s_carryoverLoadout.items));
}

int jkCoop_HasCarryoverLoadout(void)
{
    return s_carryoverLoadout.valid != 0;
}

static void jkCoop_ApplyBaselineGrant(SithPlayer* player, int binIdx, flex_t amt, int available)
{
    // Returning players keep their own consumables, but gain level unlocks.
    if (s_carryoverLoadout.valid && !(sithInventory_g_aTypes[binIdx].flags & ITEMINFO_WEAPON)
        && !(binIdx >= SITHBIN_FP_START && binIdx <= SITHBIN_FP_END))
        return;

    SithInventoryItem* item = &player->aItems[binIdx];
    if (amt > item->amount)
        item->amount = amt;
    if (available > 0)
        item->state |= SITHINVENTORY_ITEM_AVAILABLE;
}

void jkCoop_RestoreCarryoverLoadout(SithThing* pPlayerThing)
{
    if (!jkCoop_IsActive() || !pPlayerThing || !pPlayerThing->actorParams.pPlayer)
        return;

    SithPlayer* pPlr = pPlayerThing->actorParams.pPlayer;
    if (s_carryoverLoadout.valid)
    {
        for (int i = 0; i < SITHBIN_NUMBINS; ++i)
        {
            if (jkCoop_IsSharedQuestBin(i))
                continue;
            if ((sithInventory_g_aTypes[i].flags & SITHINVENTORY_TYPE_NOT_CARRIED_BETWEEN_LEVELS) != 0)
                continue;
            // Whose hands hold the weapons, Kyle's or Mara's, is up to the level.
            if (i == SITHBIN_PLAYER_SEX)
                continue;
            pPlr->aItems[i] = s_carryoverLoadout.items[i];
            // As sithInventory_ResetInventory does at any change of level: nothing is
            // in use any more, and the time until which a power has to rest was
            // one on the old level's clock. The new one starts at zero again.
            pPlr->aItems[i].state &= ~SITHINVENTORY_ITEM_ACTIVATED;
            pPlr->aItems[i].binWait = -1.0;
        }
        pPlr->curWeaponID = s_carryoverLoadout.curWeaponID;
        pPlr->curItemID = s_carryoverLoadout.curItemID;
        pPlr->curPower = s_carryoverLoadout.curPower;
    }

    // The join handshake can reset the selected slot after shared state
    // arrived. Apply the current quest ledger to that slot too.
    if (!sithNet_isServer)
    {
        for (int i = 0; i < SITHBIN_NUMBINS; ++i)
        {
            if (!s_sharedBins[i].valid)
                continue;
            pPlr->aItems[i].amount = (flex_t)s_sharedBins[i].amount;
            if (s_sharedBins[i].available)
                pPlr->aItems[i].state |= SITHINVENTORY_ITEM_AVAILABLE;
            else
                pPlr->aItems[i].state &= ~SITHINVENTORY_ITEM_AVAILABLE;
        }
    }

    // Clients receive the host baseline before DSS_WELCOME assigns their slot.
    // Merge it once, after restoring any personal inventory from the last level.
    if (!sithNet_isServer && s_baselineLoadout.valid)
    {
        for (int i = 0; i < SITHBIN_NUMBINS; ++i)
        {
            const SithInventoryItem* grant = &s_baselineLoadout.items[i];
            int available = grant->state & SITHINVENTORY_ITEM_AVAILABLE;
            if (grant->amount > 0 || available)
                jkCoop_ApplyBaselineGrant(pPlr, i, grant->amount, available);
        }
        _memset(&s_baselineLoadout, 0, sizeof(s_baselineLoadout));
    }
}

void jkCoop_CaptureLevelBaselineLoadout(SithThing* pPlayerThing)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !pPlayerThing || !pPlayerThing->actorParams.pPlayer)
        return;

    SithPlayer* pPlr = pPlayerThing->actorParams.pPlayer;
    s_baselineLoadout.valid = 1;
    s_baselineLoadout.curWeaponID = pPlr->curWeaponID;
    s_baselineLoadout.curItemID = pPlr->curItemID;
    s_baselineLoadout.curPower = pPlr->curPower;
    _memcpy(s_baselineLoadout.items, pPlr->aItems, sizeof(s_baselineLoadout.items));
}

static int jkCoop_IsBaselineRelevantBin(int binIdx)
{
    if (binIdx >= SITHBIN_FISTS && binIdx <= SITHBIN_RAILCHARGES)
        return 1;
    if (binIdx >= SITHBIN_FP_START && binIdx <= SITHBIN_FP_END)
        return 1;
    if (binIdx >= SITHBIN_BACTATANK && binIdx <= SITHBIN_FIELDLIGHT)
        return 1;
    if (binIdx == SITHBIN_SHIELDS || binIdx == SITHBIN_MAXMANA)
        return 1;
    if (Main_bMotsCompat && ((binIdx >= SITHBIN_CARBPELLETS && binIdx <= SITHBIN_EWEB_ROUNDS) ||
                             (binIdx >= SITHBIN_MOTS_FISTS && binIdx <= SITHBIN_MOTS_CARBO_GUN)))
        return 1;
    return 0;
}

void jkCoop_SyncLevelBaselineTo(int idTo)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !s_baselineLoadout.valid)
        return;
    if (!(sithMessage_g_outputstream & 1))
        return;

    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (!jkCoop_IsBaselineRelevantBin(i))
            continue;
        flex_t amt = s_baselineLoadout.items[i].amount;
        int avail = (s_baselineLoadout.items[i].state & SITHINVENTORY_ITEM_AVAILABLE) ? 1 : 0;
        if (amt <= (flex_t)0.0 && !avail)
            continue;

        NETMSG_START;
        NETMSG_PUSHS16((int16_t)i);
        NETMSG_PUSHU8((uint8_t)(JK_COOP_INV_FLAG_SET_AMT | JK_COOP_INV_FLAG_SET_AVAIL | JK_COOP_INV_FLAG_BASELINE));
        NETMSG_PUSHS16((int16_t)avail);
        NETMSG_PUSHF32((flex32_t)amt);
        NETMSG_END(DSS_COOP_SHARED_INV);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
    }
}

void jkCoop_GuardNewPlayerBegin(SithThing* pPlayerThing)
{
    s_newPlayerGuardActive = 0;
    if (!jkCoop_IsActive() || !pPlayerThing || pPlayerThing != sithPlayer_g_pLocalPlayerThing || !pPlayerThing->actorParams.pPlayer)
        return;

    SithPlayer* pPlr = pPlayerThing->actorParams.pPlayer;
    int hasAnyBin = 0;
    for (int i = 0; i < SITHBIN_NUMBINS; ++i)
    {
        if (pPlr->aItems[i].amount > (flex_t)0.0)
        {
            hasAnyBin = 1;
            break;
        }
    }
    if (!hasAnyBin && !s_carryoverLoadout.valid)
        return;

    s_newPlayerGuard.valid = 1;
    s_newPlayerGuard.curWeaponID = pPlr->curWeaponID;
    s_newPlayerGuard.curItemID = pPlr->curItemID;
    s_newPlayerGuard.curPower = pPlr->curPower;
    _memcpy(s_newPlayerGuard.items, pPlr->aItems, sizeof(s_newPlayerGuard.items));
    s_newPlayerGuardActive = 1;
}

void jkCoop_GuardNewPlayerEnd(SithThing* pPlayerThing)
{
    if (!s_newPlayerGuardActive || !pPlayerThing || !pPlayerThing->actorParams.pPlayer)
    {
        s_newPlayerGuardActive = 0;
        return;
    }

    SithPlayer* pPlr = pPlayerThing->actorParams.pPlayer;
    _memcpy(pPlr->aItems, s_newPlayerGuard.items, sizeof(pPlr->aItems));
    pPlr->curWeaponID = s_newPlayerGuard.curWeaponID;
    pPlr->curItemID = s_newPlayerGuard.curItemID;
    pPlr->curPower = s_newPlayerGuard.curPower;
    s_newPlayerGuardActive = 0;

    // Ensure at least fists exist and an owned weapon is selected.
    int fistsBin = Main_bMotsCompat ? SITHBIN_MOTS_FISTS : SITHBIN_FISTS;
    if (pPlr->aItems[fistsBin].amount <= (flex_t)0.0)
    {
        pPlr->aItems[fistsBin].amount = (flex_t)1.0;
        pPlr->aItems[fistsBin].state |= SITHINVENTORY_ITEM_AVAILABLE;
    }
    int curWeap = pPlr->curWeaponID;
    if (curWeap <= 0 || curWeap >= SITHBIN_NUMBINS || pPlr->aItems[curWeap].amount <= (flex_t)0.0)
    {
        int fallbackWeap = fistsBin;
        int bryarBin = Main_bMotsCompat ? SITHBIN_MOTS_BRYARPISTOL : SITHBIN_BRYARPISTOL;
        if (pPlr->aItems[bryarBin].amount > (flex_t)0.0)
            fallbackWeap = bryarBin;
        else if (Main_bMotsCompat && pPlr->aItems[SITHBIN_MOTS_BLASTECH].amount > (flex_t)0.0)
            fallbackWeap = SITHBIN_MOTS_BLASTECH; // Mara's sidearm on joining clients.
        sithWeapon_SelectWeapon(pPlayerThing, fallbackWeap, 0);
    }
    else
    {
        sithWeapon_SelectWeapon(pPlayerThing, curWeap, 0);
    }
}

// ---------------------------------------------------------------------------
// Cutscene, camera, party teleport, level-verb & AI SkillTarget fan-out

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

void jkCoop_BroadcastActorLockFlags(uint32_t lockFlags, int bClear)
{
    uint32_t masked = lockFlags & JK_COOP_ACTOR_LOCK_MASK;
    if (!jkCoop_IsActive() || !sithNet_isServer || !masked)
        return;

    s_scene.locks = bClear ? (s_scene.locks & ~masked) : (s_scene.locks | masked);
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

    s_scene.bRunning = bBegin ? 1 : 0;

    NETMSG_START;
    NETMSG_PUSHU8((uint8_t)(bBegin ? JK_COOP_CUT_MOTS_BEGIN : JK_COOP_CUT_MOTS_END));
    NETMSG_PUSHU8((uint8_t)(bStartup ? 1 : 0));
    NETMSG_END(DSS_COOP_CUTSCENE);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
}

// A scene that ends with the host's death never gets to the line of its script
// that lets go: the rancor of MotS "The Stronghold" eats him, and that is that.
// Respawning frees him. The guests, who were held and shown the same, stayed
// held for the rest of the level, looking at where he was eaten.
static void jkCoop_TickScene(void)
{
    SithThing* pHost = sithPlayer_g_pLocalPlayerThing;
    if (!pHost || (!s_scene.locks && !s_scene.bRunning))
    {
        s_scene.bHostDied = 0;
        return;
    }
    if ((pHost->flags & SITH_TF_DEAD) || pHost->actorParams.health <= (flex_t)0.0)
    {
        s_scene.bHostDied = 1;
        return;
    }
    if (!s_scene.bHostDied)
        return;

    s_scene.bHostDied = 0;
    s_scene.bRunning = 0;
    jkCoop_BroadcastActorLockFlags(JK_COOP_ACTOR_LOCK_MASK, 1);
    jkCoop_BroadcastCurrentCamera(0);
    jkCoop_BroadcastCameraFocus(0, pHost);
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

void jkCoop_SendSkillTarget(SithThing* pTarget, SithThing* pSender, int skillId, flex_t param)
{
    if (!jkCoop_IsActive() || !pTarget || !pSender)
        return;

    if (sithNet_isServer)
    {
        if (pTarget->pCog)
        {
            sithCog_SendMessageEx(
                pTarget->pCog,
                SITH_MESSAGE_SKILL,
                SENDERTYPE_THING,
                pTarget->idx,
                SENDERTYPE_THING,
                pSender->idx,
                0,
                (flex_t)skillId,
                param,
                0.0,
                0.0);
        }
        return;
    }

    NETMSG_START;
    NETMSG_PUSHS32((int32_t)pTarget->guid);
    NETMSG_PUSHS32((int32_t)pSender->guid);
    NETMSG_PUSHS32(skillId);
    NETMSG_PUSHF32((flex32_t)param);
    NETMSG_END(DSS_COOP_SKILL_TARGET);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_serverNetId, 1, 1);
}

// ---------------------------------------------------------------------------
// Checkpoints, teammate-safe respawn, Classic Wipe & /warp

// A sinkhole: water that pulls whoever is in it down to the bottom and holds him
// there. Whoever came back beside him would drown as well, and then the other
// one beside him, and so on for ever.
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

// Called before another checkpoint takes the latest one's place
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

// The latest checkpoint that is not in a room known to kill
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

// The local player died. Scripts that hurt whoever stands in a room name a player,
// the room itself or nobody as the source; an enemy, or his shot, is an actor's.
void jkCoop_NoteLocalDeath(const SithThing* pKiller)
{
    s_comeback.bDied = 1;
    s_comeback.diedMs = sithTime_g_msecGameTime;
    s_comeback.bByEnemy = pKiller && (pKiller->type == SITH_THING_ACTOR || pKiller->type == SITH_THING_WEAPON);
}

// A floor that burns again after the few seconds in which it seemed safe, or the
// bottom of a pit with something in it: whoever comes back to life there dies, the
// other one comes back beside him and dies as well, and then he beside the other,
// for ever. Two deaths in a row right where one had come back, with no enemy
// about it, and nobody comes back in that room again.
static void jkCoop_JudgeComeback(const SithThing* pDeadPlayer)
{
    if (!s_comeback.bDied)
        return;
    s_comeback.bDied = 0;
    if (!s_comeback.bCameBack || !pDeadPlayer->sector)
        return;

    rdVector3 away;
    rdVector_Sub3(&away, &pDeadPlayer->position, &s_comeback.pos);
    const int bRightThere = !s_comeback.bByEnemy
        && s_comeback.diedMs - s_comeback.atMs < JK_COOP_DEADLY_ROOM_MS
        && !(pDeadPlayer->sector->flags & SITH_SECTOR_FALLDEATH)
        && fabs((double)away.z) < 0.4
        && away.x * away.x + away.y * away.y < (flex_t)(1.5 * 1.5);
    if (!bRightThere)
    {
        s_comeback.deaths = 0;
        return;
    }
    if (++s_comeback.deaths < 2)
        return;
    s_comeback.deaths = 0;
    jkCoop_AddDeadlyRoom(s_comeback.sectorIdx);
    jkCoop_AddDeadlyRoom((int32_t)pDeadPlayer->sector->id);
}

static int jkCoop_IsGroundedSafeThing(const SithThing* pThing)
{
    if (!jkCoop_IsThingAlivePlayer(pThing))
        return 0;
    if (!pThing->sector)
        return 0;
    if ((pThing->sector->flags & SITH_SECTOR_FALLDEATH) != 0 || jkCoop_IsSinkhole(pThing->sector) || jkCoop_IsDeadlyRoom((int32_t)pThing->sector->id))
        return 0;
    if (pThing->moveType == SITH_MT_PHYSICS)
    {
        if (!pThing->attach_flags && fabs((double)pThing->physicsParams.vel.z) > 0.75)
            return 0;
    }
    return 1;
}

static int jkCoop_FindOffsetAroundSpot(SithThing* pMover, SithSector* pBaseSector, const rdVector3* pBasePos, rdVector3* pOutPos, SithSector** ppOutSector, uint32_t sharedRank)
{
    static const flex_t kRingOffsets[8][2] = {
        {  0.22f,  0.00f },
        { -0.22f,  0.00f },
        {  0.00f,  0.22f },
        {  0.00f, -0.22f },
        {  0.16f,  0.16f },
        { -0.16f,  0.16f },
        {  0.16f, -0.16f },
        { -0.16f, -0.16f },
    };

    if (!pBaseSector || !pBasePos || !pOutPos || !ppOutSector)
        return 0;

    flex_t radius = (pMover && pMover->moveSize > (flex_t)0.01) ? pMover->moveSize : (flex_t)0.05;
    rdVector3 basePosCopy = *pBasePos;
    uint32_t safeOffsets = 0;

    for (int i = 0; i < 8; ++i)
    {
        rdVector3 dir;
        dir.x = kRingOffsets[i][0];
        dir.y = kRingOffsets[i][1];
        dir.z = (flex_t)0.0;
        flex_t dist = rdVector_Len3(&dir);
        if (dist <= (flex_t)0.0001)
            continue;
        rdVector3 normDir;
        rdVector_Scale3(&normDir, &dir, (flex_t)(1.0 / (double)dist));

        rdVector3 cand;
        rdVector_Add3(&cand, &basePosCopy, &dir);
        SithSector* pCandSec = sithWorld_g_pCurrentWorld
            ? sithSector_FindSectorAtPos(sithWorld_g_pCurrentWorld, &cand)
            : NULL;
        if (!pCandSec || (pCandSec->flags & SITH_SECTOR_FALLDEATH))
            continue;

        // Check walls and solid COGs for every offset. A closed door can
        // separate two valid floors even when the anchor is a live player.
        const int sweepFlags = RAYCAST_2000 | RAYCAST_800 | RAYCAST_2;
        sithCollision_SearchForCollisions(pBaseSector, NULL, &basePosCopy,
            &normDir, dist, radius, sweepFlags);
        int blocked = 0;
        for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
        {
            if ((pHit->type & (SITHCOLLISION_WORLD | SITHCOLLISION_THING)) != 0)
            {
                blocked = 1;
                break;
            }
        }
        sithCollision_DecreaseStackLevel();
        if (blocked)
            continue;

        // Check occupancy at the destination using the multiplayer spawn
        // query. This also works while the respawning thing is still dead.
        rdVector3 zero;
        rdVector_Zero3(&zero);
        sithCollision_SearchForCollisions(pCandSec, NULL, &cand,
            &zero, 0, radius, RAYCAST_400 | RAYCAST_80 | RAYCAST_2);
        for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
        {
            if ((pHit->type & SITHCOLLISION_THING) != 0 && pHit->pThingCollided && pHit->pThingCollided != pMover)
            {
                if (pHit->pThingCollided->type == SITH_THING_PLAYER || pHit->pThingCollided->type == SITH_THING_ACTOR)
                {
                    blocked = 1;
                    break;
                }
            }
        }
        sithCollision_DecreaseStackLevel();

        if (blocked)
            continue;

        // A teammate or checkpoint may be beside an open lift shaft.
        // Check support at the destination, even if the anchor is grounded.
        if (!(pCandSec->flags & SITH_SECTOR_UNDERWATER))
        {
            rdVector3 down = {0, 0, -1};
            sithCollision_SearchForCollisions(pCandSec, NULL, &cand, &down,
                (flex_t)0.20, 0, RAYCAST_2000 | RAYCAST_800 | RAYCAST_10 | RAYCAST_2);
            int supported = 0;
            for (SithCollision* pHit = sithCollision_PopStack(); pHit; pHit = sithCollision_PopStack())
            {
                if (pHit->type & (SITHCOLLISION_WORLD | SITHCOLLISION_THING))
                {
                    supported = 1;
                    break;
                }
            }
            sithCollision_DecreaseStackLevel();
            if (!supported)
                continue;
        }

        if (++safeOffsets < sharedRank)
            continue;
        *pOutPos = cand;
        *ppOutSector = pCandSec;
        return 1;
    }
    return 0;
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
        NETMSG_PUSHU8(0); // checkpoint sync
        NETMSG_PUSHS32(s_checkpoint.sectorIdx);
        NETMSG_PUSHVEC3(s_checkpoint.pos);
        NETMSG_PUSHVEC3(s_checkpoint.pyr);
        NETMSG_PUSHU32(s_checkpoint.seq);
        NETMSG_END(DSS_COOP_CHECKPOINT);
        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 5, 1);
    }
}

// A checkpoint outlives the moment it is taken. A lift that has moved on, or
// the top of a jump, would drop the next respawn into an open shaft.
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
    /* A running conveyor belt carries whoever wakes up on it into whatever is at its end. */
    if ((pThing->attach_flags & SITH_ATTACH_SURFACE) != 0 && pThing->attachedSurface && (pThing->attachedSurface->flags & SITH_SURFACE_SCROLLING) != 0)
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

static int jkCoop_SearchRespawnSpot(SithThing* pDeadPlayer, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr)
{
    // 1. Prefer a validated safe spot near a living, grounded teammate.
    // Simultaneous respawns happen locally before the other position arrives.
    // Reserve a shared start's center for the lowest dead slot and count only
    // safe neighboring positions for subsequent slots.
    uint32_t priorDead = 0, sharedRank = 0;
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > 32)
        limit = 32;
    for (uint32_t i = 0; i < limit; ++i)
    {
        if (i == 0 && jkGuiNetHost_bIsDedicated)
            continue;
        if ((jkPlayer_playerInfos[i].flags & 1) == 0)
            continue;
        SithThing* pMate = jkPlayer_playerInfos[i].pLocalPlayer;
        if (!pMate)
            continue;
        if (pMate == pDeadPlayer)
        {
            sharedRank = priorDead;
            continue;
        }
        if (!jkCoop_IsThingAlivePlayer(pMate))
            ++priorDead;
        else if (jkCoop_IsGroundedSafeThing(pMate))
        {
            if (jkCoop_FindOffsetAroundSpot(pDeadPlayer, pMate->sector, &pMate->position, pOutPos, ppOutSector, 0))
            {
                rdMatrix_ExtractAngles34(&pMate->orient, pOutPyr);
                return 1;
            }
        }
    }

    // 2. Latest validated checkpoint, or start 0 (the real level entrance).
    const jkCoopCheckpoint* pCheckpoint = jkCoop_GetUsableCheckpoint();
    SithSector* pBase = pCheckpoint && sithWorld_g_pCurrentWorld
        ? sithSector_GetPtrFromIdx(pCheckpoint->sectorIdx) : NULL;
    if (pBase && !(pBase->flags & SITH_SECTOR_FALLDEATH))
    {
        *pOutPos = pCheckpoint->pos;
        *pOutPyr = pCheckpoint->pyr;
    }
    else
    {
        pBase = jkPlayer_playerInfos[0].pInSector;
        if (!pBase)
            return 0;
        *pOutPos = jkPlayer_playerInfos[0].orient.scale;
        rdMatrix_ExtractAngles34(&jkPlayer_playerInfos[0].orient, pOutPyr);
    }

    // In tight spaces retain the original anchor if no safe offset exists.
    *ppOutSector = pBase;
    if (sharedRank)
        jkCoop_FindOffsetAroundSpot(pDeadPlayer, pBase, pOutPos, pOutPos, ppOutSector, sharedRank);
    return 1;
}

int jkCoop_FindSafeRespawnSpot(SithThing* pDeadPlayer, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr)
{
    if (!ppOutSector || !pOutPos || !pOutPyr)
        return 0;

    // The same search serves /warp, which is no comeback.
    const int bComeback = pDeadPlayer && pDeadPlayer == sithPlayer_g_pLocalPlayerThing && s_comeback.bDied;
    if (bComeback)
        jkCoop_JudgeComeback(pDeadPlayer);
    if (!jkCoop_SearchRespawnSpot(pDeadPlayer, ppOutSector, pOutPos, pOutPyr))
        return 0;
    if (bComeback)
    {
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
    if (!pPlr || !pSector || !pPos)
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
        // SITH_PF_800 (stands upright) is his by the template and stays, see sithPlayer_NewPlayer.
        pPlr->physicsParams.flags &= ~(SITH_PF_CROUCHING | SITH_PF_NOTHRUST | SITH_PF_100);
        pPlr->physicsParams.flags |= (SITH_PF_USEGRAVITY | SITH_PF_USETHRUST);
        sithPhysics_ResetThingMovement(pPlr);
    }
    if (sithMessage_g_outputstream)
        sithDSSThing_Pos(pPlr, -1, 1);
}

int jkCoop_WarpToHostOrTeammate(SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || !pPlayer)
        return 0;

    SithSector* pSec = NULL;
    rdVector3 pos, pyr;
    // The respawn search already tries host slot 0 first. Reuse the same
    // fallback chain when that host is falling or has no clear adjacent spot.
    if (!jkCoop_FindSafeRespawnSpot(pPlayer, &pSec, &pos, &pyr))
        return 0;

    if (pPlayer == sithPlayer_g_pLocalPlayerThing)
    {
        jkCoop_TeleportLocalPlayerTo(pSec, &pos, &pyr);
        sithConsole_PrintString("Warped to teammate / checkpoint.");
        return 1;
    }
    return 0;
}

void jkCoop_RequestWarpToHost(void)
{
    if (!jkCoop_IsActive() || !sithPlayer_g_pLocalPlayerThing)
        return;

    if (jkCoop_WarpToHostOrTeammate(sithPlayer_g_pLocalPlayerThing))
        return;

    if (!sithNet_isServer && (sithMessage_g_outputstream & 1))
    {
        NETMSG_START;
        NETMSG_PUSHU8(1); // client warp request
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

// Bodies, from the moment somebody dies, and items: only the game's physics move them.
int jkCoop_IsLeftToFall(const SithThing* pThing)
{
    return pThing->moveType == SITH_MT_PHYSICS && (pThing->type == SITH_THING_CORPSE || pThing->type == SITH_THING_ITEM
        || (pThing->type == SITH_THING_ACTOR && pThing->actorParams.health <= 0.0));
}

// They fall and roll in each game by itself, and came to rest somewhere else in each: a soldier thrown by a
// grenade lay 1.7 units from where the host had him. The host says where one is as it sets off and four times a
// second on its way, and once for sure where it has come to rest (sithDSSThing_ProcessPos).
static void jkCoop_SyncFallingThings(void)
{
    SithWorld* world = sithWorld_g_pCurrentWorld;
    const uint32_t nowMs = sithTime_g_msecGameTime;

    for (int i = 0; i <= world->numThings && i < SITH_MAX_THINGS; ++i)
    {
        SithThing* thing = &world->aThings[i];
        jkCoopFalling* falling = &s_aFalling[i];
        if (!jkCoop_IsLeftToFall(thing) || !thing->sector)
            continue;
        if (falling->guid != (int32_t)thing->guid)
        {
            // Whoever has just died, or what was just made, can fall and land before the next look at it. Where it
            // lies is told in any case. The level's own items have lain there in every game from the start.
            falling->guid = (int32_t)thing->guid;
            falling->toldMs = thing->type != SITH_THING_ITEM || (thing->guid & 0xFFFF0000) != 0;
        }
        if (!rdVector_IsZero3(&thing->physicsParams.vel))
        {
            if (!falling->toldMs || nowMs - falling->toldMs >= 250)
            {
                falling->toldMs = nowMs ? nowMs : 1;
                sithDSSThing_Pos(thing, -1, 0);
            }
        }
        // One that's in the air and stands still only starts to fall.
        else if (falling->toldMs && (thing->attach_flags || (thing->sector->flags & SITH_SECTOR_UNDERWATER) || !(thing->physicsParams.flags & SITH_PF_USEGRAVITY)))
        {
            falling->toldMs = 0;
            sithDSSThing_Pos(thing, -1, 1);
        }
    }
}

// Refresh the checkpoint as the party explores. Whether a spot is safe only
// shows with time: a script may hurt whoever stands there once a second, and a
// player who fell into such a pit looks fine until it does. A respawn there
// would kill the party over and over, so a new spot counts only after its
// player has lived through the next few seconds unhurt.
static void jkCoop_TickCheckpoint(void)
{
    const uint32_t nowMs = sithTime_g_msecGameTime;
    SithThing* pLead = jkCoop_GetAnyLivingPlayerThing();

    if (s_checkpointTrial.valid)
    {
        if (!pLead || pLead->idx != s_checkpointTrial.thingIdx || pLead->actorParams.health < s_checkpointTrial.health - (flex_t)0.5)
            s_checkpointTrial.valid = 0;
        else if (nowMs - s_checkpointTrial.startedMs >= JK_COOP_CHECKPOINT_PROOF_MS)
        {
            s_checkpointTrial.valid = 0;
            s_lastAutoCheckpointMs = nowMs;
            jkCoop_RecordCheckpoint(sithSector_GetPtrFromIdx(s_checkpointTrial.sectorIdx), &s_checkpointTrial.pos, &s_checkpointTrial.pyr);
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

// The secret lift of the upper temple (s5l3_secretelev.cog) is as wide as one
// player. Its door shuts behind whoever steps in, it goes down with him and stays
// there, so his partner could never follow, and nobody could if it left empty. In
// co-op it comes up again and opens, once nobody is on it any more.
#define JK_COOP_LIFT_REST_MS 2000

// The path mover that a script was given for one of its symbols, counted in the
// order in which the script declares them.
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
    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < 32; ++i)
    {
        const SithThing* pPlayer = jkPlayer_playerInfos[i].pLocalPlayer;
        if ((jkPlayer_playerInfos[i].flags & 1) == 0 || !jkCoop_IsThingAlivePlayer(pPlayer))
            continue;
        const double dx = (double)(pPlayer->position.x - pFloor->position.x), dy = (double)(pPlayer->position.y - pFloor->position.y);
        const double dz = (double)(pPlayer->position.z - pFloor->position.z);
        if (fabs(dx) < 0.25 && fabs(dy) < 0.25 && dz > -0.1 && dz < 0.6)
            return 1;
    }
    return 0;
}

static void jkCoop_MoveToFrame(SithThing* pThing, int frame, flex_t speed)
{
    sithTrackThing_MoveToFrame(pThing, frame, speed);
    sithDSSThing_PathMove(pThing, (int16_t)frame, speed, 0, -1, 255);
}

static void jkCoop_TickOneManLift(void)
{
    const SithCogScript* pScript = sithCog_g_pHashtable ? stdHashtbl_Find(sithCog_g_pHashtable, "s5l3_secretelev.cog") : NULL;
    if (!pScript)
        return;
    for (int32_t i = 0; i < sithWorld_g_pCurrentWorld->numCogs; ++i)
    {
        const sithCog* pCog = &sithWorld_g_pCurrentWorld->aCogs[i];
        if (pCog->pScript != pScript)
            continue;
        // sector vator, sector boo, thing elev1, thing elev2, thing door
        SithThing* pFloor = jkCoop_GetScriptMover(pCog, 2);
        SithThing* pRoof = jkCoop_GetScriptMover(pCog, 3);
        SithThing* pDoor = jkCoop_GetScriptMover(pCog, 4);
        if (!pFloor || !pRoof || !pDoor || pFloor->trackParams.flags)
            return;
        if (pFloor->curframe == 0)
        {
            if (s_oneManLift.comingBack)
                jkCoop_MoveToFrame(pDoor, 0, (flex_t)0.8);
            s_oneManLift.comingBack = 0;
            s_oneManLift.emptySinceMs = 0;
        }
        else if (jkCoop_IsSomebodyOnLift(pFloor))
            s_oneManLift.emptySinceMs = 0;
        else if (!s_oneManLift.emptySinceMs)
            s_oneManLift.emptySinceMs = sithTime_g_msecGameTime | 1;
        else if (sithTime_g_msecGameTime - s_oneManLift.emptySinceMs >= JK_COOP_LIFT_REST_MS)
        {
            s_oneManLift.comingBack = 1;
            jkCoop_MoveToFrame(pFloor, 0, (flex_t)0.8);
            jkCoop_MoveToFrame(pRoof, 0, (flex_t)0.8);
        }
        return;
    }
}

void jkCoop_Tick(void)
{
    if (!jkCoop_IsActive() || !sithWorld_g_pCurrentWorld)
        return;

    if (sithNet_isServer)
    {
        jkCoop_SyncFallingThings();
        jkCoop_TickCheckpoint();
        jkCoop_TickScene();
        jkCoop_TickOneManLift();
        jkCoop_CheckPartyWipe();
    }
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

static void jkCoop_SendReadyPacket(int idTo, uint8_t subOp)
{
    if (!jkCoop_IsActive())
        return;

    uint32_t savedOut = sithMessage_g_outputstream;
    sithMessage_g_outputstream |= 1u;

    NETMSG_START;
    NETMSG_PUSHU8(subOp); // 0=state broadcast, 1=client ready update, 2=cutscene skip, 3=keepalive
    NETMSG_PUSHU8((uint8_t)(playerThingIdx >= 0 && playerThingIdx < 32 ? playerThingIdx : 0));
    NETMSG_PUSHU8((uint8_t)s_ready.playerStages[playerThingIdx >= 0 && playerThingIdx < 32 ? playerThingIdx : 0]);
    NETMSG_PUSHU8((uint8_t)(s_ready.released ? 1 : 0));
    NETMSG_PUSHU8((uint8_t)(s_ready.cutsceneSkipRequested ? 1 : 0));
    NETMSG_PUSHU32(s_ready.readyMask);
    NETMSG_PUSHU32(s_ready.connectedMask);
    NETMSG_END(DSS_COOP_READY);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, subOp == 3 ? 0 : 1);
    sithMessage_g_outputstream = savedOut;
}

void jkCoop_PumpNetwork(void)
{
    if (!jkCoop_IsActive())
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
        s_lastPumpKeepaliveMs = nowMs;
        if (sithNet_isServer)
            jkCoop_SendReadyPacket(-1, 3);
        else if (sithNet_serverNetId)
            jkCoop_SendReadyPacket(sithNet_serverNetId, 3);
    }

    sithMessage_g_inputstream = savedIn;
    sithMessage_g_outputstream = savedOut;
}

void jkCoop_SetIntermissionUiHooks(int (*fnReady)(int bIsHost), int (*fnStoryVote)(void))
{
    s_fnUiIntermissionReady = fnReady;
    s_fnUiStoryVote = fnStoryVote;
}

void jkCoop_IntermissionBegin(int stage)
{
    _memset(&s_ready, 0, sizeof(s_ready));
    s_ready.active = 1;
    s_ready.connectedMask = jkCoop_ComputeConnectedMask();
    if (playerThingIdx >= 0 && playerThingIdx < 32)
        s_ready.playerStages[playerThingIdx] = (uint8_t)stage;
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
    s_ready.cutsceneSkipRequested = 0;
    s_ready.readyMask = 0;
}

void jkCoop_SetLocalReady(int bReady, int stage)
{
    int idx = (playerThingIdx >= 0 && playerThingIdx < 32) ? playerThingIdx : 0;
    s_ready.active = 1;
    s_ready.connectedMask = jkCoop_ComputeConnectedMask();
    s_ready.playerStages[idx] = (uint8_t)stage;
    if (bReady)
        s_ready.readyMask |= (1u << idx);
    else
        s_ready.readyMask &= ~(1u << idx);

    if (sithNet_isServer)
    {
        if (jkCoop_AreAllPlayersReady())
            s_ready.released = 1;
        jkCoop_SendReadyPacket(-1, 0);
    }
    else if (sithNet_serverNetId)
    {
        jkCoop_SendReadyPacket(sithNet_serverNetId, 1);
    }
}

void jkCoop_RequestCutsceneSkip(void)
{
    s_ready.cutsceneSkipRequested = 1;
    if (jkCoop_IsCutsceneSyncEnabled())
    {
        if (sithNet_isServer)
            jkCoop_SendReadyPacket(-1, 2);
        else if (sithNet_serverNetId)
            jkCoop_SendReadyPacket(sithNet_serverNetId, 2);
    }
}

int jkCoop_IsCutsceneSkipped(void)
{
    return s_ready.cutsceneSkipRequested != 0;
}

int jkCoop_AreAllPlayersReady(void)
{
    uint32_t connected = s_ready.connectedMask ? s_ready.connectedMask : jkCoop_ComputeConnectedMask();
    if (!connected)
        return 1;
    return (s_ready.readyMask & connected) == connected;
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
    s_ready.released = 1;
    jkCoop_SendReadyPacket(-1, 0);
}

int jkCoop_IsBarrierReleased(void)
{
    return s_ready.released != 0;
}

int jkCoop_RunIntermissionReady(void)
{
    if (!jkCoop_IsActive())
        return 1;

    if (s_fnUiIntermissionReady && !Main_bHeadless)
        return s_fnUiIntermissionReady(sithNet_isServer ? 1 : 0) > 0;

    // Headless / fallback network-pumped barrier
    jkCoop_SetLocalReady(1, JK_COOP_STAGE_READY);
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
        // Let the host force-release first and allow time for delivery.
        if (stdPlatform_GetTimeMsec() - startMs > (sithNet_isServer ? 15000u : 20000u))
        {
            if (sithNet_isServer)
                jkCoop_HostReleaseBarrier();
            break;
        }
        jkCoop_SleepMs(10);
    }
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

void jkCoop_NotifyPlayerCountChanged(void)
{
    if (!jkCoop_IsActive() || !sithNet_isServer)
        return;
    if (jkCoop_IsEnemyScalingEnabled() && s_fnRescaleActors)
        s_fnRescaleActors(jkCoop_GetActivePlayerCount());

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
            s_ready.released = 1;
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
// DSS packet processing & save integration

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

    if ((flags & JK_COOP_INV_FLAG_BASELINE) != 0)
    {
        // Level-startup baseline grant from Host -> Client.
        if (sithNet_isServer || !jkCoop_IsBaselineRelevantBin(binIdx))
            return 0;
        if (!sithPlayer_g_pLocalPlayer || (g_submodeFlags & 8))
        {
            SithInventoryItem* grant = &s_baselineLoadout.items[binIdx];
            grant->amount = (flex_t)amt;
            grant->state = bAvail > 0 ? SITHINVENTORY_ITEM_AVAILABLE : 0;
            s_baselineLoadout.valid = 1;
        }
        else
            jkCoop_ApplyBaselineGrant(sithPlayer_g_pLocalPlayer, binIdx, (flex_t)amt, bAvail);
        return 1;
    }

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

static int jkCoop_ProcessCheckpoint(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 1)
        return 0;

    uint8_t subOp = NETMSG_POPU8();
    if (subOp == 0 && (!sithNet_isServer || !pMsg->netMsg.idx)) // or from the host's own save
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
    else if (subOp == 1 && sithNet_isServer)
    {
        // Client requested warp to host
        if (NETMSG_IN_LEFT(pMsg) < 4)
            return 0;
        (void)NETMSG_POPS32();
        SithThing* pAnchor = jkCoop_GetAnyLivingPlayerThing();
        if (pAnchor && pAnchor->sector)
        {
            rdVector3 pyr;
            rdMatrix_ExtractAngles34(&pAnchor->orient, &pyr);
            NETMSG_START;
            NETMSG_PUSHU8(2); // warp reply
            NETMSG_PUSHS32(pAnchor->sector->id);
            NETMSG_PUSHVEC3(pAnchor->position);
            NETMSG_PUSHVEC3(pyr);
            NETMSG_END(DSS_COOP_CHECKPOINT);
            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, (int)pMsg->netMsg.idx, 1, 1);
        }
        return 1;
    }
    else if (subOp == 2 && !sithNet_isServer)
    {
        if (NETMSG_IN_LEFT(pMsg) < (intptr_t)(4 + sizeof(rdVector3) * 2))
            return 0;
        int32_t secIdx = NETMSG_POPS32();
        rdVector3 pos = NETMSG_POPVEC3();
        rdVector3 pyr = NETMSG_POPVEC3();
        SithSector* pSec = sithSector_GetPtrFromIdx(secIdx);
        if (pSec)
            jkCoop_TeleportLocalPlayerTo(pSec, &pos, &pyr);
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
            sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[camIdx]);
            return 1;
        }
        case JK_COOP_CUT_ACTOR_LOCK:
        {
            if (NETMSG_IN_LEFT(pMsg) < 5)
                return 0;
            uint32_t lockFlags = NETMSG_POPU32();
            uint8_t bClear = NETMSG_POPU8();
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
            if (pSec)
            {
                rdVector3 safePos = pos;
                SithSector* pSafeSec = pSec;
                jkCoop_FindOffsetAroundSpot(sithPlayer_g_pLocalPlayerThing, pSec, &pos, &safePos, &pSafeSec, 0);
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
    if (op == JK_COOP_VERB_SET_GRAVITY)
    {
        if (NETMSG_IN_LEFT(pMsg) < 4)
            return 0;
        flex32_t g = NETMSG_POPF32();
        if (sithWorld_g_pCurrentWorld)
            sithWorld_g_pCurrentWorld->gravity = (flex_t)g;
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
            if (f1 == 0.0f)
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

static int jkCoop_ProcessReady(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 13)
        return 0;

    uint8_t subOp = NETMSG_POPU8();
    uint8_t pIdx = NETMSG_POPU8();
    uint8_t stage = NETMSG_POPU8();
    uint8_t released = NETMSG_POPU8();
    uint8_t skipReq = NETMSG_POPU8();
    uint32_t readyMask = NETMSG_POPU32();
    uint32_t connectedMask = NETMSG_POPU32();

    if (subOp == 3)
        return 1; // keepalive heartbeat

    if (!sithNet_isServer && pMsg->netMsg.idx != sithNet_serverNetId)
        return 0;

    if (subOp == 2)
    {
        if (jkCoop_IsCutsceneSyncEnabled())
        {
            s_ready.cutsceneSkipRequested = 1;
            if (sithNet_isServer)
                jkCoop_SendReadyPacket(-1, 2);
        }
        return 1;
    }

    if (sithNet_isServer && subOp == 1)
    {
        if (pIdx >= JKPLAYER_NUM_INFOS || pIdx >= jkPlayer_maxPlayers ||
            !(jkPlayer_playerInfos[pIdx].flags & 1) ||
            jkPlayer_playerInfos[pIdx].playerNetId != (uint32_t)pMsg->netMsg.idx)
            return 0;
        s_ready.playerStages[pIdx] = stage;
        if (readyMask & (1u << pIdx))
            s_ready.readyMask |= (1u << pIdx);
        else
            s_ready.readyMask &= ~(1u << pIdx);
        s_ready.connectedMask = jkCoop_ComputeConnectedMask();
        if (jkCoop_AreAllPlayersReady())
            s_ready.released = 1;
        jkCoop_SendReadyPacket(-1, 0);
        return 1;
    }

    if (!sithNet_isServer && subOp == 0)
    {
        s_ready.active = 1;
        s_ready.readyMask = readyMask;
        s_ready.connectedMask = connectedMask;
        if (pIdx < 32)
            s_ready.playerStages[pIdx] = stage;
        if (released)
            s_ready.released = 1;
        if (skipReq)
            s_ready.cutsceneSkipRequested = 1;
        return 1;
    }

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
        if (pIdx >= JKPLAYER_NUM_INFOS || pIdx >= jkPlayer_maxPlayers ||
            jkPlayer_playerInfos[pIdx].playerNetId != (uint32_t)pMsg->netMsg.idx)
            return 0;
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

static int jkCoop_ProcessSkillTarget(SithMessage* pMsg)
{
    if (!sithNet_isServer)
        return 1;

    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 16)
        return 0;

    int32_t targetGuid = NETMSG_POPS32();
    int32_t senderGuid = NETMSG_POPS32();
    int32_t skillId = NETMSG_POPS32();
    flex32_t param = NETMSG_POPF32();

    SithThing* pTarget = sithThing_GetGuidThing(targetGuid);
    SithThing* pSender = sithThing_GetGuidThing(senderGuid);
    if (!pTarget || !pSender || !pTarget->pCog)
        return 0;

    sithCog_SendMessageEx(
        pTarget->pCog,
        SITH_MESSAGE_SKILL,
        SENDERTYPE_THING,
        pTarget->idx,
        SENDERTYPE_THING,
        pSender->idx,
        0,
        (flex_t)skillId,
        (flex_t)param,
        0.0,
        0.0);
    return 1;
}

// An enemy sleeps until it's on the screen for the first time (sithRender_RenderThing). Only the
// host's game has their minds, so the ones that a guest met alone stood there asleep until somebody
// hurt them. A guest's game says whom it has seen, and the host's wakes them.
void jkCoop_ThingSeen(const SithThing* pThing)
{
    if (!jkCoop_IsActive() || sithNet_isServer || !pThing || pThing->type != SITH_THING_ACTOR || pThing->controlType != SITH_CT_AI)
        return;

    NETMSG_START;
    NETMSG_PUSHS32((int32_t)pThing->guid);
    NETMSG_END(DSS_COOP_SEEN);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_serverNetId, 1, 1);
}

static int jkCoop_ProcessSeen(SithMessage* pMsg)
{
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 4 || !sithWorld_g_pCurrentWorld)
        return 0;

    SithThing* pThing = sithThing_GetGuidThing(NETMSG_POPS32());
    if (!pThing || pThing->type != SITH_THING_ACTOR || pThing->controlType != SITH_CT_AI || !pThing->actor)
        return 0;
    pThing->actor->flags &= ~SITHAI_MODE_SLEEPING;
    return 1;
}

// Who may send what. The host owns the campaign's state: a joiner takes it from
// the host alone, and the host from nobody. Only quest items, warp requests
// (CHECKPOINT), Force powers on enemies and which enemies they see (SEEN) go
// from a joiner to the host.
// READY and VOTE check their senders themselves. A saved game's records have no
// sender. What comes in from outside always has one (sithMessage_ProcessMessages).
static int jkCoop_SenderAllowed(const SithMessage* pMsg)
{
    if (!pMsg->netMsg.idx)
        return 1;

    int isFromHost = !sithNet_isServer && (int)pMsg->netMsg.idx == (int)sithNet_serverNetId;

    switch (pMsg->netMsg.cogMsgId)
    {
        case DSS_COOP_CONFIG:
        case DSS_COOP_GOAL:
        case DSS_COOP_CUTSCENE:
        case DSS_COOP_LEVEL_VERB:
            return isFromHost;
        case DSS_COOP_SHARED_INV:
        case DSS_COOP_CHECKPOINT:
            return sithNet_isServer || isFromHost;
        case DSS_COOP_SEEN:
            return sithNet_isServer;
        default:
            return 1;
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
        case DSS_COOP_CHECKPOINT:   return jkCoop_ProcessCheckpoint(pMsg);
        case DSS_COOP_CUTSCENE:     return jkCoop_ProcessCutscene(pMsg);
        case DSS_COOP_LEVEL_VERB:   return jkCoop_ProcessLevelVerb(pMsg);
        case DSS_COOP_READY:        return jkCoop_ProcessReady(pMsg);
        case DSS_COOP_VOTE:         return jkCoop_ProcessVote(pMsg);
        case DSS_COOP_SKILL_TARGET: return jkCoop_ProcessSkillTarget(pMsg);
        case DSS_COOP_SEEN:         return jkCoop_ProcessSeen(pMsg);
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
