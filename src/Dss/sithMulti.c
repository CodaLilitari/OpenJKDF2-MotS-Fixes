#include "sithMulti.h"

#include "Win95/stdComm.h"
#include "Gameplay/sithEvent.h"
#include "World/sithWorld.h"
#include "Gameplay/sithPlayer.h"
#include "Cog/sithCog.h"
#include "Engine/sithCollision.h"
#include "jk.h"
#include "General/sithStrTable.h"
#include "General/stdString.h"
#include "Devices/sithConsole.h"
#include "Dss/sithDSSThing.h"
#include "Dss/sithDSS.h"
#include "Dss/sithDSSCog.h"
#include "World/sithSoundClass.h"
#include "stdPlatform.h"
#include "World/sithSector.h"
#include "World/sithSurface.h"
#include "Main/sithMain.h"
#include "Main/Main.h"
#include "AI/sithAI.h"
#include "Devices/sithSoundMixer.h"
#include "Dss/jkDSS.h"
#include "Gameplay/jkRoleplayPure.h"
#ifdef PLATFORM_JKZONE
#include "Platform/Networking/JKZone/stdComm_JKZone.h"
#endif

#include "Devices/sithComm.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopStart.h"
#include "Gameplay/jkCoopShow.h"
#include "Gameplay/jkCoopVerbs.h"
#include "Main/jkEpisode.h"
#include "stdPlatform.h"

#define sithMulti_infoPrintf(fmt, ...) stdPlatform_Printf(fmt, ##__VA_ARGS__)
#define sithMulti_verbosePrintf(fmt, ...) if (Main_bVerboseNetworking) \
    { \
        stdPlatform_Printf(fmt, ##__VA_ARGS__);  \
    } \
    ;

static char16_t sithMulti_chatWStrTmp[256]; // Added

#define SITHMULTI_MAX_REMOVED_STATIC (2048)
static int sithMulti_aRemovedStaticThingsExt[SITHMULTI_MAX_REMOVED_STATIC];

// Whether this session is a campaign: hosted from Host Co-op, or joined on
// its JKCP record (stdComm_Open). The mode flag alone doesn't say so. A host
// who ticks Experimental Co-op under Advanced sets it too, and those rooms
// play as they did before campaigns.
static int sithMulti_bCampaign = 0;

int sithMulti_IsCampaign(void)
{
    return sithMulti_bCampaign;
}

int sithMulti_IsCoop(void)
{
    return sithNet_isMulti && sithMulti_bCampaign;
}

void sithMulti_SetCoopMode(int bEnable)
{
    sithMulti_bCampaign = !!bEnable;
    if (bEnable)
    {
        sithMulti_multiModeFlags |= (MULTIMODEFLAG_COOP | MULTIMODEFLAG_4);
        sithNet_MultiModeFlags |= (MULTIMODEFLAG_COOP | MULTIMODEFLAG_4);
    }
    else
    {
        sithMulti_multiModeFlags &= ~MULTIMODEFLAG_COOP;
        sithNet_MultiModeFlags &= ~MULTIMODEFLAG_COOP;
    }
}

void sithMulti_ClearCoopFlags(void)
{
    sithMulti_SetCoopMode(0);
}

void sithMulti_SetHandleridk(sithMultiHandler_t a1)
{
    sithMulti_pfNewPlayerJoinedCallback = a1;
}

void sithMulti_SendChat(const char *pStr, int arg0, int arg1)
{

    if (sithMulti_IsCoop() && pStr && (!__strcmpi(pStr, "/warp") || !__strcmpi(pStr, "/unstuck")))
    {
        jkCoop_RequestWarpToHost();
        return;
    }

    sithMulti_SendChatTo(pStr, arg0, arg1, -1);
}

void sithMulti_SendChatTo(const char *pStr, int arg0, int arg1, int idTo)
{
    uint32_t pStr_len; // esi

    pStr_len = strlen(pStr) + 1;
    if ( pStr_len >= 0x80 )
        pStr_len = 128;

    NETMSG_START;

    NETMSG_PUSHS32(arg0);
    NETMSG_PUSHS32(arg1);
    NETMSG_PUSHS32(pStr_len);
    NETMSG_PUSHSTR(pStr, pStr_len);

    NETMSG_END(DSS_CHAT);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

// MOTS altered
int sithMulti_ProcessChat(SithMessage *pMsg)
{
    // Added: 132 -> 256
    char v5[256];

    NETMSG_IN_START(pMsg);

    int arg0 = NETMSG_POPS32();
    int arg1 = NETMSG_POPS32();
    int arg2 = NETMSG_POPS32();

    // Added: the length counts the end of the string, so it's 1 at least, and
    // the speaker is a player's number, or below 0 for nobody.
    if ( arg2 < 1 || arg1 >= JKPLAYER_NUM_INFOS )
        return 0;
    if ( arg2 >= 0x80 )
        arg2 = 128;
    NETMSG_POPSTR(v5, arg2);
    v5[arg2 + 1] = 0;

    if ( arg1 < 0 )
        jk_snwprintf(sithMulti_chatWStrTmp, 256, u"%S", v5); // Added: char -> wchar
    else
        jk_snwprintf(sithMulti_chatWStrTmp, 256, u"%s says '%S'", jkPlayer_playerInfos[arg1].player_name, v5); // Added: char -> wchar
    sithConsole_AlertSound();
    sithConsole_PrintWString(sithMulti_chatWStrTmp); // Added: char -> wchar
    return 1;
}

HRESULT sithMulti_CreatePlayer(const char16_t *a1, const char16_t *a2, const char *a3, const char *a4, int maxPlayers, int sessionFlags, int multiModeFlags, int rate, int maxRank)
{
    HRESULT result; // eax
    jkMultiEntry multiEntry; // [esp+Ch] [ebp-F0h] BYREF

    _memset(&multiEntry, 0, sizeof(multiEntry));
    stdString_SafeWStrCopy(multiEntry.serverName, a1, 0x20);
    stdString_SafeStrCopy(multiEntry.episodeGobName, a3, 0x20);
    stdString_SafeStrCopy(multiEntry.mapJklFname, a4, 0x20);
    stdString_SafeWStrCopy(multiEntry.wPassword, a2, 0x20);
    multiEntry.maxPlayers = maxPlayers;
    idx_13b4_related = maxPlayers;
    multiEntry.maxRank = maxRank;
    if ( sithMulti_bCampaign )
        multiModeFlags |= MULTIMODEFLAG_COOP | MULTIMODEFLAG_4;
    multiEntry.multiModeFlags = multiModeFlags;
    multiEntry.tickRateMs = rate;
    multiEntry.sessionFlags = sessionFlags;
    if ( stdComm_dword_8321E0 )
        result = stdComm_seed_idk(&multiEntry);
    else
        result = stdComm_CreatePlayer(&multiEntry);
    if ( !result )
    {
        sithNet_dword_83262C = stdComm_dplayIdSelf;
        sithNet_dword_8C4BA8 = 0;
        sithNet_serverNetId = stdComm_dplayIdSelf;
        sithNet_isServer = 1;
        sithNet_isMulti = 1;
        sithNet_MultiModeFlags = multiModeFlags;
        sithMulti_multiModeFlags = multiModeFlags;
        sithMulti_multiplayerTimelimit = sithNet_multiplayer_timelimit;
        stdComm_dword_832204 = sithNet_scorelimit;
        sithNet_tickrate = rate;
        sithEvent_RegisterTask(2, sithMulti_CheckPlayers, rate, 1); // TODO enum
        result = 0;
    }
    return result;
}

// Added: who was in the campaign's mission before this one. Everybody takes a
// place again in each mission, and with 16 of them the first seconds of every
// one were a list of "has joined the game", which pushed the chat and the
// level's own words off the screen.
static uint32_t sithMulti_aParty[JKPLAYER_NUM_INFOS];
static int sithMulti_numParty = 0;
static int sithMulti_bPartyOver = 1; // the slots are still another game's

static void sithMulti_RememberParty(void)
{
    sithMulti_numParty = 0;
    if ( !sithMulti_IsCoop() || sithMulti_bPartyOver )
    {
        sithMulti_bPartyOver = 0;
        return;
    }
    for ( int i = 0; i < JKPLAYER_NUM_INFOS; ++i )
    {
        if ( (jkPlayer_playerInfos[i].flags & 1) != 0 && jkPlayer_playerInfos[i].playerNetId )
            sithMulti_aParty[sithMulti_numParty++] = jkPlayer_playerInfos[i].playerNetId;
    }
}

static int sithMulti_WasInParty(int id)
{
    for ( int i = 0; i < sithMulti_numParty; ++i )
    {
        if ( sithMulti_aParty[i] == (uint32_t)id )
        {
            sithMulti_aParty[i] = sithMulti_aParty[--sithMulti_numParty]; // once: they can leave, and somebody else get the number
            return 1;
        }
    }
    return 0;
}

int sithMulti_StartupServer()
{
    sithNet_MultiModeFlags = sithMulti_multiModeFlags;
    sithNet_scorelimit = stdComm_dword_832204;
    sithNet_multiplayer_timelimit = sithMulti_multiplayerTimelimit;
    sithMulti_RememberParty(); // Added
    for (uint32_t i = 0; i < 32; ++i )
    {
        sithPlayer_Reset(i);
        sithPlayer_Startup(i);
    }
    sithNet_teamScore[0] = 0;
    sithNet_teamScore[1] = 0;
    sithNet_teamScore[2] = 0;
    sithNet_teamScore[3] = 0;
    sithNet_teamScore[4] = 0;
    sithPlayer_ShowPlayer(0, stdComm_dplayIdSelf);
    sithPlayer_SetLocalPlayer(0);
    sithPlayer_ResetPalEffects();

    // Added: dedicated server
    if (jkGuiNetHost_bIsDedicated) {
        jkPlayer_playerInfos[0].flags = 6;
        jkPlayer_playerInfos[0].pLocalPlayer->flags |= SITH_TF_DISABLED;
        jkPlayer_playerInfos[0].pLocalPlayer->attach_flags = 0;
    }

    if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_100) != 0 )
    {
        jkPlayer_playerInfos[0].teamNum = 1;
    }
    stdComm_DoReceive();
    return 1;
}

int sithMulti_StartupClient()
{
    sithNet_isServer = 0;
    sithNet_isMulti = 1;
    sithMulti_RememberParty(); // Added
    for (uint32_t i = 0; i < 32; ++i )
    {
        sithPlayer_Reset(i);
        sithPlayer_Startup(i);
    }
    sithNet_teamScore[0] = 0;
    sithNet_teamScore[1] = 0;
    sithNet_teamScore[2] = 0;
    sithNet_teamScore[3] = 0;
    sithNet_teamScore[4] = 0;
    stdComm_DoReceive();
    return 1;
}

void sithMulti_RemoveAllActorsFromWorld(SithWorld *pWorld)
{
    // Added: nullptr check
    if (!pWorld) {
        return;
    }

    sithMulti_numRemovedStaticThings = 0;

    int bIsCoop = sithMulti_IsCoop();

    // Added: Co-op (Experimental Co-op keeps everything as it is)
    if (!bIsCoop && (sithMulti_multiModeFlags & MULTIMODEFLAG_COOP)) {
        return;
    }

    for (int i = 0; i <= pWorld->numThings; i++)
    {
        SithThing* pIter = &pWorld->aThings[i];
        if ( pIter->type == SITH_THING_ACTOR )
        {
            if ( !bIsCoop )
                sithThing_RemoveThing(pIter);
            else if ( !sithNet_isServer )
                pIter->flags |= SITH_TF_INVULN;
        }
        else if ( !sithNet_isServer )
        {
            pIter->flags |= SITH_TF_INVULN;
        }
    }
}

