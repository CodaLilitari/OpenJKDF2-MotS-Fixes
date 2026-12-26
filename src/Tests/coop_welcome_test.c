// Every client can announce itself twice. A returning teammate still needs
// one active player, one JOIN callback and one ready/vote update on the host.
#include "Dss/sithMulti.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int notices, joined, changes, calls, states;
static int campaign = 1;
static SithThing guest;
SithPlayer jkPlayer_playerInfos[JKPLAYER_NUM_INFOS];
uint32_t jkPlayer_maxPlayers = 4, sithTime_g_msecGameTime = 123;
int sithNet_isServer = 1, sithNet_bSyncScores, g_submodeFlags, stdComm_dplayIdSelf = 1;
static uint32_t sithMulti_aParty[JKPLAYER_NUM_INFOS];
static int sithMulti_numParty, sithMulti_bPartyOver;

static int show(int slot, int id)
{
    SithPlayer *p = &jkPlayer_playerInfos[slot];
    if (!p->pLocalPlayer)
        return 0;
    p->flags |= 1;
    p->playerNetId = id;
    return 1;
}
static void onJoin(void) { ++calls; }
static void (*sithMulti_pfNewPlayerJoinedCallback)(void) = onJoin;

#undef _wcsncpy
#define _wcsncpy(dst, src, len) memcpy(dst, src, (len) * sizeof(char16_t))
#define sithMulti_IsCoop() campaign
#define sithMulti_verbosePrintf(...) ((void)0)
#define jk_snwprintf(...) ((void)0)
#define sithConsole_PrintWString(...) (++notices)
#define sithStrTable_GetUniStringWithFallback(...) NULL
#define sithCog_BroadcastMessage(...) (++joined)
#define sithDSSThing_UpdateState(...) (++states)
#define jkCoop_NotifyPlayerCountChanged() (++changes)
#define sithPlayer_ShowPlayer(slot, id) show(slot, id)
#define sithThing_LoadPostProcess() assert(0)
#define sithPlayer_SetLocalPlayer(...) assert(0)
#define sithPlayer_ResetPalEffects() assert(0)
#define sithEvent_RegisterTask(...) assert(0)
#define sithMessage_StopProcessMessages() assert(0)
#include "welcome.inc"

int main(void)
{
    SithPlayer *p = &jkPlayer_playerInfos[1];
    SithMessage message = {0};
    const int32_t ids[] = {1, 2};
    memcpy(message.pktData, ids, sizeof(ids));
    memcpy(message.pktData + sizeof(ids), u"Guest", sizeof(u"Guest"));
    message.netMsg.msg_size = 40;
    message.netMsg.idx = 1;
    p->pLocalPlayer = &guest;
    p->playerNetId = ids[1];
    p->flags = 1;
    sithMulti_RememberParty();
    p->flags = 0;
    assert(sithMulti_ProcessWelcome(&message));
    assert(sithMulti_ProcessWelcome(&message));
    assert((p->flags & 1) && p->playerNetId == ids[1]);
    assert(p->msecLastCommTime == sithTime_g_msecGameTime);
    assert(notices == 0 && calls == 1 && joined == 1 && states == 1);
    assert(sithNet_bSyncScores && changes == 1);

    // A subsequent reuse of the ID is a different arrival.
    p->flags = 0;
    assert(sithMulti_ProcessWelcome(&message));
    assert(notices == 1 && calls == 2 && joined == 2 && changes == 2);

    // A guest sees the arrival without making host decisions.
    p->flags = 0;
    sithNet_isServer = 0;
    assert(sithMulti_ProcessWelcome(&message));
    assert(notices == 2 && calls == 3 && states == 3 && joined == 2 && changes == 2);
    puts("PASS one activation per seat, quiet party transition and fresh join on reuse");
    return 0;
}
