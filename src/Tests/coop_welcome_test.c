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
static char16_t announced[16];
#define jk_snwprintf(out, n, fmt, name) memcpy(announced, (name), sizeof(announced))
#define sithConsole_PrintWString(...) (++notices)
#define sithStrTable_GetUniStringWithFallback(...) NULL
#define sithCog_BroadcastMessage(...) (++joined)
static SithMessage received;
static void sendState(void)
{
    ++states;
    // A join replies through the same packet buffer as the incoming roster.
    memset(&received, 0, sizeof(received));
}
#define sithDSSThing_UpdateState(...) sendState()
#define jkCoop_NotifyPlayerCountChanged() (++changes)
#define sithPlayer_ShowPlayer(slot, id) show(slot, id)
#define sithThing_LoadPostProcess() assert(0)
#define sithPlayer_SetLocalPlayer(...) assert(0)
#define sithPlayer_ResetPalEffects() assert(0)
#define sithEvent_RegisterTask(...) assert(0)
#define sithMessage_StopProcessMessages() assert(0)
#define stdPlatform_GetTimeMsec() 123
#define sithComm_ForgetSender(...) ((void)0)
#define sithComm_ForgetRecipient(...) ((void)0)
#define sithDSSThing_ForgetRemovedGuidsForSlot(...) ((void)0)
#define sithConsole_AlertSound() ((void)0)
#define sithSoundClass_StopSound(...) ((void)0)
#define sithPlayer_Startup(...) ((void)0)
#undef _strncpy
#define _strncpy strncpy
static int sithMulti_quitGameState, sithMulti_multiModeFlags;
static uint32_t sithMulti_msecQuitGameTime, sithNet_dword_8C4BA8;
static int sithNet_MultiModeFlags, sithNet_serverNetId;
static int16_t sithNet_teamScore[5];
#define PLATFORM_JKZONE 1
static int stdComm_JKZone_bActive, synced, welcomed;
void sithMulti_SyncPlayers(int to, int flags)
{
    assert(flags == 1 && to == 3 && !(jkPlayer_playerInfos[1].flags & 1));
    synced = to;
}
void sithMulti_SendWelcome(int id, int slot, int to)
{
    assert(synced == id && slot == 1 && jkPlayer_playerInfos[slot].playerNetId == id);
    welcomed = to;
}
#include "welcome.inc"

static void checkRoster(void)
{
    SithPlayer *p = &jkPlayer_playerInfos[1];
    // LEAVEJOIN header, inactive seat 0, active seat 1, inactive seat 2.
    uint8_t packet[10 + 4 + 34 + 4] = {0};
    packet[4] = 1; // server
    packet[8] = 3; // seats
    uint8_t *seat = packet + 10 + 4;
    seat[0] = 5;
    seat[4] = 3;
    memcpy(seat + 8, "NewGuestName123", 16); // full name field including terminator
    seat[32] = 57; // score
    seat[34] = 2; // next seat's flags
    p->flags = 0;
    p->player_name[0] = p->player_name[15] = 'X';
    memcpy(received.pktData, packet, sizeof(packet));
    received.netMsg.msg_size = sizeof(packet);
    assert(sithMulti_ProcessSyncPlayers(&received));
    assert(!memcmp(announced, u"NewGuestName123", sizeof(u"NewGuestName123")));
    assert(p->score == 57 && jkPlayer_playerInfos[2].flags == 2);
    assert(notices == 3 && calls == 4);
    memcpy(received.pktData, packet, sizeof(packet));
    received.netMsg.msg_size = sizeof(packet);
    assert(sithMulti_ProcessSyncPlayers(&received));
    assert(notices == 3 && calls == 4); // duplicate update

    // A departure must still use the name of the previous occupant.
    seat[0] = 4;
    seat[4] = 0;
    seat[8] = 0;
    memcpy(received.pktData, packet, sizeof(packet));
    received.netMsg.msg_size = sizeof(packet);
    announced[0] = 0;
    assert(sithMulti_ProcessSyncPlayers(&received));
    assert(!memcmp(announced, u"NewGuestName123", sizeof(u"NewGuestName123")));
    assert(notices == 4 && calls == 4);
}

static void checkHostWelcome(void)
{
    SithPlayer *p = &jkPlayer_playerInfos[1];
    sithNet_isServer = 1;
    for (int zone = 0; zone <= 1; ++zone)
        for (campaign = 0; campaign <= 1; ++campaign)
        {
            stdComm_JKZone_bActive = zone;
            synced = welcomed = joined = states = notices = changes = calls = 0;
            p->flags = 4;
            p->playerNetId = 0;
            sithMulti_CompleteJoin(1, 3);
            if (zone && campaign)
            {
                assert(welcomed == -1 && (p->flags & 1));
                assert(calls == 1 && notices == 1 && states == 1 && joined == 1);
                // The sync loop notifies the ready/vote system on completion.
                assert(changes == 0);
            }
            else
            {
                assert(welcomed == 3 && !(p->flags & 1));
                assert(calls == 0 && notices == 0 && joined == 0);
            }
        }
}

int main(void)
{
    SithPlayer *p = &jkPlayer_playerInfos[1];
    SithMessage message = {0};
    const int32_t ids[] = {1, 2};
    memcpy(message.pktData, ids, sizeof(ids));
    memcpy((uint8_t*)message.pktData + sizeof(ids), u"Guest", sizeof(u"Guest"));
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
    assert(!memcmp(announced, u"Guest", sizeof(u"Guest")));

    // A guest sees the arrival without making host decisions.
    p->flags = 0;
    sithNet_isServer = 0;
    assert(sithMulti_ProcessWelcome(&message));
    assert(notices == 2 && calls == 3 && states == 3 && joined == 2 && changes == 2);
    checkRoster();
    checkHostWelcome();
    puts("PASS one activation per seat, quiet party transition and correct roster names on reuse");
    return 0;
}