int sithMulti_Startup()
{
    int v2; // eax
    int v3; // edi
    SithThing **v5; // ebp
    int v7; // ecx

    g_submodeFlags |= 1u;
    sithMulti_quitGameState = 0;
    sithMulti_bTimelimitMet = 0;
    sithMessage_g_outputstream |= 1u;
    sithMessage_g_inputstream |= 1u;
    if ( sithMulti_IsCoop() )
    {
        sithMulti_SetCoopMode(1);
        jkCoop_ResetLevelState();
        g_mapModeFlags |= SITHMAPMODE_SHOWPLAYERS;
        sithComm_version = Main_bMotsCompat ? 0x7D6 : 6;
    }
    else
    {
        sithComm_version = 6;
    }

    // Remove all actor aThings from the world
    sithMulti_RemoveAllActorsFromWorld(sithWorld_g_pCurrentWorld);

    // Altered: retail hosts advertise the world checksum seed in dwUser1.
    sithNet_checksum = sithWorld_CalcWorldChecksum(sithWorld_g_pCurrentWorld, stdComm_bDirectPlay ? jkGuiMultiplayer_checksumSeed : 0);
    sithNet_syncIdx = 0;
    sithSurface_numUnsyncedSurfaces = 0;
    sithSector_numModifiedSectors = 0;
    sithNet_bNeedsFullThingSyncForLeaveJoin = 0;
    sithComm_ClearMsgTmpBuf();
    sithDSSThing_ResetRemovedGuids();
    if ( stdComm_bIsServer )
    {
        return sithMulti_StartupServer();
    }
    else
    {
        return sithMulti_StartupClient();
    }
}

void sithMulti_RemoveStaticThing(int guid)
{
    if ( sithMulti_numRemovedStaticThings < SITHMULTI_MAX_REMOVED_STATIC )
    {
        if ( sithMulti_numRemovedStaticThings < 0x100 )
            sithMulti_aRemovedStaticThings[sithMulti_numRemovedStaticThings] = guid;
        sithMulti_aRemovedStaticThingsExt[sithMulti_numRemovedStaticThings++] = guid;
    }
}

void sithMulti_Shutdown()
{
    jkCoopStart_Reset(); // Added
    sithMulti_bPartyOver = 1; // Added
    sithMessage_g_outputstream &= ~1u;
    sithNet_isMulti = 0;
    sithNet_isServer = 0;
    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();
    sithComm_version = 6;
    sithMessage_g_inputstream &= ~1u;
    sithEvent_RegisterTask(2, 0, 0, 0);
    sithDSSThing_ResetRemovedGuids();
    stdComm_Close();
    stdComm_CloseConnection();
}

int sithMulti_SendJoinRequest(int sendto_id)
{
    NETMSG_START;

    NETMSG_PUSHSTR(sithWorld_g_pCurrentWorld->map_jkl_fname, 0x20);
    NETMSG_PUSHWSTR(jkPlayer_playerShortName, 0x10);
    NETMSG_PUSHWSTR(sithMulti_name, 0x20);
    NETMSG_PUSHU32(sithNet_checksum);

    NETMSG_END(DSS_JOINREQUEST);
    return sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sendto_id, 1, 0);
}

int sithMulti_GetSpawnIdx(SithThing *pPlayerThing)
{
    uint32_t v2; // ebp
    uint32_t v3; // ecx
    int *v4; // eax
    int v5; // edx
    uint32_t v7; // ebx
    int v8; // edi
    SithCollision *i; // esi
    SithThing *v10; // eax
    uint32_t v11; // [esp+10h] [ebp-90h]
    int v12[32]; // [esp+20h] [ebp-80h] BYREF
    // Preserve all loaded map spawns (e.g. CTF start-room walkplayers 16..31
    // selected via respawnMask 0x0000FFFF) even if a peer truncated
    // jkPlayer_maxPlayers to a smaller session player cap.
    uint32_t spawnCount = jkPlayer_maxPlayers;
    if (spawnCount > JKPLAYER_NUM_INFOS)
        spawnCount = JKPLAYER_NUM_INFOS;
    for (uint32_t s = spawnCount; s < JKPLAYER_NUM_INFOS; s++)
    {
        if (jkPlayer_playerInfos[s].pInSector)
            spawnCount = s + 1;
    }

    // Added: Spawn at start in co-op.
    if (sithMulti_IsCoop() || (sithNet_MultiModeFlags & MULTIMODEFLAG_COOP)) {
        return 0;
    }

    // Added: zero out v12
    memset(v12, 0, sizeof(v12));

    v2 = 0;
    v11 = 0;
    v4 = v12;
    v5 = pPlayerThing->actorParams.pPlayer->respawnMask;
    for (v3 = 0; v3 < spawnCount; v3++)
    {
        uint32_t bits = 1u << v3;
#ifdef QOL_IMPROVEMENTS
        // Added: a copy goes by its own slot and by the start that it shares
        // (sithThing_AddSharedStarts). A CTF lobby's mask, for example, leaves out
        // the bases and doesn't know of the slots that were added.
        const uint32_t numStarts = sithWorld_g_pCurrentWorld->numStartsBeforeSharing;
        if ( numStarts && v3 >= numStarts )
            bits |= 1u << (v3 % numStarts);
#endif
        if ( jkPlayer_playerInfos[v3].pInSector && ((bits & (uint32_t)v5) == 0) )
        {
            *v4 = v3;
            ++v2;
            ++v4;
        }
    }
    if ( !v2 )
        return 0;
    if ( v2 == 1 )
        return v12[0];
    v7 = (__int64)(_frand() * (flex_d_t)v2);
    if ( v7 > v2 - 1 )
        v7 = v2 - 1;
    while ( 1 )
    {
        v8 = v12[v7];
        sithCollision_SearchForCollisions(
            jkPlayer_playerInfos[v8].pInSector,
            0,
            &jkPlayer_playerInfos[v8].orient.scale,
            &rdroid_zeroVector3,
            0.0,
            pPlayerThing->moveSize,
            RAYCAST_400 | RAYCAST_80 | RAYCAST_2);
        for ( i = sithCollision_PopStack(); i; i = sithCollision_PopStack() )
        {
            if ( (i->type & SITHCOLLISION_THING) != 0 )
            {
                v10 = i->pThingCollided;
                if ( v10->type == SITH_THING_PLAYER && (v10->flags & (SITH_TF_DEAD|SITH_TF_DESTROYED)) == 0 )
                    break;
            }
        }
        sithCollision_DecreaseStackLevel();
        if ( !i || v11 >= v2 )
            break;
        ++v11;
        v7 = (v7 + 1) % v2;
    }
    return v8;
}

void sithMulti_SyncScores()
{
    sithNet_bSyncScores = 1;
}

void sithMulti_ProcessKilledPlayer(SithPlayer *pPlayer, SithThing *pPlayerThing, SithThing *pKiller)
{
    flex_d_t v3; // st7
    char16_t *v4; // eax
    char16_t *v5; // eax
    char16_t *v6; // eax
    char16_t *v7; // [esp-8h] [ebp-114h]
    char16_t *v8; // [esp-8h] [ebp-114h]
    SithPlayer *v9; // [esp-4h] [ebp-110h]
    SithPlayer *v10; // [esp-4h] [ebp-110h]
    char16_t a1a[128]; // [esp+Ch] [ebp-100h] BYREF

    ++pPlayer->numKilled;
    if ( !pKiller || pKiller->type != SITH_THING_PLAYER )
    {
        v6 = sithStrTable_GetUniStringWithFallback("%s_DIED");
        jk_snwprintf(a1a, 0x80u, v6, pPlayer);
        sithConsole_PrintWString(a1a);
        goto LABEL_15;
    }
    if ( pKiller != pPlayerThing )
    {
        v10 = pKiller->actorParams.pPlayer;
        v5 = sithStrTable_GetUniStringWithFallback("%s_WAS_KILLED_BY_%s");
        jk_snwprintf(a1a, 0x80u, v5, pPlayer, v10);
        sithConsole_PrintWString(a1a);
        if ( !sithMulti_IsCoop() )
            ++pKiller->actorParams.pPlayer->numKills;
        sithMulti_ProcessScore();
        return;
    }
    v3 = _frand() * 4.0;
    if ( v3 < 1.0 )
    {
        v9 = pPlayer;
        v4 = sithStrTable_GetUniStringWithFallback("%s_COMMITTED_SUICIDE0");
LABEL_11:
        jk_snwprintf(a1a, 0x80u, v4, v9);
        goto LABEL_12;
    }
    if ( v3 >= 2.0 )
    {
        v9 = pPlayer;
        if ( v3 >= 3.0 )
        {
            v4 = sithStrTable_GetUniStringWithFallback("%s_COMMITTED_SUICIDE3");
            goto LABEL_11;
        }
        v8 = sithStrTable_GetUniStringWithFallback("%s_COMMITTED_SUICIDE2");
        jk_snwprintf(a1a, 0x80u, v8, pPlayer);
    }
    else
    {
        v7 = sithStrTable_GetUniStringWithFallback("%s_COMMITTED_SUICIDE1");
        jk_snwprintf(a1a, 0x80u, v7, pPlayer);
    }
LABEL_12:
    sithConsole_PrintWString(a1a);
LABEL_15:
    // Added: in a campaign a player whom an enemy got is no suicide
    if ( !sithMulti_IsCoop() || !pKiller || pKiller->type != SITH_THING_ACTOR )
        ++pPlayer->numSuicides;
    sithMulti_ProcessScore();
}

