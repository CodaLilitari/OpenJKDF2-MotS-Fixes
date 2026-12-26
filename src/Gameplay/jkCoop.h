#ifndef _GAMEPLAY_JKCOOP_H
#define _GAMEPLAY_JKCOOP_H

#include "types.h"
#include "jkCoopProtocol.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// "JKCP" wire metadata header for GNSInfoPacket and JKZone session entry tails.
// Layout (16 bytes, little-endian, appended after "JKMD" on JKZone):
//   [0..3]   "JKCP" magic ('J','K','C','P')
//   [4]      protocolVersion (uint8_t, JK_COOP_PROTOCOL_VERSION)
//   [5]      difficulty (uint8_t, 0=Easy, 1=Medium, 2=Hard)
//   [6..7]   metaFlags (uint16_t LE, reserved/session flags)
//   [8..11]  rules (uint32_t LE, JK_COOP_RULE_* bitmask)
//   [12..15] reserved (uint32_t LE, 0)
#define JK_COOP_MAGIC_0           'J'
#define JK_COOP_MAGIC_1           'K'
#define JK_COOP_MAGIC_2           'C'
#define JK_COOP_MAGIC_3           'P'
#define JK_COOP_MAGIC_U32         (0x50434B4Au)
#define JK_COOP_META_WIRE_SIZE    (16u)
#define JK_COOP_META_HEX_SIZE     (JK_COOP_META_WIRE_SIZE * 2u)

#define JK_COOP_METAFLAG_MOTS     (0x0001u)
#define JK_COOP_METAFLAG_FROMSAVE (0x0002u) // Desktop can also start from a local save.
#define JK_COOP_METAFLAG_DARK     (0x0004u) // The party is on the dark side's missions.

// What a DSS_COOP_CHECKPOINT message says, by its first byte.
#define JK_COOP_CHECKPOINT_SYNC    (0) // the host's: where the party comes back
#define JK_COOP_CHECKPOINT_WARP    (1) // a joiner's: bring me to the others
#define JK_COOP_CHECKPOINT_WARP_TO (2) // the host's answer
#define JK_COOP_CHECKPOINT_FIGHTS  (3) // the host's: who is in a fight

// How many can play a campaign together, and what a host starts with.
#define JK_COOP_MAX_PLAYERS       (16)
#define JK_COOP_DEFAULT_PLAYERS   (4)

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

// How a level's script holds a player still for a scene.
#define JK_COOP_ACTOR_LOCK_MASK \
    (SITH_AF_IMMOBILE | SITH_AF_CONTROLSDISABLED | SITH_AF_NOIDLECAMERA | SITH_AF_FREEZE_MOVEMENT)

typedef enum jkCoopCutsceneOp
{
    JK_COOP_CUT_CAMERA_FOCUS   = 1,
    JK_COOP_CUT_CURRENT_CAMERA = 2,
    JK_COOP_CUT_ACTOR_LOCK     = 3,
    JK_COOP_CUT_PARTY_TELEPORT = 4,
    JK_COOP_CUT_MOTS_BEGIN     = 5,
    JK_COOP_CUT_MOTS_END       = 6,
    JK_COOP_CUT_OPENING_OVER   = 7, // the scene that opens the mission (jkCoopStart.c)
} jkCoopCutsceneOp;

typedef enum jkCoopLevelVerbOp
{
    JK_COOP_VERB_JUMP_TO_FRAME    = 1,
    JK_COOP_VERB_ROTATE_PIVOT     = 2,
    JK_COOP_VERB_ROTATE           = 3,
    JK_COOP_VERB_PATH_PAUSE       = 4,
    JK_COOP_VERB_PATH_RESUME      = 5,
    JK_COOP_VERB_CLEAR_PHYS_FLAGS = 6,
    JK_COOP_VERB_THING_LIGHT      = 7,
    JK_COOP_VERB_AMPUTATE_JOINT   = 8,
    JK_COOP_VERB_SURFACE_ANIM     = 9,
    JK_COOP_VERB_SLIDE_WALL       = 10,
    JK_COOP_VERB_PARSE_ARG        = 11,
    JK_COOP_VERB_SET_GRAVITY      = 12,
    JK_COOP_VERB_BUBBLE           = 13,
    JK_COOP_VERB_ANIM_SYNC        = 14, // around the running surface animations (sithSurface_CoopSyncTo)
    JK_COOP_VERB_LAID_BY          = 15, // whose a mine is that lies there already
    JK_COOP_VERB_SET_OFF          = 16, // a mine or charge that goes off now; also from a joiner to the host
    JK_COOP_VERB_WEIGHT           = 17, // a script makes something heavier or lighter
} jkCoopLevelVerbOp;

