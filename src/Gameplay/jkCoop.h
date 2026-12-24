#ifndef _GAMEPLAY_JKCOOP_H
#define _GAMEPLAY_JKCOOP_H

#include "types.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// "JKCP" wire metadata header for GNSInfoPacket and JKZone session entry tails.
// Layout (16 bytes, little-endian, appended after "JKMD" on JKZone):
//   [0..3]   "JKCP" magic ('J','K','C','P')
//   [4]      protocolVersion (uint8_t, currently 1)
//   [5]      difficulty (uint8_t, 0=Easy, 1=Medium, 2=Hard)
//   [6..7]   metaFlags (uint16_t LE, reserved/session flags)
//   [8..11]  rules (uint32_t LE, JK_COOP_RULE_* bitmask)
//   [12..15] reserved (uint32_t LE, 0 in v1)
#define JK_COOP_MAGIC_0           'J'
#define JK_COOP_MAGIC_1           'K'
#define JK_COOP_MAGIC_2           'C'
#define JK_COOP_MAGIC_3           'P'
#define JK_COOP_MAGIC_U32         (0x50434B4Au)
#define JK_COOP_PROTOCOL_VERSION  (1u)
#define JK_COOP_META_WIRE_SIZE    (16u)
#define JK_COOP_META_HEX_SIZE     (JK_COOP_META_WIRE_SIZE * 2u)

#define JK_COOP_METAFLAG_MOTS     (0x0001u)
#define JK_COOP_METAFLAG_FROMSAVE (0x0002u)

typedef struct jkCoopSessionConfig
{
    uint8_t protocolVersion;
    uint8_t difficulty;     // 0 = Easy, 1 = Medium, 2 = Hard
    uint16_t metaFlags;     // JK_COOP_METAFLAG_*
    uint32_t rules;         // JK_COOP_RULE_* bitmask
    uint32_t reserved;
} jkCoopSessionConfig;

typedef struct jkCoopCheckpoint
{
    int valid;
    int32_t sectorIdx;
    rdVector3 pos;
    rdVector3 pyr;
    uint32_t seq;
} jkCoopCheckpoint;

typedef enum jkCoopCutsceneOp
{
    JK_COOP_CUT_CAMERA_FOCUS   = 1,
    JK_COOP_CUT_CURRENT_CAMERA = 2,
    JK_COOP_CUT_ACTOR_LOCK     = 3,
    JK_COOP_CUT_PARTY_TELEPORT = 4,
    JK_COOP_CUT_MOTS_BEGIN     = 5,
    JK_COOP_CUT_MOTS_END       = 6,
} jkCoopCutsceneOp;

typedef enum jkCoopLevelVerbOp
{
    JK_COOP_VERB_JUMP_TO_FRAME    = 1,
    JK_COOP_VERB_ROTATE           = 3,
    JK_COOP_VERB_PATH_PAUSE       = 4,
    JK_COOP_VERB_PATH_RESUME      = 5,
    JK_COOP_VERB_CLEAR_PHYS_FLAGS = 6,
    JK_COOP_VERB_THING_LIGHT      = 7,
    JK_COOP_VERB_AMPUTATE_JOINT   = 8,
    JK_COOP_VERB_PARSE_ARG        = 11,
    JK_COOP_VERB_SET_GRAVITY      = 12,
    JK_COOP_VERB_BUBBLE           = 13,
} jkCoopLevelVerbOp;

typedef enum jkCoopIntermissionStage
{
    JK_COOP_STAGE_NONE     = 0,
    JK_COOP_STAGE_TALLY    = 1,
    JK_COOP_STAGE_FORCE    = 2,
    JK_COOP_STAGE_VOTE     = 3,
    JK_COOP_STAGE_CUTSCENE = 4,
    JK_COOP_STAGE_READY    = 5,
} jkCoopIntermissionStage;

typedef enum jkCoopStoryVoteChoice
{
    JK_COOP_VOTE_NONE  = 0,
    JK_COOP_VOTE_LIGHT = 1, // gotoA
    JK_COOP_VOTE_DARK  = 2, // gotoB
} jkCoopStoryVoteChoice;

typedef struct jkCoopVoteState
{
    int active;
    int resolved;
    int lightVotes;
    int darkVotes;
    int totalVoters;
    int localVote;      // jkCoopStoryVoteChoice
    int hostVote;       // jkCoopStoryVoteChoice
    int winner;         // jkCoopStoryVoteChoice
    uint8_t playerVotes[32];
} jkCoopVoteState;