// MOTS altered?
void sithMulti_ProcessScore()
{
    int score_limit_met;

    if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_4) == 0 && !sithMulti_IsCoop() )
    {
        sithNet_teamScore[0] = 0;
        sithNet_teamScore[1] = 0;
        sithNet_teamScore[2] = 0;
        sithNet_teamScore[3] = 0;
        sithNet_teamScore[4] = 0;
        for (int i = 0; i < jkPlayer_maxPlayers; i++)
        {
            int v4 = jkPlayer_playerInfos[i].numKills - jkPlayer_playerInfos[i].numSuicides;
            jkPlayer_playerInfos[i].score = v4;
            if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_TEAMS) != 0 )
                sithNet_teamScore[jkPlayer_playerInfos[i].teamNum] += v4;
        }
    }
    sithNet_bSyncScores = 1;
    if ( sithNet_isServer && (sithNet_MultiModeFlags & MULTIMODEFLAG_SCORELIMIT) != 0 )
    {
        score_limit_met = 0;
        if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_TEAMS) != 0 )
        {
            for (int i = 0; i < 5; i++)
            {
                if ( sithNet_teamScore[i] >= sithNet_scorelimit ) {
                    score_limit_met = 1;
                    sithMulti_infoPrintf("Team score limit met by team %d, %u pts of %u\n", i, sithNet_teamScore[i], sithNet_scorelimit);
                }
            }
        }
        else
        {
            for (int i = 0; i < jkPlayer_maxPlayers; i++)
            {
                if ( jkPlayer_playerInfos[i].score >= sithNet_scorelimit ) {
                    score_limit_met = 1;
                    sithMulti_infoPrintf("Player score limit met by player %d (netid %u), %u pts of %u\n", i, jkPlayer_playerInfos[i].playerNetId, jkPlayer_playerInfos[i].score, sithNet_scorelimit);
                }
            }
        }
        if ( score_limit_met )
        {
            char16_t* v9 = sithStrTable_GetUniStringWithFallback("MULTI_SCORELIMIT");
            stdString_WcharToChar(std_g_genBuffer, v9, 127);
            std_g_genBuffer[127] = 0;
            sithConsole_PrintString(std_g_genBuffer);
            sithConsole_AlertSound();
            uint32_t v10 = strlen(std_g_genBuffer) + 1;
            if ( v10 >= 0x80 )
                v10 = 128;

            NETMSG_START;
            //NETMSG_PUSHS16(1);// MOTS added
            NETMSG_PUSHS32(-1);
            NETMSG_PUSHS32(-1);
            NETMSG_PUSHS32(v10);
            NETMSG_PUSHSTR(std_g_genBuffer, v10);
            NETMSG_END(DSS_CHAT);

            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);

            sithMulti_bTimelimitMet = 1;
            sithNet_MultiModeFlags &= ~MULTIMODEFLAG_TIMELIMIT;
        }
    }
}

void sithMulti_QuitGame(uint32_t msecTime, int state)
{
    if ( sithMulti_quitGameState != state || msecTime < sithMulti_msecQuitGameTime )
    {
        sithMulti_quitGameState = state;
        sithMulti_msecQuitGameTime = msecTime;
    }
}

void sithMulti_SendWelcome(int idPlayer, int playerNum, int idTo)
{
    NETMSG_START;

    NETMSG_PUSHS32(playerNum);
    NETMSG_PUSHS32(idPlayer);
    NETMSG_PUSHWSTR(jkPlayer_playerInfos[playerNum].player_name, 0x10);
    NETMSG_END(DSS_WELCOME);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

void sithMulti_QuitPlayer(int id)
{
    if (!sithNet_isServer) return;

    NETMSG_START;

    NETMSG_PUSHS32(id);
    NETMSG_END(DSS_QUIT);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, id, 1, 1);
}

int sithMulti_LobbyMessage()
{
    int16_t v0; // bp

    if ( sithNet_isServer )
    {
        if ( sithNet_bNeedsFullThingSyncForLeaveJoin )
        {
            if ( sithMulti_newPlayerId && sithMulti_IsCoop() ) // Added
                sithMulti_SendJoinLater(sithMulti_newPlayerId);
            else if ( sithMulti_newPlayerId )
            {
                NETMSG_START;

                NETMSG_PUSHS32(3);
                NETMSG_PUSHS32(0);
                NETMSG_END(DSS_JOINING);
                sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithMulti_newPlayerId, 1, 0);
            }
            sithNet_bNeedsFullThingSyncForLeaveJoin = 0;
            sithMulti_newPlayerId = 0;
            stdComm_currentBigSyncStage = 2;
            stdComm_dword_832208 = 0;
        }
        if ( stdComm_dword_8321F8 )
        {
            NETMSG_START;

            NETMSG_PUSHS32(sithNet_MultiModeFlags);
            for (int i = 0; i < 5; i++)
            {
                NETMSG_PUSHS32(sithNet_teamScore[i]);
            }
            v0 = 0;
            for (int i = 0; i < jkPlayer_maxPlayers; i++ )
            {
                if ( (jkPlayer_playerInfos[i].flags & 1) != 0 )
                    ++v0;
            }
            NETMSG_PUSHS16(v0);

            for (int i = 0; i < jkPlayer_maxPlayers; i++)
            {
                SithPlayer* v6 = &jkPlayer_playerInfos[i];
                if ( (v6->flags & 1) != 0 )
                {
                    NETMSG_PUSHWSTR(v6->multi_name, 0x20);
                    NETMSG_PUSHS16(v6->numKills);
                    NETMSG_PUSHS16(v6->numKilled);
                    NETMSG_PUSHS16(v6->numSuicides);
                    NETMSG_PUSHS16(v6->teamNum);
                    NETMSG_PUSHS32(v6->score);
                }
            }
            DirectPlay_SendLobbyMessage(sithComm_netMsgTmp.pktData, NETMSG_LEN());
        }
    }
    return stdComm_DoReceive();
}

// The host and other seats may hear more than one welcome for a guest.
// A returning party member still needs activation, without another join notice.
static void sithMulti_ActivateJoined(int playerNum, int id, int notifyCounts)
{
    SithPlayer *player = &jkPlayer_playerInfos[playerNum];
    if ((player->flags & 1) || !sithPlayer_ShowPlayer(playerNum, id))
        return;
    if (!sithMulti_WasInParty(id))
    {
        char16_t line[128];
        jk_snwprintf(line, 128, sithStrTable_GetUniStringWithFallback("%s_HAS_JOINED_THE_GAME"), player->player_name);
        sithConsole_PrintWString(line);
    }
    player->msecLastCommTime = sithTime_g_msecGameTime;
    if (sithNet_isServer)
        sithCog_BroadcastMessage(SITH_MESSAGE_JOIN, 3, player->pLocalPlayer->idx, 0, playerNum);
    if (sithMulti_pfNewPlayerJoinedCallback)
        sithMulti_pfNewPlayerJoinedCallback();
    sithDSSThing_UpdateState(sithPlayer_g_pLocalPlayerThing, -1, 255);
    if (sithNet_isServer && notifyCounts)
    {
        sithNet_bSyncScores = 1;
        jkCoop_NotifyPlayerCountChanged();
    }
}

int sithMulti_ProcessWelcome(SithMessage *pMsg)
{
    int v1; // edi
    int v2; // ebx
    int v4; // ecx
    int v5; // edx
    SithPlayer* v6; // eax

    NETMSG_IN_START(pMsg);

    v1 = NETMSG_POPS32();
    v2 = NETMSG_POPS32();
    NETMSG_POPWSTR(jkPlayer_playerInfos[v1].player_name, 0x10);

    sithMulti_verbosePrintf("sithMulti_ProcessWelcome %x %x %x\n", v1, v2, stdComm_dplayIdSelf);

    if ( v2 != stdComm_dplayIdSelf )
    {
        sithMulti_ActivateJoined(v1, v2, 1);
        return 1;
    }
    if ( (g_submodeFlags & 8) == 0 )
        return 1;
    v4 = jkPlayer_maxPlayers;
    if ( jkPlayer_maxPlayers )
    {
        v5 = sithTime_g_msecGameTime;
        v6 = &jkPlayer_playerInfos[0];
        do
        {
            v6->msecLastCommTime = v5;
            v6++;
            --v4;
        }
        while ( v4 );
    }
    g_submodeFlags &= ~8u;
    sithThing_LoadPostProcess();
    sithPlayer_ShowPlayer(v1, v2);
    sithPlayer_SetLocalPlayer(v1); // sets playerThingIdx and info
    sithPlayer_ResetPalEffects();
    sithEvent_RegisterTask(2, sithMulti_CheckPlayers, sithNet_tickrate, 1);
    sithMessage_StopProcessMessages();
    return 1;
}

int sithMulti_ProcessPing(SithMessage *pMsg)
{
    pMsg->netMsg.cogMsgId = DSS_PINGREPLY;
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, pMsg->netMsg.idx, 1, 0);
    return 1;
}

int sithMulti_ProcessPong(SithMessage *pMsg)
{
    int v1; // eax
    SithPlayer* i; // ecx

    if ( pMsg->pktData[0] == sithMulti_msecPingStartTime )
    {
        v1 = 0;
        if ( jkPlayer_maxPlayers )
        {
            for ( i = &jkPlayer_playerInfos[0]; i->playerNetId != pMsg->netMsg.idx; ++i )
            {
                if ( ++v1 >= jkPlayer_maxPlayers )
                    return 1;
            }
            _sprintf(std_g_genBuffer, "Ping time to %S is %d msec", jkPlayer_playerInfos[v1].player_name, sithTime_g_msecGameTime - sithMulti_msecPingStartTime);
            sithConsole_PrintString(std_g_genBuffer);
        }
    }
    return 1;
}

int sithMulti_ProcessQuit(SithMessage *pMsg)
{
    char16_t *v2; // eax
    int v3; // eax
    int v4; // edi
    int v5; // esi
    char16_t *v6; // eax
    char16_t *v7; // eax
    char16_t a1a[128]; // [esp+Ch] [ebp-100h] BYREF

    if ( pMsg->netMsg.idx != sithNet_serverNetId )
        return 0;
    if ( pMsg->pktData[0] == stdComm_dplayIdSelf )
    {
        if ( sithMulti_quitGameState != 2 )
        {
            v2 = sithStrTable_GetUniStringWithFallback("MULTI_EJECTED");
            sithConsole_PrintWString(v2);
            sithConsole_AlertSound();
            if ( sithMulti_quitGameState != 2 || sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS < sithMulti_msecQuitGameTime )
            {
                sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS;
                sithMulti_quitGameState = 2;
                return 1;
            }
        }
    }
    else
    {
        v3 = sithPlayer_GetPlayerNum(pMsg->pktData[0]);
        v4 = v3;
        if ( v3 >= 0 )
        {
            v5 = v3;
            v6 = sithStrTable_GetUniStringWithFallback("%s_HAS_LEFT_THE_GAME");
            jk_snwprintf(a1a, 0x80u, v6, &jkPlayer_playerInfos[v5]);
            sithConsole_PrintWString(a1a);
            sithConsole_AlertSound();
            if ( jkPlayer_playerInfos[v5].playerNetId == sithNet_serverNetId )
            {
                v7 = sithStrTable_GetUniStringWithFallback("SERVER_LEFT_GAME");
                sithConsole_PrintWString(v7);
                sithConsole_AlertSound();
                if ( sithMulti_quitGameState != 2 || sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS < sithMulti_msecQuitGameTime )
                {
                    sithMulti_quitGameState = 2;
                    sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS;
                }
            }
            sithSoundClass_StopSound(jkPlayer_playerInfos[v5].pLocalPlayer, 0);
            sithPlayer_Startup(v4);
            if ( sithNet_isServer )
            {
                sithCog_BroadcastMessage(SITH_MESSAGE_LEAVE, 3, jkPlayer_playerInfos[v5].pLocalPlayer->idx, 0, v4);
                jkCoop_NotifyPlayerCountChanged();
            }
        }
    }
    return 1;
}