typedef enum jkCoopIntermissionStage
{
    JK_COOP_STAGE_NONE     = 0,
    JK_COOP_STAGE_TALLY    = 1,
    JK_COOP_STAGE_FORCE    = 2,
    JK_COOP_STAGE_VOTE     = 3,
    JK_COOP_STAGE_CUTSCENE = 4,
    JK_COOP_STAGE_READY    = 5,
    JK_COOP_STAGE_AWAY     = 6, // nothing heard of them for a while
} jkCoopIntermissionStage;

// The steps between two missions. The episode has a video before the results,
// after them, or both.
typedef enum jkCoopIntermissionStep
{
    JK_COOP_STEP_MISSION_END  = 0, // its video, the vote for light or dark
    JK_COOP_STEP_RESULTS      = 1, // the results, Force powers; all wait at its end
    JK_COOP_STEP_NEXT_MISSION = 2, // its video; all wait at its end
} jkCoopIntermissionStep;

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
    uint32_t endMs;     // when the host ends it, or 0: not yet known
    uint8_t playerVotes[32];
} jkCoopVoteState;

typedef struct jkCoopReadyState
{
    int active;
    int released;
    int place;         // which mission ended and the step since (jkCoop_PlaceOf)
    int hostPlace;     // the host's, as far as this game knows
    uint32_t readyMask;
    uint32_t connectedMask;
    uint32_t leftMask; // the host's: whom it doesn't wait for, as it went on without them or they're away
    uint8_t playerStages[32];
} jkCoopReadyState;

// Lifecycle & session configuration
void jkCoop_Startup(void);
void jkCoop_Shutdown(void);
void jkCoop_ResetSession(void);
void jkCoop_ResetLevelState(void);
// Which start of a level this is, one more with each: a mission played over
// again is the same map in the same row of the episode.
int jkCoop_GetLevelStart(void);

void jkCoop_InitDefaultConfig(jkCoopSessionConfig* pOut);
void jkCoop_GetSessionConfig(jkCoopSessionConfig* pOut);
void jkCoop_SetSessionConfig(const jkCoopSessionConfig* pCfg);
void jkCoop_ApplySessionConfig(const jkCoopSessionConfig* pCfg);
void jkCoop_SendSessionConfig(int idTo);
void jkCoop_SetDarkSide(int bDark);
int jkCoop_IsDarkSide(void);

uint32_t jkCoop_GetRules(void);
void jkCoop_SetRules(uint32_t rules);
int jkCoop_HasRule(uint32_t ruleFlag);
int jkCoop_IsCustomSkinsAllowed(void);
// Whether teammates' names are shown over their heads (jkHudNames.c): the host's
// choice for everybody. A host whose game doesn't know them yet doesn't say, and
// then they are.
int jkCoop_AreNamesOn(void);
void jkCoop_SetNamesOn(int bOn);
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
// Whether this game watches a campaign from its room's feed, without a player
// in it (stdComm_WSRelay_bViewer).
int jkCoop_IsWatching(void);
// What a level's scene has its camera on while it runs, for who watches, or
// NULL.
SithThing* jkCoop_GetSceneFocus(void);
void jkCoop_SetSceneFocus(const SithThing* pThing);
int jkCoop_IsFriendlyFireAllowed(void);
int jkCoop_AllowsContact(SithThing* pThing, SithThing* pOther, int searchFlags);
int jkCoop_IsCameraInside(const SithThing* pThing); // a player it isn't to show then
int jkCoop_MaySplash(const SithThing* pThing); // whether this thing makes a splash again already
int jkCoop_GetItemBackMs(const SithThing* pItem, int ms); // when a taken item is there again; ms: in the game itself
void jkCoop_HurryItem(SithThing* pItem); // the same for one whose time was set from outside
int jkCoop_IsClassicWipeEnabled(void);
int jkCoop_IsEnemyScalingEnabled(void);
int jkCoop_IsCutsceneSyncEnabled(void);
int jkCoop_IsHostCheatsAllowed(void);
int jkCoop_IsForceAlignmentLocked(void);
int jkCoop_GetActivePlayerCount(void);

