#include "jkCoopFoes.h"

#include "AI/sithAI.h"
#include "Devices/sithComm.h"
#include "Dss/sithDSSThing.h"
#include "Dss/sithMulti.h"
#include "Gameplay/jkCoopStart.h"
#include "Gameplay/sithTime.h"
#include "General/stdMath.h"
#include "Primitives/rdVector.h"
#include "World/sithThing.h"
#include "jk.h"

// At most this often.
#define JK_COOP_FOES_POS_MS   100
#define JK_COOP_FOES_STATE_MS 500
#define JK_COOP_FOES_FALL_MS  250
// What still moves after so long, something adrift in water say, less often.
#define JK_COOP_FOES_DRIFTS_MS (8u * 1000u)
#define JK_COOP_FOES_DRIFT_MS  2000
// The original levels have up to 637 things, and a few more starting places.
#define JK_COOP_FOES_FALLS 1024
// The reminders.
#define JK_COOP_FOES_POS_AGAIN_MS   4000
#define JK_COOP_FOES_STATE_AGAIN_MS 10000

// A message holds up to so much, which still goes through the network in one
// piece: for each enemy a byte that says how long its part is, and what
// sithDSSThing_Pos would send.
#define JK_COOP_FOES_BYTES    1000
#define JK_COOP_FOES_MIN_PART 32
#define JK_COOP_FOES_MAX_PART 64

typedef struct JkCoopFoePlace
{
    rdVector3 position;
    rdVector3 lvec;
    rdVector3 uvec;
    rdVector3 vel;
    rdVector3 angVel;
    int32_t aOther[3];
} JkCoopFoePlace;

typedef struct JkCoopFoeState
{
    int32_t a[9];
} JkCoopFoeState;

// What everybody was last told of an enemy, and when (0: nothing yet).
typedef struct JkCoopFoe
{
    uint32_t guid;
    uint32_t posMs;
    uint32_t stateMs;
    JkCoopFoePlace place;
    JkCoopFoeState state;
} JkCoopFoe;

// A body or an item, by its place in the level: since when it has been on its way
// (0: it lies, and where is told), and when that was last told.
typedef struct JkCoopFall
{
    uint32_t guid;
    uint32_t sinceMs;
    uint32_t toldMs;
} JkCoopFall;

static JkCoopFoe s_aFoes[SITHAI_MAX_ACTORS];
static JkCoopFall s_aFalls[JK_COOP_FOES_FALLS];
static uint32_t s_tickMs;
static int s_bTick;

static uint8_t s_aBytes[JK_COOP_FOES_BYTES];
static int s_numBytes;

void jkCoopFoes_Reset(void)
{
    _memset(s_aFoes, 0, sizeof(s_aFoes));
    _memset(s_aFalls, 0xFF, sizeof(s_aFalls));
    s_tickMs = 0;
    s_bTick = 0;
    s_numBytes = 0;
}

static uint32_t jkCoopFoes_Now(void)
{
    return sithTime_g_msecGameTime ? sithTime_g_msecGameTime : 1;
}

static JkCoopFoe* jkCoopFoes_Of(const SithThing* pThing)
{
    JkCoopFoe* pFoe = &s_aFoes[pThing->actor - sithAI_actors];
    if (pFoe->guid != pThing->guid) // another one was in its place
    {
        _memset(pFoe, 0, sizeof(*pFoe));
        pFoe->guid = pThing->guid;
    }
    return pFoe;
}

// What sithDSSThing_Pos says.
static JkCoopFoePlace jkCoopFoes_PlaceOf(const SithThing* pThing)
{
    JkCoopFoePlace place;
    _memset(&place, 0, sizeof(place));
    place.position = pThing->position;
    place.lvec = pThing->orient.lvec;
    place.uvec = pThing->orient.uvec;
    place.aOther[0] = pThing->sector ? pThing->sector->id : -1;
    place.aOther[1] = pThing->attach_flags;
    if (pThing->moveType == SITH_MT_PHYSICS)
    {
        place.vel = pThing->physicsParams.vel;
        place.angVel = pThing->physicsParams.angularVelocity;
        place.aOther[2] = pThing->physicsParams.flags;
    }
    return place;
}

// What sithDSSThing_UpdateState says apart from the place. That it's in view of
// the host's player is nobody else's business.
static JkCoopFoeState jkCoopFoes_StateOf(SithThing* pThing)
{
    JkCoopFoeState state;
    state.a[0] = pThing->jkFlags;
    state.a[1] = pThing->collide;
    state.a[2] = pThing->flags & ~SITH_TF_INCAMFOV;
    state.a[3] = pThing->renderData.curGeoMode;
    state.a[4] = pThing->puppet ? pThing->puppet->field_0 : 0;
    state.a[5] = pThing->puppet ? pThing->puppet->field_4 : 0;
    state.a[6] = (int32_t)(pThing->light * 256.0);
    state.a[7] = pThing->actorParams.flags;
    state.a[8] = pThing->moveType == SITH_MT_PHYSICS ? pThing->physicsParams.flags : 0;
    return state;
}