int sithMulti_CheckPlayers(int32_t msecTime, SithEventParams* pParam)
{
    uint32_t v0; // edi
    SithPlayer* v1; // esi
    int v2; // eax
    char16_t *v3; // eax
    char16_t *v4; // eax
    char16_t *v6; // eax
    char16_t *v7; // eax
    char16_t a1[128]; // [esp+10h] [ebp-100h] BYREF

    if ( sithWorld_g_pCurrentWorld && sithPlayer_g_pLocalPlayerThing && (g_submodeFlags & 8) == 0 )
        sithDSSThing_Pos(sithPlayer_g_pLocalPlayerThing, -1, 0);
    if ( sithNet_isServer )
    {
        v0 = 1;
        if ( jkPlayer_maxPlayers > 1 )
        {
            v1 = &jkPlayer_playerInfos[1];
            do
            {
                if ( (v1->flags & 1) != 0 && sithTime_g_msecGameTime > v1->msecLastCommTime + MULTI_TIMEOUT_MS )
                {
                    v2 = v1->playerNetId;
                    if ( sithNet_isServer )
                    {
                        sithComm_netMsgTmp.pktData[0] = v1->playerNetId;
                        sithComm_netMsgTmp.netMsg.msg_size = 4;
                        sithComm_netMsgTmp.netMsg.flag_maybe = 0;
                        sithComm_netMsgTmp.netMsg.cogMsgId = DSS_QUIT;
                        sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v2, 1, 1);
                    }
                    v3 = sithStrTable_GetUniStringWithFallback("%s_HAS_LEFT_THE_GAME");
                    jk_snwprintf(a1, 0x80u, v3, v1);
                    sithConsole_PrintWString(a1);
                    sithConsole_AlertSound();
                    if ( v1->playerNetId == sithNet_serverNetId )
                    {
                        v4 = sithStrTable_GetUniStringWithFallback("SERVER_LEFT_GAME");
                        sithConsole_PrintWString(v4);
                        sithConsole_AlertSound();
                        if ( sithMulti_quitGameState != 2 || sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS < sithMulti_msecQuitGameTime )
                        {
                            sithMulti_quitGameState = 2;
                            sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS;
                        }
                    }
                    sithSoundClass_StopSound(v1->pLocalPlayer, 0);
                    sithPlayer_Startup(v0);
                    if ( sithNet_isServer )
                    {
                        sithCog_BroadcastMessage(SITH_MESSAGE_LEAVE, 3, v1->pLocalPlayer->idx, 0, v0);
                        jkCoop_NotifyPlayerCountChanged();
                    }
                }
                ++v0;
                ++v1;
            }
            while ( v0 < jkPlayer_maxPlayers );
        }
        if ( sithMulti_msecLastSyncScoreTime + MULTI_SCORE_UPDATE_INTERVAL_MS < sithTime_g_clockTime )
        {
            sithMulti_msecLastSyncScoreTime = sithTime_g_clockTime;
            sithNet_bSyncScores = 1;
            return 1;
        }
    }
    else if ( sithTime_g_msecGameTime > jkPlayer_playerInfos[0].msecLastCommTime + MULTI_TIMEOUT_MS )
    {
        jkPlayer_playerInfos[0].msecLastCommTime = sithTime_g_msecGameTime;
        v6 = sithStrTable_GetUniStringWithFallback("%s_HAS_LEFT_THE_GAME");
        jk_snwprintf(a1, 0x80u, v6, jkPlayer_playerInfos);
        sithConsole_PrintWString(a1);
        sithConsole_AlertSound();
        if ( jkPlayer_playerInfos[0].playerNetId == sithNet_serverNetId )
        {
            v7 = sithStrTable_GetUniStringWithFallback("SERVER_LEFT_GAME");
            sithConsole_PrintWString(v7);
            sithConsole_AlertSound();
            if ( sithMulti_quitGameState != 2 || sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS < sithMulti_msecQuitGameTime )
            {
                sithMulti_quitGameState = 2;
                sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS;
            }
        }
        sithSoundClass_StopSound(jkPlayer_playerInfos[0].pLocalPlayer, 0);
        sithPlayer_Startup(0);
        if ( sithNet_isServer )
            sithCog_BroadcastMessage(SITH_MESSAGE_LEAVE, 3, jkPlayer_playerInfos[0].pLocalPlayer->idx, 0, 0);
    }
    return 1;
}

void sithMulti_SyncPlayers(int idTo, int dpFlags)
{
    char v15[32]; // [esp+10h] [ebp-20h] BYREF

    NETMSG_START;

    NETMSG_PUSHS32(sithNet_MultiModeFlags);
    NETMSG_PUSHS32(sithNet_serverNetId);
    NETMSG_PUSHS16(jkPlayer_maxPlayers)

    for (int i = 0; i < jkPlayer_maxPlayers; i++)
    {
        SithPlayer* v6 = &jkPlayer_playerInfos[i];
        NETMSG_PUSHS32((sithNet_isServer && jkGuiNetHost_bIsDedicated && !i) ? v6->flags & ~2 : v6->flags);
        if ( (v6->flags & 4) != 0 )
        {
            NETMSG_PUSHS32(v6->playerNetId);

            stdString_WcharToChar(v15, v6->player_name, 15);
            v15[15] = 0;

            NETMSG_PUSHSTR(v15, 0x10);
            NETMSG_PUSHS16(v6->numKills);
            NETMSG_PUSHS16(v6->numKilled);
            NETMSG_PUSHS16(v6->numSuicides);
            NETMSG_PUSHS16(v6->teamNum);
            NETMSG_PUSHS16(v6->score); // why is this s16 here but s32 in LobbyMessage?
        }
    }

    if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_TEAMS) != 0 )
    {
        for (int i = 0; i < 5; i++)
        {
            NETMSG_PUSHS16(sithNet_teamScore[i]);
        }
    }
    NETMSG_END(DSS_LEAVEJOIN);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, dpFlags);
}

int sithMulti_ProcessSyncPlayers(SithMessage *pMsg)
{
    uint32_t v1; // eax
    int v2; // edx
    uint32_t v3; // ebp
    uint32_t v4; // eax
    SithPlayer* v6; // edi
    int v7; // ecx
    int v8; // eax
    char16_t *v10; // eax
    char16_t *v12; // eax
    char16_t *v13; // eax
    char a2[32]; // [esp+10h] [ebp-220h] BYREF
    char16_t a1a[128]; // [esp+30h] [ebp-200h] BYREF
    char16_t v22[128]; // [esp+130h] [ebp-100h] BYREF

    // Join callbacks can send state via the same message buffer. Preserve
    // scores and subsequent player records while applying the roster.
    SithMessage rosterCopy = *pMsg;
    pMsg = &rosterCopy;
    NETMSG_IN_START(pMsg);

    sithNet_MultiModeFlags = 0;
    sithNet_serverNetId = 0;
    sithNet_dword_8C4BA8 = 0;
    v1 = stdPlatform_GetTimeMsec();
    v2 = NETMSG_POPS32();
    sithNet_dword_8C4BA8 = v1;
    sithNet_serverNetId = NETMSG_POPS32();
    v3 = 0;
    v4 = NETMSG_POPS16();

    sithNet_MultiModeFlags = v2;
    if (sithMulti_IsCoop())
        sithMulti_multiModeFlags = v2;
    jkPlayer_maxPlayers = v4; // TODO cap this to JKPLAYER_NUM_INFOS?
    for (v3 = 0; v3 < jkPlayer_maxPlayers; v3++)
    {
        v6 = &jkPlayer_playerInfos[v3];
        v7 = v6->flags;
        v6->flags = NETMSG_POPS32();
        if ( (v6->flags & 4) != 0 )
        {
            v8 = NETMSG_POPS32();
            if ( v6->playerNetId != (uint32_t)v8 )
            {
                sithComm_ForgetSender(v6->playerNetId); // Added: the slot's last player left
                sithComm_ForgetRecipient(v3); // Added: and gets no more resends
                if (v6->playerNetId)
                    sithDSSThing_ForgetRemovedGuidsForSlot(v3);
            }
            v6->playerNetId = v8;
            // A departure needs the previous name. A join needs the incoming one.
            if ( !v6->playerNetId && (v7 & 1) != 0 && (g_submodeFlags & 8) == 0 )
            {
                v12 = sithStrTable_GetUniStringWithFallback("%s_HAS_LEFT_THE_GAME");
                jk_snwprintf(v22, 0x80u, v12, v6->player_name);
                sithConsole_PrintWString(v22);
                sithConsole_AlertSound();
                if ( v6->playerNetId == sithNet_serverNetId )
                {
                    v13 = sithStrTable_GetUniStringWithFallback("SERVER_LEFT_GAME");
                    sithConsole_PrintWString(v13);
                    sithConsole_AlertSound();
                    if ( sithMulti_quitGameState != 2 || sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS < sithMulti_msecQuitGameTime )
                    {
                        sithMulti_quitGameState = 2;
                        sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS;
                    }
                }
                sithSoundClass_StopSound(v6->pLocalPlayer, 0);
                sithPlayer_Startup(v3);
                if ( sithNet_isServer )
                    sithCog_BroadcastMessage(SITH_MESSAGE_LEAVE, 3, v6->pLocalPlayer->idx, 0, v3);
            }

            NETMSG_POPSTR(a2, 0x10);
            stdString_CharToWchar(v6->player_name, a2, 0x10);

            if ( (v6->flags & 1) && !(v7 & 1) && !(g_submodeFlags & 8) )
            {
                v10 = sithStrTable_GetUniStringWithFallback("%s_HAS_JOINED_THE_GAME");
                jk_snwprintf(a1a, 0x80u, v10, v6->player_name);
                sithConsole_PrintWString(a1a);

                v6->msecLastCommTime = sithTime_g_msecGameTime;
                if (sithNet_isServer)
                    sithCog_BroadcastMessage(SITH_MESSAGE_JOIN, 3, v6->pLocalPlayer->idx, 0, v3);
                if ( sithMulti_pfNewPlayerJoinedCallback )
                    sithMulti_pfNewPlayerJoinedCallback();
                sithDSSThing_UpdateState(sithPlayer_g_pLocalPlayerThing, -1, 255);
            }

            v6->numKills = NETMSG_POPS16();
            v6->numKilled = NETMSG_POPS16();
            v6->numSuicides = NETMSG_POPS16();
            v6->teamNum = NETMSG_POPS16();
            v6->score = NETMSG_POPS16();
        }
        else if ( v7 & (1 | 4) )
        {
            sithDSSThing_ForgetRemovedGuidsForSlot(v3); // Added: slot vacated mid-sync or left
        }
    }
    if (sithNet_MultiModeFlags & MULTIMODEFLAG_TEAMS)
    {
        for (int i = 0; i < 5; i++)
        {
            sithNet_teamScore[i] = NETMSG_POPS16();
        }
    }
    return 1;
}

// The host can already be sending a level before the peer has a roster
// entry. Queue that departure too, ahead of the next join using this id.
// Keep transient transport connections out of the game's player list.
int sithMulti_ShouldReportDisconnect(uint32_t idPlayer)
{
    if (!idPlayer)
        return 0;
    if (sithNet_bNeedsFullThingSyncForLeaveJoin && idPlayer == (uint32_t)sithMulti_newPlayerId)
        return 1;
    for (uint32_t i = jkGuiNetHost_bIsDedicated ? 1u : 0u; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if ((jkPlayer_playerInfos[i].flags & 2) && jkPlayer_playerInfos[i].playerNetId == idPlayer)
            return 1;
    }
    return 0;
}