// Enemy/boss HP scaling, Co-op enemy-kill scoreboard & party alive queries
int jkCoop_IsBossActor(const SithThing* pThing);
flex_t jkCoop_ComputeToughness(int numPlayers, int bIsBoss);
flex_t jkCoop_GetToughnessAgainst(SithThing* pVictim, SithThing* pSource);
int jkCoop_ComputeActorKillScoreDelta(const SithThing* pVictim);
void jkCoop_OnActorKilled(SithThing* pVictim, SithThing* pKiller);
void jkCoop_NotifyPlayerCountChanged(void);

int jkCoop_IsPlayerAlive(int playerNum);
int jkCoop_HasAnyLivingPlayer(void);
SithThing* jkCoop_GetAnyLivingPlayerThing(void);

// Shared quest inventory & objectives
int jkCoop_IsSharedQuestBin(int binIdx);
struct sithCog;
int jkCoop_SharesInvFrom(const struct sithCog* pCog);
void jkCoop_SyncSharedInv(int binIdx, flex_t amt, int flags, int bAvailable, int idTo);
void jkCoop_SyncGoalFlags(int goalIdx, int flags, int bClear, int idTo);
void jkCoop_SyncGoalBase(int goalBase, int idTo);
void jkCoop_SyncAllSharedStateTo(int idTo);
void jkCoop_GiveSharedBins(SithThing* pPlayerThing);

// Cutscene, camera, party teleport & level-verb fan-out
void jkCoop_BroadcastCameraFocus(int cameraIdx, SithThing* pFocusThing);
void jkCoop_BroadcastCurrentCamera(int cameraIdx);
void jkCoop_BroadcastActorLockFlags(uint32_t lockFlags, int bClear);
void jkCoop_FreeWhoIsBack(SithThing* pPlayer);
int jkCoop_IsHeldByScene(const SithThing* pThing, const SithThing* pBy);
void jkCoop_HeardFrom(int playerNum);
uint32_t jkCoop_GetHostGoneMs(void);
char16_t* jkCoop_GetAbortText(void);
void jkCoop_BroadcastPartyTeleport(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr);
void jkCoop_BroadcastMotsCutscene(int bBegin, int bStartup);
void jkCoop_SendSceneOver(int idTo);
void jkCoop_GiveOwnView(void);
void jkCoop_SendLevelVerbThing(int op, SithThing* pThing, int i0, int i1, flex_t f0, flex_t f1, const rdVector3* pVec);
void jkCoop_SendLevelVerbSurface(int op, SithSurface* pSurf, int i0, int i1, flex_t f0, flex_t f1, const rdVector3* pVec);
void jkCoop_SendLevelVerbParseArg(SithThing* pThing, const char* pArgs);
void jkCoop_SendLevelVerbGravity(flex_t gravity);
// Tells idTo, who comes in and has just been given a mine or a charge, whose it
// is: a teammate's doesn't hurt while friendly fire is off.
void jkCoop_SendLaidBy(SithThing* pThing, int idTo);
// Added: a mine that is touched or a charge that is hit goes off in every game
// at once. 0: not by this game's word.
int  jkCoop_SetOffCharge(SithThing* pWeapon, SithThing* pBy, int fuseMs);
// Tells idTo what a thing of the level weighs now: Jerec floats in the core
// because he weighs nothing. Who comes in is told only if a script changed it.
void jkCoop_SendWeight(SithThing* pThing, int idTo, int bOnlyChanged);
void jkCoop_SendAnimSync(int idTo, int bBegin);

