#include "jkCoopStart.h"

#include "Cog/sithCog.h"
#include "Devices/sithComm.h"
#include "Devices/sithSoundMixer.h"
#include "Dss/sithMulti.h"
#include "Engine/sithCamera.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopActor.h"
#include "Gameplay/jkCoopShow.h"
#include "Gameplay/jkCoopVerbs.h"
#include "General/stdHashtbl.h"
#include "World/jkPlayer.h"
#include "World/sithThing.h"
#include "World/sithTrackThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

#include <string.h>

#define JK_COOP_KEPT_GROW (32u * 1024u)

// How long the level can have gone on while the messages waited: in a game that
// watches a minute and more (stdComm_WSRelay_FeedFrame's keyframes).
#define JK_COOP_LATE_MAX_MS (180u * 1000u)
#define JK_COOP_LATE_STEP (0.05)
#define JK_COOP_LATE_MIN_STEP (0.005)

// What becomes of a message that comes before the level's start scripts have run.
enum
{
    JK_COOP_MSG_NOW  = 0,
    JK_COOP_MSG_KEEP = 1,
    JK_COOP_MSG_DROP = 2,
};

// The messages kept, one after another as they came: the header, with the time
// it came (jkCoopStart_Clock), and the data.
static uint8_t* s_pKept = NULL;
static uint32_t s_keptUsed = 0;
static uint32_t s_keptSize = 0;
static uint32_t s_keptMs = 0;   // when the first of them came

static int s_bRunning = 0;
static int s_bLevelStarts; // initial startup broadcast, on the host as well as its guests
static int s_bCatchingUp = 0;
static int s_savedOut = 0; // sithMessage_g_outputstream

// The scene that opens the mission.
static const sithCog* s_pSceneCog = NULL; // the start script that holds this game's player for it
static int s_bSceneOver = 0;              // the host's game said so while this one came in

static uint32_t jkCoopStart_KeptLen(uint32_t msgSize)
{
    return (uint32_t)sizeof(net_msg) + ((msgSize + 3u) & ~3u);
}

static int32_t jkCoopStart_S32(const SithMessage* pMsg, uint32_t at)
{
    int32_t val = -1;
    if (pMsg->netMsg.msg_size >= at + sizeof(val))
        _memcpy(&val, (const uint8_t*)pMsg->pktData + at, sizeof(val));
    return val;
}

static int32_t jkCoopStart_S16(const SithMessage* pMsg, uint32_t at)
{
    int16_t val = -1;
    if (pMsg->netMsg.msg_size >= at + sizeof(val))
        _memcpy(&val, (const uint8_t*)pMsg->pktData + at, sizeof(val));
    return val;
}

static int jkCoopStart_IsPlayer(const SithThing* pThing)
{
    return pThing && pThing->type == SITH_THING_PLAYER;
}

// What is said about a player goes on as in any match, also while they join: the
// start scripts do nothing to players, and their own games keep telling.
static int jkCoopStart_AboutGuid(int32_t guid)
{
    return jkCoopStart_IsPlayer(sithThing_GetGuidThing(guid)) ? JK_COOP_MSG_NOW : JK_COOP_MSG_KEEP;
}

// These name a thing by its guid after a -2, and by its place otherwise.
static int jkCoopStart_AboutRef(int32_t ref, int32_t guid)
{
    if (ref == -2)
        return jkCoopStart_AboutGuid(guid);
    return jkCoopStart_IsPlayer(sithThing_GetThingByIndex(ref)) ? JK_COOP_MSG_NOW : JK_COOP_MSG_KEEP;
}