typedef struct jkCoopReadyState
{
    int active;
    int released;
    int cutsceneSkipRequested;
    uint32_t readyMask;
    uint32_t connectedMask;
    uint8_t playerStages[32];
} jkCoopReadyState;

// Lifecycle & session configuration
void jkCoop_Startup(void);
void jkCoop_Shutdown(void);
void jkCoop_ResetSession(void);
void jkCoop_ResetLevelState(void);

void jkCoop_InitDefaultConfig(jkCoopSessionConfig* pOut);
void jkCoop_GetSessionConfig(jkCoopSessionConfig* pOut);
void jkCoop_SetSessionConfig(const jkCoopSessionConfig* pCfg);
void jkCoop_ApplySessionConfig(const jkCoopSessionConfig* pCfg);
void jkCoop_SendSessionConfig(int idTo);

uint32_t jkCoop_GetRules(void);
void jkCoop_SetRules(uint32_t rules);
int jkCoop_HasRule(uint32_t ruleFlag);
int jkCoop_GetDifficulty(void);
void jkCoop_SetDifficulty(int diff);
// Plays on the session's difficulty until jkCoop_ResetSession gives the player's
// own settings back. The profile reads and writes its own meanwhile.
void jkCoop_UseSessionDifficulty(void);
int jkCoop_GetProfileDifficulty(void);
void jkCoop_SetProfileDifficulty(int diff);

// "JKCP" wire metadata encode/decode (GNS & JKZone)
size_t jkCoop_EncodeMeta(const jkCoopSessionConfig* pCfg, uint8_t* pOut, size_t outCap);
int jkCoop_DecodeMeta(const uint8_t* pBuf, size_t len, jkCoopSessionConfig* pOut);
int jkCoop_FindAndDecodeMeta(const uint8_t* pBuf, size_t len, jkCoopSessionConfig* pOut);
size_t jkCoop_EncodeMetaHex(const jkCoopSessionConfig* pCfg, char* pOutHex, size_t outCap);
int jkCoop_DecodeMetaFromTailHex(const char* pTailHex, jkCoopSessionConfig* pOut);

// Co-op mode, rule & player-skin queries
int jkCoop_IsActive(void);
int jkCoop_IsFriendlyFireAllowed(void);
int jkCoop_IsClassicWipeEnabled(void);
int jkCoop_IsEnemyScalingEnabled(void);
int jkCoop_IsCustomSkinsAllowed(void);
int jkCoop_IsCutsceneSyncEnabled(void);
int jkCoop_IsHostCheatsAllowed(void);
int jkCoop_IsForceAlignmentLocked(void);
int jkCoop_GetActivePlayerCount(void);

int jkCoop_GetUseCampaignDefaultSkin(void);
void jkCoop_SetUseCampaignDefaultSkin(int bDefault);
const char* jkCoop_GetSelectedSkinModel(void);
const char* jkCoop_GetSelectedSkinSoundClass(void);
void jkCoop_SetSelectedSkinModel(const char* pModel3do, const char* pSndClass);
const char* jkCoop_GetCampaignHeroModel(void);
const char* jkCoop_GetEffectivePlayerModel(void);
const char* jkCoop_GetEffectivePlayerSoundClass(void);

// Enemy/boss HP scaling, Co-op enemy-kill scoreboard & party alive queries
int jkCoop_IsBossActor(const SithThing* pThing);
flex_t jkCoop_ComputeEnemyHealthScale(int numPlayers, int bIsBoss);
int jkCoop_ComputeActorKillScoreDelta(const SithThing* pVictim);
void jkCoop_OnActorKilled(SithThing* pVictim, SithThing* pKiller);
void jkCoop_SetRescaleCallback(void (*fnRescale)(int numPlayers));
void jkCoop_NotifyPlayerCountChanged(void);

int jkCoop_HasAnyLivingPlayer(void);
SithThing* jkCoop_GetAnyLivingPlayerThing(void);
flex_t jkCoop_GetPartyAliveHealthFallback(const SithThing* pQueriedThing);

// Shared quest inventory & objectives
int jkCoop_IsSharedQuestBin(int binIdx);
void jkCoop_SyncSharedInv(int binIdx, flex_t amt, int flags, int bAvailable, int idTo);
void jkCoop_SyncGoalFlags(int goalIdx, int flags, int bClear, int idTo);
void jkCoop_SyncGoalBase(int goalBase, int idTo);
void jkCoop_SyncAllSharedStateTo(int idTo);