// Checkpoints, teammate-safe respawn, Classic Wipe & /warp unstuck
void jkCoop_RecordCheckpoint(SithSector* pSector, const rdVector3* pPos, const rdVector3* pPyr);
void jkCoop_RecordCheckpointFromThing(SithThing* pThing);
int jkCoop_GetLatestCheckpoint(jkCoopCheckpoint* pOut);
void jkCoop_NoteLocalDeath(const SithThing* pPlayer, const SithThing* pKiller);
int jkCoop_FindSpotBeside(SithThing* pPlayer, int mate, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr);
int jkCoop_FindSafeRespawnSpot(SithThing* pDeadPlayer, SithSector** ppOutSector, rdVector3* pOutPos, rdVector3* pOutPyr);
int jkCoop_GetRespawnMate(void); // beside whom the last of those was, or -1
int jkCoop_WarpToHostOrTeammate(SithThing* pPlayer);
void jkCoop_RequestWarpToHost(void);
void jkCoop_CheckPartyWipe(void);
void jkCoop_Tick(void);

// End-level debounce & bIsAPath preservation
int jkCoop_ShouldAcceptEndLevel(int bIsAPath);
void jkCoop_OnEndLevel(int bIsAPath);
int jkCoop_GetPendingEndLevelPath(void);
void jkCoop_SetPendingEndLevelPath(int bIsAPath);

// Inter-level network-pumped Ready Barrier & Story-Only Party Vote
void jkCoop_PumpNetwork(void);
void jkCoop_SetIntermissionUiHooks(int (*fnReady)(int bIsHost, int bAfterVideo), int (*fnStoryVote)(void));
// The party has finished a mission, given by its place in the episode. What
// each player does until the next one begins is told by the step and the stage.
void jkCoop_MissionDone(int episodeIdx);
void jkCoop_IntermissionBegin(int step, int stage);
void jkCoop_IntermissionEnd(void);
void jkCoop_SetLocalReady(int bReady, int stage);
// Whether the others play the next mission already, while this player still
// watches the video before it.
int jkCoop_HasPartyGoneOn(void);
// The host's: a player of the party asks to join it, so they aren't on their
// way through the screens between two missions with the others.
void jkCoop_DontWaitFor(int netId);
int jkCoop_AreAllPlayersReady(void);
void jkCoop_GetReadyState(jkCoopReadyState* pOut);
void jkCoop_HostReleaseBarrier(void);
int jkCoop_IsBarrierReleased(void);
// Where the party waits for everybody: after the results and the Force powers,
// and after the video that opens the next mission. 0: the game is over.
int jkCoop_RunIntermissionReady(int bAfterVideo);

// Between two missions nobody has to click for the party to go on: a screen that
// a player leaves alone closes by itself, and a line on it says when.
#define JK_COOP_RESULTS_MS (20000) // the results
#define JK_COOP_LEFT_ALONE_MS (45000) // any other, since the player last did something there
int jkCoop_IsBetweenMissions(void);
// Whole seconds left until then, 0 once it's time. pKey: the text for the line,
// with the number and the word for seconds in it.
int jkCoop_SecondsUntil(uint32_t endMs, const char* pKey, char16_t* pOut, int num);

void jkCoop_StoryVoteBegin(void);
void jkCoop_StoryVoteCast(int playerIdx, int choice);
void jkCoop_StoryVoteSubmitLocal(int choice);
void jkCoop_StoryVoteClose(void);
int jkCoop_StoryVoteResolve(int lightVotes, int darkVotes, int hostVote);
void jkCoop_GetVoteState(jkCoopVoteState* pOut);
int jkCoop_RunStoryVote(void);

// DSS dispatcher
int jkCoop_ProcessMessage(SithMessage* pMsg);

// Host disk saves and the baseline sent to a new player.
void jkCoop_SaveState(void);
int jkCoop_RestoreRecord(SithMessage* pMsg);
void jkCoop_KeepLevel(void);
void jkCoop_SettleRestoredLevel(void);

#ifdef __cplusplus
}
#endif

#endif // _GAMEPLAY_JKCOOP_H