static int jkCoopStart_Sort(const SithMessage* pMsg)
{
    switch (pMsg->netMsg.cogMsgId)
    {
        // About one thing.
        case DSS_THINGPOS:
        case DSS_DEATH:
        case DSS_DAMAGE:
        case DSS_SETTHINGMODEL:
        case DSS_PLAYKEY:
        case DSS_SYNCTHING:
        case DSS_PLAYKEYMODE:
        case DSS_STOPKEY:
        case DSS_DESTROYTHING:
        case DSS_JKSETWEAPONMESH:
            return jkCoopStart_AboutGuid(jkCoopStart_S32(pMsg, 0));
        case DSS_SYNCPUPPET:
            return jkCoopStart_AboutRef(jkCoopStart_S32(pMsg, 0), jkCoopStart_S32(pMsg, 4));
        case DSS_JKENABLESABER:
            return jkCoopStart_AboutRef(jkCoopStart_S16(pMsg, 0), jkCoopStart_S32(pMsg, 2));
        case DSS_SABERINFO3:
            return jkCoopStart_S16(pMsg, 0) ? JK_COOP_MSG_KEEP : JK_COOP_MSG_NOW; // an enemy's

        // About the level. Who stands on what waits too: that may be a thing
        // which this game has only then.
        case DSS_SECTORFLAGS:
        case DSS_SECTORSTATUS:
        case DSS_SURFACESTATUS:
        case DSS_SURFACE:
        case DSS_AISTATUS:
        case DSS_SENDTRIGGER:
        case DSS_THINGFULLDESC:
        case DSS_CREATETHING:
        case DSS_FIREPROJECTILE:
        case DSS_MOTS_NEW_1:
        case DSS_MOTS_NEW_2:
        case DSS_TAKEITEM1:
        case DSS_TAKEITEM2:
        case DSS_PATHMOVE:
        case DSS_SYNCTHINGATTACHMENT:
        case DSS_STOPSOUND:
        case DSS_COOP_LEVEL_VERB:
            return JK_COOP_MSG_KEEP;

        // A sound from somewhere in the level is over by then, unless it loops.
        // One that is heard everywhere is mostly somebody speaking.
        case DSS_PLAYSOUND:
        {
            int32_t flags = jkCoopStart_S32(pMsg, 0);
            if ((flags & SITHSOUNDFLAG_LOOP) || !(flags & (SITHSOUNDFLAG_ABSOLUTE | SITHSOUNDFLAG_FOLLOWSTHING)))
                return JK_COOP_MSG_KEEP;
            return JK_COOP_MSG_DROP;
        }
        case DSS_PLAYSOUNDMODE:
            return JK_COOP_MSG_DROP;
        case DSS_COOP_SHOW:
            return jkCoopShow_IsLasting(pMsg) ? JK_COOP_MSG_KEEP : JK_COOP_MSG_DROP;

        // The join itself, chat, scores, the players' looks, and the scripts'
        // variables, which come before their start. The party's keys and goals
        // are theirs, not the level's.
        default:
            return JK_COOP_MSG_NOW;
    }
}

// The time in the host's game: of the message at hand, or bNow. A match that is
// watched plays the feed's. Who joins gets the level as it was at one moment
// (sithMulti_Update), and nothing of what happens after it until they're in: all
// of that is as old as the first of it. By the time each part came in, the ground
// that rises under the falling ship had left behind what stands on it.
static uint32_t jkCoopStart_Clock(int bNow)
{
    return bNow || !s_keptUsed ? stdPlatform_GetTimeMsec() : s_keptMs;
}

static int jkCoopStart_Keep(const SithMessage* pMsg)
{
    uint32_t size = pMsg->netMsg.msg_size;
    if (size > sizeof(pMsg->pktData))
        return 0;

    uint32_t len = jkCoopStart_KeptLen(size);
    if (s_keptUsed + len > s_keptSize)
    {
        uint32_t newSize = s_keptUsed + len + JK_COOP_KEPT_GROW + s_keptSize / 2;
        uint8_t* pNew = (uint8_t*)SITH_REALLOC(s_pKept, newSize);
        if (!pNew)
            return 0;
        s_pKept = pNew;
        s_keptSize = newSize;
    }
    net_msg head = pMsg->netMsg;
    head.timeMs = jkCoopStart_Clock(0);
    if (!s_keptUsed)
        s_keptMs = head.timeMs;
    _memcpy(s_pKept + s_keptUsed, &head, sizeof(head));
    _memcpy(s_pKept + s_keptUsed + sizeof(net_msg), pMsg->pktData, size);
    s_keptUsed += len;
    return 1;
}

static int jkCoopStart_IsComingIn(void)
{
    return (g_submodeFlags & 8) != 0 && sithMulti_IsCoop() && !sithNet_isServer;
}

int jkCoopStart_Hold(const SithMessage* pMsg)
{
    if (!jkCoopStart_IsComingIn())
        return 0;

    switch (jkCoopStart_Sort(pMsg))
    {
        case JK_COOP_MSG_KEEP:
            return jkCoopStart_Keep(pMsg); // no memory: at once then, as it was
        case JK_COOP_MSG_DROP:
            return 1;
        default:
            return 0;
    }
}

static void jkCoopStart_Forget(void)
{
    if (s_pKept)
        SITH_FREE(s_pKept);
    s_pKept = NULL;
    s_keptUsed = 0;
    s_keptSize = 0;
}

void jkCoopStart_Reset(void)
{
    s_bLevelStarts = 0;
    if (s_bRunning)
        sithMessage_g_outputstream = s_savedOut;
    s_bRunning = 0;
    s_pSceneCog = NULL;
    s_bSceneOver = 0;
    jkCoopStart_Forget();
    jkCoopShow_Reset();
    jkCoopActor_Reset();
    jkCoopVerbs_Reset();
}