static int jkCoopFoes_IsApart(const rdVector3* pA, const rdVector3* pB, flex_t by)
{
    return stdMath_Fabs(pA->x - pB->x) > by || stdMath_Fabs(pA->y - pB->y) > by || stdMath_Fabs(pA->z - pB->z) > by;
}

// One that neither moves nor thinks (a script switched its mind off) needs no
// reminders. The others only have to hear where it stopped.
static int jkCoopFoes_IsPosNews(const JkCoopFoe* pFoe, const SithThing* pThing, int bFollow)
{
    if (!pFoe->posMs)
        return bFollow;
    if (bFollow && jkCoopFoes_Now() - pFoe->posMs >= JK_COOP_FOES_POS_AGAIN_MS)
        return 1;

    const JkCoopFoePlace now = jkCoopFoes_PlaceOf(pThing);
    const JkCoopFoePlace* pTold = &pFoe->place;
    return _memcmp(now.aOther, pTold->aOther, sizeof(now.aOther))
        || jkCoopFoes_IsApart(&now.position, &pTold->position, 0.002)
        || jkCoopFoes_IsApart(&now.lvec, &pTold->lvec, 0.01)
        || jkCoopFoes_IsApart(&now.uvec, &pTold->uvec, 0.01)
        || jkCoopFoes_IsApart(&now.vel, &pTold->vel, 0.02)
        || jkCoopFoes_IsApart(&now.angVel, &pTold->angVel, 1.0);
}

static int jkCoopFoes_IsStateNews(const JkCoopFoe* pFoe, SithThing* pThing)
{
    if (!pFoe->stateMs)
        return 1;

    const uint32_t ago = jkCoopFoes_Now() - pFoe->stateMs;
    if (ago < JK_COOP_FOES_STATE_MS)
        return 0;
    if (ago >= JK_COOP_FOES_STATE_AGAIN_MS)
        return 1;

    const JkCoopFoeState now = jkCoopFoes_StateOf(pThing);
    return _memcmp(&now, &pFoe->state, sizeof(now)) != 0;
}

void jkCoopFoes_Begin(void)
{
    s_bTick = sithTime_g_msecGameTime - s_tickMs >= JK_COOP_FOES_POS_MS;
    if (s_bTick)
        s_tickMs = sithTime_g_msecGameTime;
}

void jkCoopFoes_Look(SithAIControlBlock* pActor, int bThought)
{
    SithThing* pThing = pActor->thing;
    if (!pActor->pClass || !pThing
        || (pThing->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED))
        || pThing->actorParams.health <= 0.0
        || (pActor->flags & SITHAI_MODE_SLEEPING))
        return;

    const JkCoopFoe* pFoe = jkCoopFoes_Of(pThing);
    int flags = 0;
    if (s_bTick)
    {
        // Scripts switch an enemy's own mind off and send it where they want
        // it: guards on their rounds, people in a scene.
        int bFollow = (pActor->flags & (SITHAI_MODE_MOVING | SITHAI_MODE_TURNING)) != 0
            || (pThing->moveType == SITH_MT_PHYSICS && !rdVector_IsZero3(&pThing->physicsParams.vel))
            || (!(pActor->flags & SITHAI_MODE_DISABLED) && (bThought || (pActor->flags & SITHAI_MODE_ACTIVE)));
        if (jkCoopFoes_IsPosNews(pFoe, pThing, bFollow))
            flags |= SITHTHING_SYNC_POS;
    }
    if (bThought && jkCoopFoes_IsStateNews(pFoe, pThing))
        flags |= SITHTHING_SYNC_STATE;
    if (flags)
        sithThing_SyncThing(pThing, flags);
}

void jkCoopFoes_TellState(SithThing* pThing)
{
    sithDSSThing_UpdateState(pThing, -1, 1);
    if (pThing->actor)
    {
        JkCoopFoe* pFoe = jkCoopFoes_Of(pThing);
        pFoe->state = jkCoopFoes_StateOf(pThing);
        pFoe->stateMs = jkCoopFoes_Now();
    }
}

void jkCoopFoes_TellPos(SithThing* pThing)
{
    if (!sithDSSThing_WritePos(pThing))
        return;

    const int size = sithComm_netMsgTmp.netMsg.msg_size;
    s_aBytes[s_numBytes++] = size;
    _memcpy(&s_aBytes[s_numBytes], sithComm_netMsgTmp.pktData, size);
    s_numBytes += size;
    if (s_numBytes + 1 + JK_COOP_FOES_MAX_PART > JK_COOP_FOES_BYTES)
        jkCoopFoes_Send();

    if (pThing->type == SITH_THING_ACTOR && pThing->actor)
    {
        JkCoopFoe* pFoe = jkCoopFoes_Of(pThing);
        pFoe->place = jkCoopFoes_PlaceOf(pThing);
        pFoe->posMs = jkCoopFoes_Now();
    }
}