void sithMulti_ProcessPlayerLost(int idPlayer)
{
    uint32_t v1; // eax
    SithPlayer* v2; // ecx
    int v3; // edi
    char16_t *v4; // eax
    char16_t *v5; // eax
    char16_t a1a[128]; // [esp+Ch] [ebp-100h] BYREF

    if ( sithNet_bNeedsFullThingSyncForLeaveJoin && idPlayer == sithMulti_newPlayerId )
    {
        // They are already gone. A cancellation sent to this recycled id
        // could cancel a completely different connection.
        sithNet_bNeedsFullThingSyncForLeaveJoin = 0;
        sithMulti_newPlayerId = 0;
        stdComm_currentBigSyncStage = 2;
        stdComm_dword_832208 = 0;
    }
    v1 = 0;
    if ( jkPlayer_maxPlayers )
    {
        v2 = &jkPlayer_playerInfos[0];
        while ( idPlayer != v2->playerNetId )
        {
            ++v1;
            ++v2;
            if ( v1 >= jkPlayer_maxPlayers )
                goto LABEL_10;
        }
        v3 = v1;
    }
    else
    {
LABEL_10:
        v3 = -1;
    }
    if ( v3 >= 0 )
    {
        // Added: the host is still there, but removed this player from the game
        int bRemoved = 0;
        if ( !bRemoved )
        {
        v4 = sithStrTable_GetUniStringWithFallback("%s_HAS_LEFT_THE_GAME");
        jk_snwprintf(a1a, 0x80u, v4, &jkPlayer_playerInfos[v3]);
        sithConsole_PrintWString(a1a);
        sithConsole_AlertSound();
        }
        if ( jkPlayer_playerInfos[v3].playerNetId == sithNet_serverNetId )
        {
            v5 = sithStrTable_GetUniStringWithFallback(bRemoved ? "MULTI_EJECTED" : "SERVER_LEFT_GAME");
            sithConsole_PrintWString(v5);
            sithConsole_AlertSound();
            if ( sithMulti_quitGameState != 2 || sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS < sithMulti_msecQuitGameTime )
            {
                sithMulti_quitGameState = 2;
                sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + MULTI_LEAVEJOIN_DELAY_MS;
            }
        }
        // A disconnect can arrive at the co-op ready screen after sithClose.
        int hasActor = sithWorld_g_pCurrentWorld && jkPlayer_playerInfos[v3].pLocalPlayer;
        if ( hasActor )
            sithSoundClass_StopSound(jkPlayer_playerInfos[v3].pLocalPlayer, 0);
        sithPlayer_Startup(v3);
        if ( sithNet_isServer )
        {
            sithNet_bSyncScores = 1; // Added: let peers clear the vacated slot promptly
            if ( hasActor )
                sithCog_BroadcastMessage(SITH_MESSAGE_LEAVE, 3, jkPlayer_playerInfos[v3].pLocalPlayer->idx, 0, v3);
            jkCoop_NotifyPlayerCountChanged();
        }
    }
}

void sithMulti_InitTick(uint32_t tickrate)
{
    sithNet_isMulti = 1;
    sithNet_dword_83262C = stdComm_dplayIdSelf;
    sithNet_serverNetId = 0;
    sithNet_isServer = 0;
    if ( tickrate < TICKRATE_MIN )
    {
        sithNet_tickrate = TICKRATE_MIN;
    }
    else if ( tickrate > TICKRATE_MAX )
    {
        sithNet_tickrate = TICKRATE_MAX;
    }
    else
    {
        sithNet_tickrate = tickrate;
    }
    sithNet_MultiModeFlags = sithMulti_bCampaign ? (sithMulti_multiModeFlags & (MULTIMODEFLAG_COOP | MULTIMODEFLAG_4)) : 0;
    sithNet_serverNetId = 0;
    sithNet_dword_8C4BA8 = 0;
}

// Added: between two missions a campaign's host has no level to let a player
// into, but the next one is coming. They wait and keep asking.
void sithMulti_SendJoinLater(int idTo)
{
    NETMSG_START;
    NETMSG_PUSHS32(SITHMULTI_JOINING_LATER);
    NETMSG_PUSHS32(0);
    NETMSG_END(DSS_JOINING);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 0);
}

/* The map's player records also contain spawn positions. Keep that complete
 * count in jkPlayer_maxPlayers for respawn masks and SyncPlayers, but admit
 * only the configured session capacity (idx_13b4_related). */
static int sithMulti_FindJoinSlot(void)
{
    uint32_t limit = jkPlayer_maxPlayers;
    if (limit > JKPLAYER_NUM_INFOS)
        limit = JKPLAYER_NUM_INFOS;
    if (idx_13b4_related > 0 && (uint32_t)idx_13b4_related < limit)
        limit = (uint32_t)idx_13b4_related;
    for (uint32_t slot = 0; slot < limit; slot++)
    {
        SithPlayer *player = &jkPlayer_playerInfos[slot];
        if ((player->flags & 2) != 0 && !player->playerNetId)
            return (int)slot;
    }
    return -1;
}

// Ordinary GNS matches can send the snapshot over multiple frames.
// Record those messages and do one last pass for changes just before
// welcome. Campaigns and JK Zone matches send a single, atomic snapshot.
#define JOINER_NOTES (0x2000) // a power of two; a level takes two for each thing
static uint64_t sithMulti_aJoinerNotes[JOINER_NOTES];
static int sithMulti_numJoinerNotes = 0;
// What the level as it is by then doesn't tell: the things made since it
// started, which may be gone, and the sectors closed off, which may be open.
static int32_t sithMulti_aJoinerThings[0x400];
static int sithMulti_numJoinerThings = 0;
static int16_t sithMulti_aJoinerSectors[0x400];
static int sithMulti_numJoinerSectors = 0;
static int sithMulti_bJoinerAgain = 0; // the second look: leave out what they have

static void sithMulti_SendLevel(int idTo);

static int sithMulti_SendsLevelAtOnce(void)
{
#ifdef PLATFORM_JKZONE
    if (stdComm_JKZone_bActive)
        return 1;
#endif
    return sithMulti_IsCoop();
}

static void sithMulti_JoinerStart(void)
{
    _memset(sithMulti_aJoinerNotes, 0, sizeof(sithMulti_aJoinerNotes));
    sithMulti_numJoinerNotes = 0;
    sithMulti_numJoinerThings = 0;
    sithMulti_numJoinerSectors = 0;
    sithMulti_bJoinerAgain = 0;
}

// Whether a message (its ids, then its data) to the joiner being sent the level
// can be left out, for stdComm_SendToPlayer. Notes it if they don't have it.
int sithMulti_JoinerHas(int idTo, const void* pData, uint32_t len)
{
    if ( !sithNet_bNeedsFullThingSyncForLeaveJoin || !sithMulti_newPlayerId || idTo != sithMulti_newPlayerId || len < 4 || sithMulti_SendsLevelAtOnce() )
        return 0;

    // FNV-1a, but for the number that a message is resent under (msgId).
    const uint8_t* p = (const uint8_t*)pData;
    uint64_t hash = 0xCBF29CE484222325ull;
    for ( uint32_t i = 0; i < len; i++ )
    {
        if ( i != 2 && i != 3 )
            hash = (hash ^ p[i]) * 0x100000001B3ull;
    }
    if ( !hash )
        hash = 1;

    uint32_t at = (uint32_t)hash & (JOINER_NOTES - 1);
    for ( ; sithMulti_aJoinerNotes[at]; at = (at + 1) & (JOINER_NOTES - 1) )
    {
        if ( sithMulti_aJoinerNotes[at] == hash )
            return sithMulti_bJoinerAgain;
    }
    // One that doesn't fit is sent twice, no more.
    if ( sithMulti_numJoinerNotes < JOINER_NOTES * 3 / 4 )
    {
        sithMulti_aJoinerNotes[at] = hash;
        sithMulti_numJoinerNotes++;
    }

    uint16_t id = 0;
    _memcpy(&id, p, sizeof(id));
    // Its idx, type and template (2 bytes each) and signature (4), then its guid.
    if ( id == DSS_THINGFULLDESC && len >= 4 + 14 && sithMulti_numJoinerThings < 0x400 )
        _memcpy(&sithMulti_aJoinerThings[sithMulti_numJoinerThings++], p + 4 + 10, 4);
    if ( id == DSS_SECTORFLAGS && len >= 4 + 2 && sithMulti_numJoinerSectors < 0x400 )
        _memcpy(&sithMulti_aJoinerSectors[sithMulti_numJoinerSectors++], p + 4, 2);
    return 0;
}

// The second look. The welcome follows in the same frame, so nothing changes
// between the two.
static void sithMulti_JoinerCatchUp(void)
{
    int idTo = sithMulti_newPlayerId;
    int numNotes = sithMulti_numJoinerNotes, numThings = sithMulti_numJoinerThings, numSectors = sithMulti_numJoinerSectors;

    for ( int i = 0; i < numThings; i++ )
    {
        if ( !sithThing_GetGuidThing(sithMulti_aJoinerThings[i]) )
            sithDSSThing_DestroyThing(sithMulti_aJoinerThings[i], idTo);
    }
    for ( int i = 0; i < numSectors; i++ )
    {
        SithSector* pSector = sithSector_GetPtrFromIdx(sithMulti_aJoinerSectors[i]);
        if ( pSector && !(pSector->flags & (SITH_SECTOR_SYNC | SITH_SECTOR_ADJOINSOFF | SITH_SECTOR_COOP_CHANGED)) )
            sithDSS_SectorFlags(pSector, idTo, 1);
    }

    sithMulti_bJoinerAgain = 1;
    sithMulti_SendLevel(idTo);
    sithMulti_bJoinerAgain = 0;

    // A campaign's lifts were sent whole, and nothing stands on a new one. So now that they're all there: who and
    // what stands on each, or is held to it by a script. How fast it goes by itself comes after that.
    sithMulti_verbosePrintf("Joiner %x: %d messages, then %d for what changed meanwhile\n", idTo, numNotes, sithMulti_numJoinerNotes - numNotes);
}

int sithMulti_IsComingIn(uint32_t slot)
{
    return sithNet_isServer && jkPlayer_playerInfos[slot].playerNetId && (jkPlayer_playerInfos[slot].flags & 1) == 0;
}

