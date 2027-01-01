#include "jkCoopAlert.h"

#include "AI/sithAIAwareness.h"
#include "Devices/sithComm.h"
#include "Dss/sithMulti.h"
#include "Engine/sithRender.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopActor.h"
#include "Gameplay/sithPlayer.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "jk.h"

// In one message. What doesn't fit is told with the next.
#define JK_COOP_MAX_SEEN 128

// The things this game's player has seen since the last message.
static int32_t s_aSeen[JK_COOP_MAX_SEEN];
static int s_numSeen;

void jkCoopAlert_Reset(void)
{
    s_numSeen = 0;
}

void jkCoopAlert_Saw(SithThing* pThing)
{
    if (!pThing || !sithMulti_IsCoop() || sithNet_isServer || jkCoop_IsWatching())
        return;
    // Enemies, and what a script waits for somebody to see.
    if (pThing->controlType != SITH_CT_AI && !(pThing->flags & SITH_TF_CAPTURED))
        return;

    if (s_numSeen < JK_COOP_MAX_SEEN)
        s_aSeen[s_numSeen++] = pThing->guid;
    else
        pThing->flags &= ~SITH_TF_INCAMFOV; // the next frame is another first time
}

void jkCoopAlert_Tick(void)
{
    if (!s_numSeen)
        return;

    NETMSG_START;
    NETMSG_PUSHU8(s_numSeen);
    for (int i = 0; i < s_numSeen; ++i)
        NETMSG_PUSHS32(s_aSeen[i]);
    NETMSG_END(DSS_COOP_SEEN);
    s_numSeen = 0;
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithNet_serverNetId, 1, 1);
}

int jkCoopAlert_Process(SithMessage* pMsg)
{
    if (!sithWorld_g_pCurrentWorld)
        return 0;
    NETMSG_IN_START(pMsg);
    if (NETMSG_IN_LEFT(pMsg) < 1)
        return 0;
    int num = NETMSG_POPU8();
    if (NETMSG_IN_LEFT(pMsg) < num * (int)sizeof(int32_t))
        return 0;

    // A script that waits for it is about who saw it.
    jkCoopActor_SetSender((int)sithPlayer_GetPlayerNum(pMsg->netMsg.idx));
    for (int i = 0; i < num; ++i)
    {
        SithThing* pThing = sithThing_GetGuidThing(NETMSG_POPS32());
        if (pThing && !(pThing->flags & (SITH_TF_INCAMFOV | SITH_TF_DISABLED | SITH_TF_DESTROYED)))
            sithRender_FirstSight(pThing);
    }
    jkCoopActor_SetSender(-1);
    return 1;
}

static int jkCoopAlert_IsHosts(void)
{
    return sithMulti_IsCoop() && sithNet_isServer;
}

void jkCoopAlert_Shot(SithThing* pShooter)
{
    if (jkCoopAlert_IsHosts() && pShooter->type == SITH_THING_PLAYER)
        sithAIAwareness_CreateTransmittingEvent(pShooter->sector, &pShooter->position, 1, 4.0, pShooter);
}

// The sounds that enemies hear: a player's own, and those of doors and lifts.
void jkCoopAlert_FarSound(SithThing* pThing, flex_t radius)
{
    if (!jkCoopAlert_IsHosts())
        return;

    int bHeard = pThing->type == SITH_THING_PLAYER;
    if (!bHeard && pThing->moveType == SITH_MT_PATH)
    {
        for (int i = 0; i < JKPLAYER_NUM_INFOS && !bHeard; ++i)
            bHeard = jkCoopActor_IsLiving(i)
                && rdVector_Dist3(&jkPlayer_playerInfos[i].pLocalPlayer->position, &pThing->position) <= radius;
    }
    if (bHeard)
        sithAIAwareness_CreateTransmittingEvent(pThing->sector, &pThing->position, 0, radius * 0.6, pThing);
}