int jkCoopFoes_IsLeftToFall(const SithThing* pThing)
{
    return pThing->moveType == SITH_MT_PHYSICS
        && (pThing->type == SITH_THING_CORPSE || pThing->type == SITH_THING_ITEM
            || (pThing->type == SITH_THING_ACTOR && pThing->actorParams.health <= 0.0));
}

// What stands still in the air only starts to fall.
static int jkCoopFoes_HasLanded(const SithThing* pThing)
{
    return pThing->attach_flags || (pThing->sector->flags & SITH_SECTOR_UNDERWATER)
        || !(pThing->physicsParams.flags & SITH_PF_USEGRAVITY);
}

void jkCoopFoes_LookAtWhatFalls(void)
{
    const uint32_t nowMs = jkCoopFoes_Now();
    for (int i = 0; i <= sithWorld_g_pCurrentWorld->numThings && i < JK_COOP_FOES_FALLS; ++i)
    {
        SithThing* pThing = &sithWorld_g_pCurrentWorld->aThings[i];
        if (!pThing->type || !jkCoopFoes_IsLeftToFall(pThing) || !pThing->sector || (pThing->flags & (SITH_TF_DESTROYED | SITH_TF_DISABLED)))
            continue;

        // Who has just died, or what somebody dropped, can land before the next
        // look at it: where that lies is told in any case. The level's own items
        // have lain there in every game from the start.
        JkCoopFall* pFall = &s_aFalls[i];
        if (pFall->guid != pThing->guid)
        {
            pFall->guid = pThing->guid;
            pFall->sinceMs = pThing->type != SITH_THING_ITEM || (pThing->guid >> 16) != 0 ? nowMs : 0;
            pFall->toldMs = 0;
        }

        if (!rdVector_IsZero3(&pThing->physicsParams.vel))
        {
            if (!pFall->sinceMs)
            {
                pFall->sinceMs = nowMs;
                pFall->toldMs = 0;
            }
            const uint32_t every = nowMs - pFall->sinceMs < JK_COOP_FOES_DRIFTS_MS ? JK_COOP_FOES_FALL_MS : JK_COOP_FOES_DRIFT_MS;
            if (!pFall->toldMs || nowMs - pFall->toldMs >= every)
            {
                pFall->toldMs = nowMs;
                jkCoopFoes_TellPos(pThing);
            }
        }
        else if (pFall->sinceMs && jkCoopFoes_HasLanded(pThing))
        {
            pFall->sinceMs = 0;
            // Moving items share the lossy batch. There may never be another
            // update once one settles, so send its resting place reliably,
            // ahead of the attachment to a moving platform.
            jkCoopFoes_Send();
            sithDSSThing_Pos(pThing, -1, 1);
            // On a lift, say, which is somewhere else in each game on its way.
            if (pThing->attach_flags & SITH_ATTACH_THINGFACE)
                sithDSSThing_Attachment(pThing, -1, 1, 1);
        }
    }
}

void jkCoopFoes_Send(void)
{
    if (!s_numBytes)
        return;

    NETMSG_START;
    _memcpy((void*)craftingPacket, s_aBytes, s_numBytes);
    craftingPacket += s_numBytes;
    s_numBytes = 0;
    NETMSG_END(DSS_COOP_FOES);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 0);
}

int jkCoopFoes_Process(SithMessage* pMsg)
{
    static uint8_t aBytes[JK_COOP_FOES_BYTES];
    static SithMessage one;

    // What an enemy's move sets off here may send messages of its own, from the
    // same buffer as this one came in.
    const int numBytes = pMsg->netMsg.msg_size;
    if (numBytes > (int)sizeof(aBytes))
        return 0;
    _memcpy(aBytes, pMsg->pktData, numBytes);
    one.netMsg = pMsg->netMsg;
    one.netMsg.cogMsgId = DSS_THINGPOS;
    one.netMsg.msgId = 0;

    for (int at = 0; at < numBytes; )
    {
        const int size = aBytes[at++];
        if (size < JK_COOP_FOES_MIN_PART || size > JK_COOP_FOES_MAX_PART || size > numBytes - at)
            return 0;
        one.netMsg.msg_size = size;
        _memcpy(one.pktData, &aBytes[at], size);
        at += size;
        if (!jkCoopStart_Hold(&one))
            sithMessage_Dispatch(&one);
    }
    return 1;
}