int sithMulti_ProcessJoinRequest(SithMessage *pMsg)
{
    int v1; // esi
    uint32_t v3; // eax
    SithPlayer* v4; // ecx
    int v5;
    uint32_t v7; // eax
    int *v8; // ecx
    uint32_t v9; // eax
    int v10; // ecx
    char v11[32]; // [esp+Ch] [ebp-20h] BYREF

    NETMSG_IN_START(pMsg);

    v1 = pMsg->netMsg.idx;

    if ( stdComm_bIsServer && v1 )
    {
        NETMSG_POPSTR(v11, 32);

        sithMulti_verbosePrintf("sithMulti_ProcessJoinRequest, id %x map %s\n", v1, v11);

        if ( __strcmpi(v11, sithWorld_g_pCurrentWorld->map_jkl_fname) )
        {
            sithMulti_verbosePrintf("Bad map name %s\n", v11);

            NETMSG_START;
            NETMSG_PUSHS32(SITHMULTI_JOINING_LEVEL);
            NETMSG_PUSHS32(0);
            // Added: in a campaign they follow into it (jkMain_FollowParty)
            if ( sithMulti_IsCoop() )
            {
                const jkEpisodeEntry* pEntry = jkEpisode_GetCurrentEpisodeEntry(&jkEpisode_mLoad);
                NETMSG_PUSHS32(pEntry ? pEntry->lineNum : -1);
                NETMSG_PUSHSTR(sithWorld_g_pCurrentWorld->map_jkl_fname, 0x20);
            }
            NETMSG_END(DSS_JOINING);

            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);
            return 1;
        }
        for (v3 = 0; v3 < jkPlayer_maxPlayers; v3++)
        {
            v4 = &jkPlayer_playerInfos[v3];
            if ( v4->playerNetId == v1 )
                break;
        }
        if ( v3 < jkPlayer_maxPlayers )
        {
            sithMulti_verbosePrintf("Idk 2, %x %x\n", v3, jkPlayer_maxPlayers);
            sithMulti_SendWelcome(v1, v3, v1);
            return 1;
        }

        stdComm_cogMsg_SendEnumPlayers(v1);
        if ( sithMulti_quitGameState && sithMulti_IsCoop() ) // Added: a mission ends
        {
            sithMulti_SendJoinLater(v1);
            return 1;
        }
        if ( sithMulti_quitGameState )
        {
            sithMulti_verbosePrintf("Idk 1\n");
            NETMSG_START;
            NETMSG_PUSHS32(3);
            NETMSG_PUSHS32(0);
            NETMSG_END(DSS_JOINING);

            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);
            return 1;
        }
        if ( sithNet_bNeedsFullThingSyncForLeaveJoin )
        {
            if ( sithMulti_newPlayerId == v1 )
            {
                sithMulti_verbosePrintf("idk 2\n");
                NETMSG_START;
                NETMSG_PUSHS32(0);
                NETMSG_PUSHF32(0.5);
                NETMSG_END(DSS_JOINING);
                sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);
                return 1;
            }
            else
            {
                sithMulti_verbosePrintf("idk 3\n");
                NETMSG_START;
                NETMSG_PUSHS32(1);
                NETMSG_PUSHS32(0);
                NETMSG_END(DSS_JOINING);
                sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);
                return 1;
            }
        }
        v5 = sithMulti_FindJoinSlot();
        if (v5 < 0)
        {
            sithMulti_verbosePrintf("Too many players\n");
            NETMSG_START;
            NETMSG_PUSHS32(5);
            NETMSG_PUSHS32(0);
            NETMSG_END(DSS_JOINING);
            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);

            return 1;
        }
        sithMulti_curWelcomePlayerNum = v5;
        DirectPlay_EnumPlayers(0);
        v7 = 0;
        for (v7 = 0; v7 < DirectPlay_numPlayers; v7++)
        {
            if (DirectPlay_aPlayers[v7].dpId == v1) break;
        }
        if ( v7 != DirectPlay_numPlayers )
        {
            sithMulti_verbosePrintf("aaaaaa %x\n", sithMulti_curWelcomePlayerNum);
            sithPlayer_Reset(sithMulti_curWelcomePlayerNum);

            NETMSG_POPWSTR(jkPlayer_playerInfos[sithMulti_curWelcomePlayerNum].player_name, 0x10);
            NETMSG_POPWSTR(jkPlayer_playerInfos[sithMulti_curWelcomePlayerNum].multi_name, 0x20);
            //jkPlayer_playerInfos[sithMulti_curWelcomePlayerNum].playerNetId = v1; // Added?
            //jkPlayer_playerInfos[sithMulti_curWelcomePlayerNum].flags = 5;

            uint32_t popped_check = NETMSG_POPS32();
            v10 = sithNet_checksum;
            if ( v10 != popped_check )
            {
                sithMulti_verbosePrintf("Bad checksum %x vs %x\n", v10, popped_check);
                // Altered: keep retail level validation for DirectPlay games.
                if (stdComm_bDirectPlay)
                {
                    NETMSG_START;
                    NETMSG_PUSHS32(4);
                    NETMSG_PUSHS32(0);
                    NETMSG_END(DSS_JOINING);
                    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);
                    return 1;
                }
            }

            sithMulti_verbosePrintf("Sending the final\n");
            NETMSG_START;
            NETMSG_PUSHS32(0);
            NETMSG_PUSHF32(0.25);
            NETMSG_END(DSS_JOINING);
            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, v1, 1, 0);

            sithMulti_SyncPlayers(v1, 0);
            sithNet_bNeedsFullThingSyncForLeaveJoin = 1;
            sithMulti_newPlayerId = v1;
            if (!sithMulti_SendsLevelAtOnce())
                sithMulti_JoinerStart();
            stdComm_currentBigSyncStage = 2;
            stdComm_dword_832208 = 0;
            stdComm_dword_832200 = 0;
            stdComm_dword_832210 = 0;
            sithNet_dword_832620 = 0;
        }
    }
    return 1;
}

void stdComm_cogMsg_SendEnumPlayers(int sendtoId)
{
    NETMSG_START_2;

    DirectPlay_EnumPlayers(0);


    NETMSG_PUSHU8(DirectPlay_numPlayers);

    for (int i = 0; i < DirectPlay_numPlayers; i++)
    {
        NETMSG_PUSHS32(DirectPlay_aPlayers[i].dpId)
    }

    NETMSG_END_2(DSS_ENUMPLAYERS);
    sithComm_SendMsgToPlayer(&stdComm_cogMsgTmp, sendtoId, 1, 1);
}

int stdComm_cogMsg_HandleEnumPlayers(SithMessage *msg)
{
    int v2; // ebx
    int v3; // edi
    uint32_t v4; // eax
    sithDplayPlayer* v5; // ecx
    int32_t result; // eax

    NETMSG_IN_START(msg);

    uint8_t arg0 = NETMSG_POPU8();

    if ( !sithNet_isServer && !stdComm_dword_8321E8 && (g_submodeFlags & 8) != 0 )
    {
        DirectPlay_EnumPlayers(0);
        v2 = 0;
        if ( !arg0 )
        {
LABEL_11:
            result = 1;
            stdComm_dword_8321E8 = 1;
            return result;
        }
        while ( 1 )
        {
            v3 = NETMSG_POPS32();
            for (v4 = 0; v4 < DirectPlay_numPlayers; v4++)
            {
                v5 = &DirectPlay_aPlayers[v4];
                if ( v3 == v5->dpId )
                    break;
            }
            if ( v4 == DirectPlay_numPlayers )
                break;
            if ( ++v2 >= arg0 )
                goto LABEL_11;
        }
        DirectPlay_StartSession(&stdComm_dplayIdSelf, jkPlayer_playerShortName);
    }
    return 1;
}

// Complete the reservation made by ProcessJoinRequest.
static void sithMulti_CompleteJoin(int slot, int id)
{
    jkPlayer_playerInfos[slot].playerNetId = id;
    sithMulti_SyncPlayers(id, 1);
#ifdef PLATFORM_JKZONE
    // Zone clients accept WELCOME from the host. Give every peer the new
    // name and actor before scores arrive, just as a browser host does.
    if (stdComm_JKZone_bActive && sithNet_isServer && sithMulti_IsCoop())
    {
        // sithMulti_Update notifies ready/vote once when it ends the sync.
        sithMulti_ActivateJoined(slot, id, 0);
        sithMulti_SendWelcome(id, slot, -1);
        return;
    }
#endif
    // Other transports and competitive play keep the self-announcement.
    sithMulti_SendWelcome(id, slot, id);
}

// Added: a mine or a charge that lies in wait, in a campaign. Who comes in is
// told of these: they stay until somebody steps on them, and a game that doesn't
// have one neither shows it nor feels it. Shots on their way and explosions are
// over by then, and left out, as in any match.
static int sithMulti_IsLaid(const SithThing* pThing)
{
    return pThing->type == SITH_THING_WEAPON && sithMulti_IsCoop()
        && (pThing->attach_flags || (pThing->moveType == SITH_MT_PHYSICS && rdVector_IsZero3(&pThing->physicsParams.vel)));
}

// Added: what stands on, or hangs from, another thing, for who comes into a
// campaign. A lift that is described to them anew (stage 3 below) has let go of
// what was on it in their game. And charges on the walls. Leave connected players to
// their own games. Unused, disabled walkplayers can ride movers too
// (the opening of Nar Shaddaa). A late joiner needs those links.
static void sithMulti_CoopSyncAttachments(int idTo)
{
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    for (int i = 0; i <= pWorld->numThings; i++)
    {
        SithThing* pThing = &pWorld->aThings[i];
        if (!sithThing_CanSync(pThing) || pThing->type == SITH_THING_EXPLOSION
            || (pThing->type == SITH_THING_PLAYER && (!(pThing->flags & SITH_TF_DISABLED)
                || (pThing->actorParams.pPlayer && (pThing->actorParams.pPlayer->flags & 1))))
            || (pThing->type == SITH_THING_WEAPON && !sithMulti_IsLaid(pThing)))
            continue;
        if (pThing->attach_flags & (SITH_ATTACH_THING | SITH_ATTACH_THINGFACE))
        {
            if (!pThing->attachedThing || !sithThing_CanSync(pThing->attachedThing))
                continue;
        }
        else if (!(pThing->attach_flags & SITH_ATTACH_SURFACE) || pThing->type != SITH_THING_WEAPON)
            continue;
        sithDSSThing_Attachment(pThing, idTo, 1, 1);
        // Attaching subtracts the carrier's velocity. Restore the relative
        // velocity from the host *after* linking, on the same reliable stream.
        if (pThing->moveType == SITH_MT_PHYSICS && (pThing->attach_flags & SITH_ATTACH_THINGFACE))
            sithDSSThing_Pos(pThing, idTo, 1);
    }
}