// A delayed continuation of a startup script can still be driving a lift after
// a guest joins. Only the host moves it once the initial broadcast is over.
int jkCoopStart_GoesOnFromStart(const sithCog* cog)
{
    const SithCamera* camera = sithCamera_g_pCurCamera;
    const int bInScene = jkGuiMultiplayer_mpcInfo.pCutsceneCog || (camera && camera->pPrimaryFocusThing != sithPlayer_g_pLocalPlayerThing);

    return sithMulti_IsCoop() && !s_bLevelStarts && !bInScene && cog->trigId == SITH_MESSAGE_STARTUP &&
        !(cog->flags & (SITH_COG_LOCAL | SITHCOG_NOSYNC));
}

int jkCoopStart_IsRunning(void)
{
    return s_bRunning;
}

int jkCoopStart_IsCatchingUp(void)
{
    return s_bCatchingUp;
}

void jkCoopStart_Begin(void)
{
    s_bLevelStarts = 1;
    s_pSceneCog = NULL;
    jkCoopShow_Reset();
    jkCoopActor_Reset();
    jkCoopVerbs_Reset();
    jkCoopVerbs_ShareOut();
    if (!sithMulti_IsCoop() || sithNet_isServer)
    {
        s_bSceneOver = 0;
        return;
    }

    s_bRunning = 1;
    s_savedOut = sithMessage_g_outputstream;
    sithMessage_g_outputstream = 0;

    // The host's things go into the places they have there. Not into those,
    // then, what the scripts make here.
    for (uint32_t at = 0; at < s_keptUsed; )
    {
        net_msg head;
        _memcpy(&head, s_pKept + at, sizeof(head));
        if (head.cogMsgId == DSS_THINGFULLDESC && head.msg_size >= 2)
        {
            int16_t idx;
            _memcpy(&idx, s_pKept + at + sizeof(head), sizeof(idx));
            if (idx >= 0 && idx < sithWorld_g_pCurrentWorld->numThingsLoaded
                && !sithWorld_g_pCurrentWorld->aThings[idx].type)
                sithThing_TakeThingIndex(idx);
        }
        at += jkCoopStart_KeptLen(head.msg_size);
    }
}

void jkCoopStart_StopScript(sithCog* pCog)
{
    pCog->script_running = 0;
    pCog->callDepth = 0;
    pCog->flags &= ~(SITH_COG_PULSE_SET | SITH_COG_TIMER_SET);
}

// A start script that sleeps goes on in every game. That's right for nearly all
// of them (what Kyle says as a mission begins), but these change the level
// afterwards, or begin a sound that stays. Whoever comes in later would have it
// all once more: a second wind, or an engine that never stops, of a ship that
// left long ago. So the host's game does it, and tells the others.
void jkCoopStart_ScriptsRan(void)
{
    s_bLevelStarts = 0;
    static const char* const aScripts[] = {
        "06_hidethings1.cog", "08_elev4.cog", "11_sound.cog",
        "s4l3_shipsgalore.cog", // Mysteries of the Sith
    };

    if (!sithMulti_IsCoop())
        return;

    for (size_t i = 0; i < sizeof(aScripts) / sizeof(aScripts[0]); ++i)
    {
        const void* pScript = stdHashtbl_Find(sithCog_g_pHashtable, aScripts[i]);
        if (!pScript)
            continue;
        for (uint32_t j = 0; j < sithWorld_g_pCurrentWorld->numCogs; ++j)
        {
            sithCog* pCog = &sithWorld_g_pCurrentWorld->aCogs[j];
            if ((const void*)pCog->pScript != pScript || !pCog->script_running)
                continue;
            if (sithNet_isServer)
                pCog->trigId = SITH_MESSAGE_TIMER; // what it does from here on is told (COG_SHOULD_SYNC)
            else
                jkCoopStart_StopScript(pCog);
        }
    }
}

// The droid in the air that a scene is seen from, or NULL: one of the level's own
// things (their guid is their place), not one that came into its place since.
static SithThing* jkCoopStart_FindSceneDroid(void)
{
    SithThing* pThing = jkCoop_IsWatching() ? jkCoop_GetSceneFocus() : sithCamera_g_aCameras[0].pPrimaryFocusThing;
    return pThing && pThing->type == SITH_THING_COG && pThing->guid == pThing->idx ? pThing : NULL;
}