// A guest's level as the host sent it, around what its own scripts do as it starts
struct sithCog;
int jkCoop_GoesOnFromStart(const struct sithCog* cog);
void jkCoop_KeepLevel(void);
void jkCoop_SettleLevel(void);
void jkCoop_SettleRestoredLevel(void);

// Cutscene, camera, party teleport, level-verb & AI SkillTarget fan-out
void jkCoop_BroadcastCameraFocus(int cameraIdx, SithThing* pFocusThing);
void jkCoop_BroadcastCurrentCamera(int cameraIdx);
void jkCoop_BroadcastActorLockFlags(uint32_t lockFlags, int bClear);
void jkCoop_BroadcastPartyTeleport(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr);
void jkCoop_BroadcastMotsCutscene(int bBegin, int bStartup);
void jkCoop_SendLevelVerbThing(int op, SithThing* pThing, int i0, int i1, flex_t f0, flex_t f1, const rdVector3* pVec);
void jkCoop_SendLevelVerbParseArg(SithThing* pThing, const char* pArgs);
void jkCoop_SendLevelVerbGravity(flex_t gravity);
void jkCoop_SendRunningKeysTo(int idTo);
void jkCoop_SendSkillTarget(SithThing* pTarget, SithThing* pSender, int skillId, flex_t param);
void jkCoop_ThingSeen(const SithThing* pThing);
int jkCoop_IsLeftToFall(const SithThing* pThing);

// Checkpoints, teammate-safe respawn, Classic Wipe & /warp unstuck
void jkCoop_RecordCheckpoint(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr);
void jkCoop_RecordCheckpointFromThing(SithThing* pThing);
int jkCoop_GetLatestCheckpoint(jkCoopCheckpoint* pOut);
void jkCoop_NoteLocalDeath(const SithThing* pKiller);
int jkCoop_FindSafeRespawnSpot(SithThing* pDeadPlayer, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr);
int jkCoop_WarpToHostOrTeammate(SithThing* pPlayer);
void jkCoop_RequestWarpToHost(void);
void jkCoop_CheckPartyWipe(void);
void jkCoop_Tick(void);

// End-level debounce & bIsAPath preservation
int jkCoop_ShouldAcceptEndLevel(int bIsAPath);
void jkCoop_OnEndLevel(int bIsAPath);
int jkCoop_GetPendingEndLevelPath(void);
void jkCoop_SetPendingEndLevelPath(int bIsAPath);

// SP campaign loadout persistence & kyle/mara init_multi_* guard
void jkCoop_SnapshotCarryoverLoadout(void);
int jkCoop_HasCarryoverLoadout(void);
void jkCoop_RestoreCarryoverLoadout(SithThing* pPlayerThing);
void jkCoop_CaptureLevelBaselineLoadout(SithThing* pPlayerThing);
void jkCoop_SyncLevelBaselineTo(int idTo);
void jkCoop_GuardNewPlayerBegin(SithThing* pPlayerThing);
void jkCoop_GuardNewPlayerEnd(SithThing* pPlayerThing);

// Inter-level network-pumped Ready Barrier & Story-Only Party Vote
void jkCoop_PumpNetwork(void);
void jkCoop_SetIntermissionUiHooks(int (*fnReady)(int bIsHost), int (*fnStoryVote)(void));
void jkCoop_IntermissionBegin(int stage);
void jkCoop_IntermissionEnd(void);
void jkCoop_SetLocalReady(int bReady, int stage);
void jkCoop_RequestCutsceneSkip(void);
int jkCoop_IsCutsceneSkipped(void);
int jkCoop_AreAllPlayersReady(void);
void jkCoop_GetReadyState(jkCoopReadyState* pOut);
void jkCoop_HostReleaseBarrier(void);
int jkCoop_IsBarrierReleased(void);
int jkCoop_RunIntermissionReady(void);

void jkCoop_StoryVoteBegin(void);
void jkCoop_StoryVoteCast(int playerIdx, int choice);
void jkCoop_StoryVoteSubmitLocal(int choice);
int jkCoop_StoryVoteResolve(int lightVotes, int darkVotes, int hostVote);
void jkCoop_GetVoteState(jkCoopVoteState* pOut);
int jkCoop_RunStoryVote(void);

// DSS dispatcher & gamesave integration
int jkCoop_ProcessMessage(SithMessage* pMsg);
void jkCoop_SaveState(void);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOP_H