void sithMulti_Update(int msecDeltaTime)
{
    uint32_t v2; // esi
    SithSurface *v8; // edx
    SithSurface *v9; // ecx
    SithSector *v11; // esi
    SithThing *v14; // esi
    uint32_t deltaMsa; // [esp+18h] [ebp+4h]

    if (!sithNet_isMulti)
        return;

#ifdef PLATFORM_JKZONE
    // Added: publish local player's first-person POV weapon model, animations,
    // sway, HUD bars, and palette flashes to the room's spectator feed
    // (host and joiners alike).
    if ( stdComm_JKZone_bActive )
        stdComm_JKZone_FeedPovFrame();
#endif

    sithThing_SyncThings();
    sithSurface_SyncSurfaces();
    sithSector_SyncSectors();
    if ( sithMulti_IsCoop() )
        jkCoop_Tick();
    if ( sithMulti_quitGameState && sithTime_g_msecGameTime > sithMulti_msecQuitGameTime )
    {
        if ( sithMulti_quitGameState == 1 )
        {
            sithMulti_quitGameState = 0;
            sithMain_SetEndLevel();
        }
        else if ( sithMulti_quitGameState == 2 )
        {
            sithMulti_quitGameState = 0;
            sithMain_set_sithmode_5();
        }
    }
    else if ( sithNet_isServer )
    {
#ifdef PLATFORM_JKZONE
        // Added: spectator chat and periodic/on-demand JKF1 keyframes for
        // the room's feed (stdComm_JKZone_FeedFrame calls sithMulti_FeedKeyframe).
        if ( stdComm_JKZone_bActive )
            stdComm_JKZone_FeedFrame();
#endif
        if ( sithNet_bSyncScores )
        {
            sithNet_bSyncScores = 0;
            sithMulti_SyncPlayers(-1, 0);
        }
        if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_TIMELIMIT) != 0 && sithTime_g_msecGameTime > sithNet_multiplayer_timelimit )
        {
            stdString_WcharToChar(std_g_genBuffer, sithStrTable_GetUniStringWithFallback("MULTI_TIMELIMIT"), 127);
            std_g_genBuffer[127] = 0;
            sithConsole_PrintString(std_g_genBuffer);
            sithConsole_AlertSound();
            v2 = strlen(std_g_genBuffer) + 1;
            if ( v2 >= 0x80 )
                v2 = 128;

            NETMSG_START;

            NETMSG_PUSHS32(-1);
            NETMSG_PUSHS32(-1);
            NETMSG_PUSHS32(v2);
            NETMSG_PUSHSTR(std_g_genBuffer, v2);
            NETMSG_END(DSS_CHAT);

            sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, -1, 1, 1);
            sithMulti_bTimelimitMet = 1;
            sithNet_MultiModeFlags &= ~MULTIMODEFLAG_TIMELIMIT;
        }
        if ( sithNet_bNeedsFullThingSyncForLeaveJoin )
        {
            if ( sithMulti_quitGameState )
            {
                if ( sithMulti_newPlayerId && sithMulti_IsCoop() ) // Added
                    sithMulti_SendJoinLater(sithMulti_newPlayerId);
                else if ( sithMulti_newPlayerId )
                {
                    NETMSG_START;

                    NETMSG_PUSHS32(3);
                    NETMSG_PUSHS32(0);
                    NETMSG_END(DSS_JOINING);
                    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, sithMulti_newPlayerId, 1, 0);
                }
                sithNet_bNeedsFullThingSyncForLeaveJoin = 0;
                sithMulti_newPlayerId = 0;
                stdComm_currentBigSyncStage = 2;
                stdComm_dword_832208 = 0;
            }
            else
            {
                // JK Zone and v2 campaigns capture one consistent level per
                // welcome. Ordinary GNS matches pace uploads by peer backlog.
                const int bAtOnce = sithMulti_SendsLevelAtOnce();
                uint32_t interval = MULTI_BIG_UPDATE_INTERVAL_MS;
#ifdef PLATFORM_GNS
                if (!bAtOnce)
                    interval = stdComm_GNS_JoinerIntervalMs(sithMulti_newPlayerId);
#endif
                uint32_t update_steps = (sithMulti_msecWelcomeUpdateInterval + msecDeltaTime) / interval;
                sithMulti_msecWelcomeUpdateInterval = (sithMulti_msecWelcomeUpdateInterval + msecDeltaTime) % interval;
                //printf("steps %x %x %x\n", update_steps, stdComm_currentBigSyncStage, stdComm_dword_832208);
                // Fixed: no step after the last. In a small level, on a slow
                // computer, those left over went through it all once more, for
                // player 0, which emptied the new player's seat again.
                for (uint32_t i = 0; sithNet_bNeedsFullThingSyncForLeaveJoin && (bAtOnce || i < update_steps); i++)
                {
                    switch ( stdComm_currentBigSyncStage )
                    {
                    case 1:
                        while (stdComm_dword_832208 < sithWorld_g_pCurrentWorld->numSectors)
                        {
                            v11 = &sithWorld_g_pCurrentWorld->aSectors[stdComm_dword_832208++];
                            if (v11->flags & SITH_SECTOR_SYNC )
                            {
                                sithDSS_SectorStatus(v11, sithMulti_newPlayerId, 1);
                                break;
                            }
                            else if (v11->flags & (SITH_SECTOR_ADJOINSOFF | SITH_SECTOR_COOP_CHANGED))
                            {
                                sithDSS_SectorFlags(v11, sithMulti_newPlayerId, 1);
                                break;
                            }
                        }

                        if ( stdComm_dword_832208 >= sithWorld_g_pCurrentWorld->numSectors )
                        {
                            stdComm_dword_832208 = 0;
                            stdComm_currentBigSyncStage = 3;
                            stdComm_dword_832208 = 0;
                        }
                        ++stdComm_dword_832210;
                        continue;
                    case 2:
                        while (stdComm_dword_832208 < sithWorld_g_pCurrentWorld->numSurfaces)
                        {
                            v8 = &sithWorld_g_pCurrentWorld->surfaces[stdComm_dword_832208++];
                            if (v8->flags & SITH_SURFACE_CHANGED)
                            {
                                sithDSS_SurfaceStatus(v8, sithMulti_newPlayerId, 1);
                                break;
                            }
                        }
                        
                        if ( stdComm_dword_832208 >= sithWorld_g_pCurrentWorld->numSurfaces )
                        {
                            stdComm_dword_832208 = 0;
                            stdComm_currentBigSyncStage = 1;
                            stdComm_dword_832208 = 0;
                        }
                        ++stdComm_dword_832200;
                        continue;
                    case 3:
                        // Sync stage 3 (TODO: is there an off-by-one here...? not touching it for now.)
                        while (stdComm_dword_832208 <= sithWorld_g_pCurrentWorld->numThings)
                        {
                            v14 = &sithWorld_g_pCurrentWorld->aThings[stdComm_dword_832208++];
                            if ( sithThing_CanSync(v14) )
                            {
                                if ( v14->type != SITH_THING_WEAPON && v14->type != SITH_THING_EXPLOSION || sithMulti_IsLaid(v14) )
                                {
                                    int bIsCoopSync = sithMulti_IsCoop();
                                    if ( (v14->guid & 0xFFFF0000) != 0 || (bIsCoopSync && v14->moveType == SITH_MT_PATH) )
                                        sithDSSThing_FullDescription(v14, sithMulti_newPlayerId, 1);
                                    else
                                        sithDSSThing_UpdateState(v14, sithMulti_newPlayerId, 1);

                                    sithDSSThing_Pos(v14, sithMulti_newPlayerId, 0);
                                    if ( v14->type == SITH_THING_WEAPON )
                                        jkCoop_SendLaidBy(v14, sithMulti_newPlayerId);
                                    jkCoop_SendWeight(v14, sithMulti_newPlayerId, 1); // Added

                                    // Added: co-op late-join sync for living & dead AI puppets and AI sabers,
                                    // and for what a script has set going: a pump, a ship that takes off
                                    if ( bIsCoopSync )
                                    {
                                        if ( v14->renderData.puppet )
                                            sithDSS_PuppetStatus(v14, sithMulti_newPlayerId, 1);
                                        if ( v14->type == SITH_THING_ACTOR && v14->playerInfo )
                                            jkDSS_SendActorSaberTo(v14, sithMulti_newPlayerId);
                                    }
                                    else if (v14->type == SITH_THING_CORPSE || ((v14->type == SITH_THING_ACTOR || v14->type == SITH_THING_PLAYER) && v14->flags & SITH_TF_DEAD)) {
                                        if (v14->renderData.puppet)
                                            sithDSS_PuppetStatus(v14, sithMulti_newPlayerId, 255);
                                    }
                                    break; // Weird?
                                }
                            }
                        }

                        if (stdComm_dword_832208 > sithWorld_g_pCurrentWorld->numThings)
                        {
                            stdComm_dword_832208 = 0;
                            stdComm_currentBigSyncStage = 4;
                            stdComm_dword_832208 = 0;
                        }
                        ++sithNet_dword_832620;

                        continue;
                    case 4:
                        if ( stdComm_dword_832208 >= sithMulti_numRemovedStaticThings
                                || (sithDSSThing_DestroyThing(sithMulti_aRemovedStaticThingsExt[stdComm_dword_832208], sithMulti_newPlayerId),
                                    ++stdComm_dword_832208,
                                    stdComm_dword_832208 >= sithMulti_numRemovedStaticThings) )
                        {
                            if (!bAtOnce)
                                sithMulti_JoinerCatchUp();
                            if ( sithMulti_IsCoop() && sithWorld_g_pCurrentWorld )
                            {
                                // Late-join Co-op sync: COG states, surface anims, and jkCoop shared state
                                for (uint32_t c = 0; c < sithWorld_g_pCurrentWorld->numCogs; ++c)
                                {
                                    sithCog* pCog = &sithWorld_g_pCurrentWorld->aCogs[c];
                                    if ( (pCog->flags & SITH_COG_LOCAL) == 0 )
                                        sithDSSCog_SyncCogState(pCog, sithMulti_newPlayerId, 1);
                                }
                                sithMulti_CoopSyncAttachments(sithMulti_newPlayerId);
                                sithSurface_CoopSyncTo(sithMulti_newPlayerId);
                                jkCoop_SyncAllSharedStateTo(sithMulti_newPlayerId);
                                jkCoopShow_SyncTo(sithMulti_newPlayerId);
                                jkCoopVerbs_SyncTo(sithMulti_newPlayerId);
                                jkCoopStart_TellScene(sithMulti_newPlayerId);
                            }
                            if ( (sithNet_MultiModeFlags & MULTIMODEFLAG_TEAMS) != 0 && (sithNet_MultiModeFlags & MULTIMODEFLAG_100) != 0 )
                                jkPlayer_playerInfos[sithMulti_curWelcomePlayerNum].teamNum = (sithMulti_curWelcomePlayerNum & 1) + 1;
                            sithMulti_verbosePrintf("Last sync %x %x\n", sithMulti_newPlayerId, sithMulti_curWelcomePlayerNum);
                            sithMulti_CompleteJoin(sithMulti_curWelcomePlayerNum, sithMulti_newPlayerId);

                            sithNet_bNeedsFullThingSyncForLeaveJoin = 0;
                            sithMulti_newPlayerId = 0;
                            stdComm_currentBigSyncStage = 2;
                            stdComm_dword_832208 = 0;
                            // Altered: wait for the DirectPlay peer's WELCOME before
                            // broadcasting its slot. An empty score update can arrive
                            // after its direct WELCOME to the other retail peers.
                            if (!stdComm_bDirectPlay)
                                sithNet_bSyncScores = 1;
                            jkCoop_NotifyPlayerCountChanged();
                        }
                        continue;
                    default:
                        return;
                    }                    
                }
            }
        }
    }
}

uint32_t sithMulti_GetPlayerIndexByID(int playerID)
{
    uint32_t result; // eax
    SithPlayer* i; // ecx

    result = 0;
    if ( !jkPlayer_maxPlayers )
        return -1;
    for ( i = &jkPlayer_playerInfos[0]; playerID != i->playerNetId; ++i )
    {
        if ( ++result >= jkPlayer_maxPlayers )
            return -1;
    }
    return result;
}

int sithMulti_Ping(int idTo)
{
    sithMulti_msecPingStartTime = sithTime_g_msecGameTime;
    sithComm_netMsgTmp.pktData[0] = sithTime_g_msecGameTime;
    sithComm_netMsgTmp.netMsg.msg_size = 4;
    sithComm_netMsgTmp.netMsg.flag_maybe = 0;
    sithComm_netMsgTmp.netMsg.cogMsgId = DSS_PING;
    return sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 0);
}