// The scene is over for this game's player: what its script would have done at
// the end of it.
static void jkCoopStart_EndScene(void)
{
    sithCog* pCog = (sithCog*)s_pSceneCog;
    s_pSceneCog = NULL;
    if (!pCog)
        return;

    jkCoopStart_StopScript(pCog);
    sithSoundMixer_SetMusicVol(1.0);
    SithThing* pDroid = jkCoopStart_FindSceneDroid();
    if (pDroid)
        sithThing_DestroyThing(pDroid);
    jkCoop_SetSceneFocus(NULL);

    SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;
    if (!pPlayer)
        return;
    pPlayer->actorParams.flags &= ~JK_COOP_ACTOR_LOCK_MASK;
    if (jkCoop_IsWatching())
        return;
    sithCamera_SetCameraFocus(&sithCamera_g_aCameras[0], pPlayer, NULL);
    jkCoop_GiveOwnView();
}

// The level went on in the host's game for msec: its lifts and the like, and the
// time that what lies about has left. Everything else is told as it happens.
static void jkCoopStart_MoveOn(uint32_t msec)
{
    if (!msec || msec > JK_COOP_LATE_MAX_MS)
        return;

    for (int i = 0; i <= sithWorld_g_pCurrentWorld->numThings; ++i)
    {
        SithThing* pThing = &sithWorld_g_pCurrentWorld->aThings[i];
        if (!pThing->type || pThing->type == SITH_THING_PLAYER || (pThing->flags & SITH_TF_DESTROYED))
            continue;
        if (pThing->msecLifeLeft > 0)
            pThing->msecLifeLeft = (uint32_t)pThing->msecLifeLeft > msec ? pThing->msecLifeLeft - (int)msec : 1;
        if (pThing->moveType != SITH_MT_PATH || !pThing->sector || (pThing->flags & SITH_TF_DISABLED))
            continue;

        // Not past the end of a leg in one step: the rest of it would be lost.
        flex_t left = msec * 0.001;
        while (left > 0.0 && (pThing->trackParams.flags & 3) && !(pThing->trackParams.flags & 0x80))
        {
            flex_t step = JK_COOP_LATE_STEP;
            if ((pThing->trackParams.flags & 1) && pThing->trackParams.field_1C < step)
                step = pThing->trackParams.field_1C;
            if (step < JK_COOP_LATE_MIN_STEP)
                step = JK_COOP_LATE_MIN_STEP;
            if (step > left)
                step = left;
            sithTrackThing_Tick(pThing, step);
            left -= step;
        }
    }
}

void jkCoopStart_End(void)
{
    if (!s_bRunning)
        return;

    sithMessage_g_outputstream = s_savedOut;
    s_bRunning = 0;

    if (s_keptUsed)
    {
        // As it was when these came: some are taken from the host only then.
        // And at the pace they came: a lift is where it is by now.
        uint32_t bComingIn = g_submodeFlags & 8;
        g_submodeFlags |= 8;
        s_bCatchingUp = 1;
        net_msg head;
        uint32_t ms = s_keptMs;
        for (uint32_t at = 0; at < s_keptUsed; )
        {
            _memcpy(&head, s_pKept + at, sizeof(head));
            jkCoopStart_MoveOn(head.timeMs - ms);
            ms = head.timeMs;
            sithComm_netMsgTmp.netMsg = head;
            _memcpy(sithComm_netMsgTmp.pktData, s_pKept + at + sizeof(head), head.msg_size);
            at += jkCoopStart_KeptLen(head.msg_size);
            sithMessage_Dispatch(&sithComm_netMsgTmp);
        }
        jkCoopStart_MoveOn(jkCoopStart_Clock(1) - ms);
        s_bCatchingUp = 0;
        if (!bComingIn)
            g_submodeFlags &= ~8;
        sithThing_LoadPostProcess(); // which places are free now
    }
    jkCoopStart_Forget();

    if (s_bSceneOver)
        jkCoopStart_EndScene();
    s_bSceneOver = 0;
}

void jkCoopStart_NoteLock(const sithCog* pCog, const SithThing* pThing, int bClear)
{
    if (!sithMulti_IsCoop() || !pCog || pThing != sithPlayer_g_pLocalPlayerThing)
        return;

    if (!bClear)
    {
        if (pCog->trigId == SITH_MESSAGE_STARTUP && !(pCog->flags & SITH_COG_LOCAL))
            s_pSceneCog = pCog;
        return;
    }
    if (pCog != s_pSceneCog)
        return;

    // It ends by itself: the script gives the camera back.
    s_pSceneCog = NULL;
    if (sithNet_isServer)
        jkCoopStart_TellScene(-1);
}

int jkCoopStart_IsScene(void)
{
    return s_pSceneCog != NULL;
}

void jkCoopStart_SceneOver(void)
{
    if (sithNet_isServer)
        return;
    if (jkCoopStart_IsComingIn() || s_bRunning)
        s_bSceneOver = 1;
    else
        jkCoopStart_EndScene();
}

void jkCoopStart_TellScene(int idTo)
{
    if (!s_pSceneCog)
        jkCoop_SendSceneOver(idTo);
}