int sithMulti_map_init_related()
{
    sithNet_MultiModeFlags = sithMulti_multiModeFlags;
    sithNet_scorelimit = stdComm_dword_832204;
    sithNet_multiplayer_timelimit = sithMulti_multiplayerTimelimit;

    for (uint32_t i = 0; i < 0x20; i++)
    {
        sithPlayer_Reset(i);
        sithPlayer_Startup(i);
    }

    sithNet_teamScore[0] = 0;
    sithNet_teamScore[1] = 0;
    sithNet_teamScore[2] = 0;
    sithNet_teamScore[3] = 0;
    sithNet_teamScore[4] = 0;

    sithPlayer_ShowPlayer(0, stdComm_dplayIdSelf);
    sithPlayer_SetLocalPlayer(0);
    sithPlayer_ResetPalEffects();

    stdComm_DoReceive();
    return 1;
}

int sithMulti_ResetNetState()
{
    sithNet_isMulti = 0;
    sithNet_isServer = 1;
    sithMulti_ClearCoopFlags();
    jkCoop_ResetSession();

    for (uint32_t i = 0; i < 0x20; i++)
    {
        sithPlayer_Reset(i);
        sithPlayer_Startup(i);
    }

    sithNet_teamScore[0] = 0;
    sithNet_teamScore[1] = 0;
    sithNet_teamScore[2] = 0;
    sithNet_teamScore[3] = 0;
    sithNet_teamScore[4] = 0;

    stdComm_DoReceive();
    return 1;
}

void sithMulti_CleanupThings(SithWorld *pWorld)
{
    sithMulti_numRemovedStaticThings = 0;

    for (int i = 0; i < pWorld->numThingsLoaded; i++)
    {
        SithThing *pThing = &pWorld->aThings[i];
        if ( pThing->type == SITH_THING_CORPSE ) // type 2
        {
            sithThing_RemoveThing(pThing);
        }
        else if ( sithNet_isMulti == 0 )
        {
            pThing->flags |= 0x100;
        }
    }
}

void sithMulti_RemovePlayer(int playerNum)
{
    char16_t buf[128];
    char16_t *fmt = sithStrTable_GetUniStringWithFallback("%s_HAS_LEFT_THE_GAME");
    jk_snwprintf(buf, 0x80, fmt, jkPlayer_playerInfos[playerNum].player_name);
    sithConsole_PrintWString(buf);
    sithConsole_AlertSound();

    if ( jkPlayer_playerInfos[playerNum].playerNetId == sithNet_serverNetId )
    {
        char16_t *serverMsg = sithStrTable_GetUniStringWithFallback("SERVER_LEFT_GAME");
        sithConsole_PrintWString(serverMsg);
        sithConsole_AlertSound();
        if ( sithMulti_quitGameState != 2 || sithMulti_msecQuitGameTime < sithTime_g_msecGameTime + 5000 )
        {
            sithMulti_quitGameState = 2;
            sithMulti_msecQuitGameTime = sithTime_g_msecGameTime + 5000;
        }
    }

    sithSoundClass_StopSound(jkPlayer_playerInfos[playerNum].pLocalPlayer, 0);
    sithPlayer_Startup(playerNum);

    if ( sithNet_isServer )
    {
        sithCog_BroadcastMessage(SITH_MESSAGE_JOIN, 3, jkPlayer_playerInfos[playerNum].pLocalPlayer->guid, 0, playerNum);
    }
}

void sithMulti_ProcessPlayerJoin(int playerNum)
{
    char16_t buf[128];
    char16_t *fmt = sithStrTable_GetUniStringWithFallback("%s_HAS_JOINED_THE_GAME");
    jk_snwprintf(buf, 0x80, fmt, jkPlayer_playerInfos[playerNum].player_name);
    sithConsole_PrintWString(buf);

    jkPlayer_playerInfos[playerNum].msecLastCommTime = sithTime_g_msecGameTime;

    if ( sithNet_isServer )
    {
        sithCog_BroadcastMessage(SITH_MESSAGE_JOIN, 3, jkPlayer_playerInfos[playerNum].pLocalPlayer->guid, 0, playerNum);
    }

    if ( sithMulti_pfNewPlayerJoinedCallback )
    {
        sithMulti_pfNewPlayerJoinedCallback();
    }

    sithDSSThing_UpdateState(sithPlayer_g_pLocalPlayerThing, -1, 0xFF);
}

void sithMulti_FinishJoining(int code, int param2, int playerId)
{
    NETMSG_START;

    NETMSG_PUSHS32(code);
    NETMSG_PUSHS32(param2);
    NETMSG_END(0x24);

    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, playerId, 1, 0);
}

void sithMulti_ReconcileRestoredThings(void)
{
    // The save loader tears down the old world before replaying its things.
    // Keep only real removals for the final stage of the next player's join.
    int count = sithMulti_numRemovedStaticThings;
    sithMulti_numRemovedStaticThings = 0;
    for (int i = 0; i < count; ++i)
    {
        int guid = sithMulti_aRemovedStaticThingsExt[i];
        SithThing* thing = sithThing_GetGuidThing(guid);
        if (!thing || thing->guid != guid)
            sithMulti_RemoveStaticThing(guid);
    }
}

static void sithMulti_SendLevel(int idTo)
{
    SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    if (!pWorld)
        return;

    for (int i = 0; i < pWorld->numSurfaces; i++)
    {
        SithSurface* pSurf = &pWorld->surfaces[i];
        if (pSurf->flags & SITH_SURFACE_CHANGED)
            sithDSS_SurfaceStatus(pSurf, idTo, 1);
    }

    for (int i = 0; i < pWorld->numSectors; i++)
    {
        SithSector* pSector = &pWorld->aSectors[i];
        if (pSector->flags & SITH_SECTOR_SYNC)
            sithDSS_SectorStatus(pSector, idTo, 1);
        else if (pSector->flags & (SITH_SECTOR_ADJOINSOFF | SITH_SECTOR_COOP_CHANGED))
            sithDSS_SectorFlags(pSector, idTo, 1);
    }

    // numThings is the highest thing index in use, as in stage 3.
    for (int i = 0; i <= pWorld->numThings; i++)
    {
        SithThing* pThing = &pWorld->aThings[i];
        if (!sithThing_CanSync(pThing) || pThing->type == SITH_THING_WEAPON || pThing->type == SITH_THING_EXPLOSION)
            continue;
        // A campaign's lifts and other movers with their way there, as above.
        if ((pThing->guid & 0xFFFF0000) != 0 || (sithMulti_IsCoop() && pThing->moveType == SITH_MT_PATH))
            sithDSSThing_FullDescription(pThing, idTo, 1);
        else
            sithDSSThing_UpdateState(pThing, idTo, 1);
        sithDSSThing_Pos(pThing, idTo, 0);
        // How a body lies. A campaign's joiner got the living as well, and gets them as they are by now.
        if ((pThing->type == SITH_THING_CORPSE || ((pThing->type == SITH_THING_ACTOR || pThing->type == SITH_THING_PLAYER)
                && ((pThing->flags & SITH_TF_DEAD) || sithMulti_IsCoop())))
            && pThing->renderData.puppet)
            sithDSS_PuppetStatus(pThing, idTo, 255);
    }

    for (uint32_t i = 0; i < sithMulti_numRemovedStaticThings; i++)
        sithDSSThing_DestroyThing(sithMulti_aRemovedStaticThingsExt[i], idTo); // Fixed: the short list ends at 256
}

#ifdef PLATFORM_JKZONE
static int sithMulti_FeedPersistentKeyFlags(const char* keyFilename)
{
    if (!keyFilename || !keyFilename[0])
        return -1;
    if (!__strcmpi(keyFilename, JKRP_KEY_SIT_ARMED))
        return JKRP_SIT_ARMED_FLAGS;
    for (int i = 1; i <= JKRP_EMOTE_MAX; ++i) {
        const jkRpEmoteSpec* spec = jkRoleplay_GetEmoteSpec(i);
        if (spec && spec->isLockedPose && spec->keyFilename && !__strcmpi(keyFilename, spec->keyFilename))
            return spec->playFlags;
    }
    return -1;
}

// Snapshot the actual player puppet so this also covers poses started by a guest.
static void sithMulti_FeedPlayerPose(SithThing* player, int idTo)
{
#ifdef SITH_DEBUG_STRUCT_NAMES
    rdPuppet* puppet = player->renderData.puppet;
    if (player->type != SITH_THING_PLAYER ||
        (player->flags & (SITH_TF_DEAD | SITH_TF_DISABLED)) || !puppet)
        return;
    for (int i = 0; i < RDPUPPET_MAX_TRACKS; ++i) {
        rdPuppetTrack* track = &puppet->aTracks[i];
        if (!track->status || (track->status & 8) || !track->keyframe ||
            track->keyframe->id == (uint32_t)-1)
            continue;
        int flags = sithMulti_FeedPersistentKeyFlags(track->keyframe->name);
        if (flags >= 0) {
            sithDSSThing_PlayKey(player, track->keyframe, flags | RDKEYFRAME_RESTART_ACTIVE,
                                 track->lowPri, track->field_130, idTo, 1);
        }
    }
#else
    (void)player;
    (void)idTo;
#endif
}

// Added: a keyframe for the room's feed (spectator mode): the world as the big
// sync above sends it to a player joining now, all at once, to idTo (an id no
// player has, which stdComm_JKZone_Send hands to the feed instead of the network).
void sithMulti_FeedKeyframe(int idTo)
{
    if (!sithWorld_g_pCurrentWorld)
        return;

    sithMulti_SendLevel(idTo);
    sithMulti_SyncPlayers(idTo, 1);

    // And how each player looks, plus persistent roleplay poses.
    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; i++)
    {
        SithThing* player = jkPlayer_playerInfos[i].pLocalPlayer;
        if ((jkPlayer_playerInfos[i].flags & 1) && player) {
            jkDSS_SendPlayerLooksTo(player, idTo);
            sithMulti_FeedPlayerPose(player, idTo);
        }
    }

    // And the looping sounds playing on a thing (e.g. saber hum) or at a world
    // spot (e.g. ambient wind started by a server COG timer).
    for (int i = 0; i < SITH_MIXER_NUMPLAYINGSOUNDS; i++)
    {
        sithPlayingSound* pPlaying = &sithSoundMixer_aPlayingSounds[i];
        if (pPlaying == sithSoundMixer_hCurAmbientChannel || !pPlaying->sound
            || (pPlaying->flags & (SITHSOUNDFLAG_LOOP | SITHSOUNDFLAG_FADING)) != SITHSOUNDFLAG_LOOP)
            continue;
        int flags = pPlaying->flags & ~(SITHSOUNDFLAG_PLAYING | SITHSOUNDFLAG_PAUSED | SITHSOUNDFLAG_NO_3D
                                        | SITHSOUNDFLAG_FADE_IN | SITHSOUNDFLAG_FADE_OUT);
        if (flags & SITHSOUNDFLAG_FOLLOWSTHING)
        {
            if (!pPlaying->thing)
                continue;
            flags &= ~SITHSOUNDFLAG_ABSOLUTE;
        }
        else if (!(flags & SITHSOUNDFLAG_ABSOLUTE))
            continue;
        sithDSSThing_PlaySound((flags & SITHSOUNDFLAG_FOLLOWSTHING) ? pPlaying->thing : NULL, &pPlaying->pos,
                               pPlaying->sound, pPlaying->anonymous_5, pPlaying->maxPosition, flags,
                               pPlaying->refid, idTo, 1);
    }
}
#endif
