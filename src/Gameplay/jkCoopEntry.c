#include "jkCoopEntry.h"

#include "AI/sithAI.h"
#include "Devices/sithComm.h"
#include "Devices/sithControl.h"
#include "Dss/sithDSSThing.h"
#include "Dss/sithMulti.h"
#include "Engine/sithCamera.h"
#include "Gameplay/jkCoop.h"
#include "Gameplay/jkCoopLoadout.h"
#include "Gameplay/jkCoopStart.h"
#include "Gameplay/sithPlayer.h"
#include "Gameplay/sithTime.h"
#include "General/stdPalEffects.h"
#include "General/stdString.h"
#include "Main/jkStrings.h"
#include "Platform/stdControl.h"
#include "World/jkPlayer.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "stdPlatform.h"
#include "jk.h"

#include <string.h>

#define JK_COOP_WAIT_MAX_MS    (10000u) // then in, fight or no fight
#define JK_COOP_BEGIN_MAX_MS   (3000u)  // the same when a mission begins
#define JK_COOP_LOOK_MS        (3000u)  // a teammate picked with the arrow keys is shown this long first
#define JK_COOP_FIRE_MS        (1000u)  // who died is often still pressing Fire
#define JK_COOP_GUARD_MS       (3000u)  // can't be hurt after going in
#define JK_COOP_TELL_MS        (3000u)  // who waits this long tells the teammate
#define JK_COOP_TELL_AGAIN_MS  (20000u) // and that one again only after so long
#define JK_COOP_HOST_SILENT_MS (4000)   // nothing came from the host
#define JK_COOP_ROOM_MS        (200u)   // how often to look for a place beside the teammate
#define JK_COOP_STATE_MS       (1000u)  // how often to tell the others to leave us out
#define JK_COOP_FIGHT_SEEN_MS  (1500u)  // an enemy that hasn't seen its target for this long lost it
#define JK_COOP_FIGHT_HOLD_MS  (1500u)  // a fight is over this long after its last sign
#define JK_COOP_FIGHT_CHECK_MS (250u)
#define JK_COOP_FIGHT_SEND_MS  (2000u)
#define JK_COOP_FIGHT_NEAR     (1.5) // whoever stands this close to a fight is in it

// A player who waits to go in.
typedef struct jkCoopWait
{
    int bOn;
    int bIn;           // sithPlayer_NewPlayer may put them down
    int bBegins;       // the mission begins, and the host still falls, say
    int bHidden;       // has no body in the level yet, or anymore
    int mate;          // whom they watch, and go in beside
    int bPicked;       // with the arrow keys
    int bGo;           // Fire
    int bFireUp;       // Fire has been let go since the wait began
    int bRoom;         // there's a place beside the teammate
    int bStateSent;
    uint32_t sinceMs;
    uint32_t fireFromMs; // when Fire begins to count
    uint32_t roomMs;
    uint32_t stateMs;
    uint32_t toldMask; // teammates who know that someone will join them
} jkCoopWait;

static jkCoopWait s_wait;
static int s_bEntered = 0; // this game's player has been in this level

// The first moments after going in.
static int s_bIn = 0;
static int s_inMate = -1; // beside whom, or -1: at the checkpoint
static uint32_t s_inMs = 0;

// Which players are in a fight: the host's game knows, and tells the others.
static uint32_t s_fightMask = 0;
static uint32_t s_aFightUntilMs[32];
static uint32_t s_fightCheckedMs = 0;
static uint32_t s_fightSentMs = 0;

static int s_swipe = 0; // jkCoopEntry_Swipe's, until it's read

void jkCoopEntry_Reset(void)
{
    _memset(&s_wait, 0, sizeof(s_wait));
    s_bEntered = 0;
    s_bIn = 0;
    s_inMate = -1;
    s_inMs = 0;
    s_fightMask = 0;
    _memset(s_aFightUntilMs, 0, sizeof(s_aFightUntilMs));
    s_fightCheckedMs = 0;
    s_fightSentMs = 0;
    s_swipe = 0;
}

// ---------------------------------------------------------------------------
// Teammates

static int jkCoopEntry_IsMate(int playerNum)
{
    return jkCoop_IsPlayerAlive(playerNum)
        && jkPlayer_playerInfos[playerNum].pLocalPlayer != sithPlayer_g_pLocalPlayerThing;
}

// The next living teammate, by their number in the game, or -1. Goes all the
// way round, so it's the same one if there's nobody else.
static int jkCoopEntry_NextMate(int from, int step)
{
    for (int n = 1; n <= 32; ++n)
    {
        int i = (from + n * step) & 31;
        if (jkCoopEntry_IsMate(i))
            return i;
    }
    return -1;
}

static int jkCoopEntry_NearestMate(void)
{
    int nearest = -1;
    flex_t nearestDist = (flex_t)0.0;
    for (int i = 0; i < 32; ++i)
    {
        if (!jkCoopEntry_IsMate(i))
            continue;
        rdVector3 d;
        rdVector_Sub3(&d, &jkPlayer_playerInfos[i].pLocalPlayer->position, &sithPlayer_g_pLocalPlayerThing->position);
        flex_t dist = rdVector_Dot3(&d, &d);
        if (nearest < 0 || dist < nearestDist)
        {
            nearest = i;
            nearestDist = dist;
        }
    }
    return nearest;
}

SithThing* jkCoopEntry_GetBodyNear(const SithThing* pPlayer)
{
    SithThing* pNearest = NULL;
    flex_t nearestDist = (flex_t)0.0;
    for (int i = 0; i < 32; ++i)
    {
        SithThing* pMate = jkPlayer_playerInfos[i].pLocalPlayer;
        if (pMate == pPlayer || !jkCoop_IsPlayerAlive(i) || !pMate->sector)
            continue;
        rdVector3 d;
        rdVector_Sub3(&d, &pMate->position, &pPlayer->position);
        flex_t dist = rdVector_Dot3(&d, &d);
        if (!pNearest || dist < nearestDist)
        {
            pNearest = pMate;
            nearestDist = dist;
        }
    }
    return pNearest;
}

// ---------------------------------------------------------------------------
// Fights. Enemies think in the host's game alone, and only there everybody's
// hits show.

static void jkCoopEntry_NoteFight(const SithThing* pPlayer)
{
    for (int i = 0; i < 32; ++i)
    {
        if (jkPlayer_playerInfos[i].pLocalPlayer == pPlayer)
            s_aFightUntilMs[i] = sithTime_g_msecGameTime + JK_COOP_FIGHT_HOLD_MS;
    }
}

void jkCoopEntry_NoteHurt(SithThing* pPlayer, SithThing* pSource)
{
    if (!sithNet_isServer || !pPlayer || !pSource || !jkCoop_IsActive())
        return;
    SithThing* pAttacker = sithThing_GetThingParent(pSource);
    if (pAttacker && pAttacker->type == SITH_THING_PLAYER) // a fall, or a teammate's shot
        return;
    jkCoopEntry_NoteFight(pPlayer);
}

static int jkCoopEntry_AreNear(int a, int b)
{
    if (!jkCoop_IsPlayerAlive(a) || !jkCoop_IsPlayerAlive(b))
        return 0;
    rdVector3 d;
    rdVector_Sub3(&d, &jkPlayer_playerInfos[a].pLocalPlayer->position, &jkPlayer_playerInfos[b].pLocalPlayer->position);
    return rdVector_Dot3(&d, &d) < (flex_t)(JK_COOP_FIGHT_NEAR * JK_COOP_FIGHT_NEAR);
}

static void jkCoopEntry_UpdateFights(void)
{
    uint32_t now = sithTime_g_msecGameTime;
    if (now - s_fightCheckedMs < JK_COOP_FIGHT_CHECK_MS)
        return;
    s_fightCheckedMs = now;

    for (int i = 0; i <= sithAI_inittedActors && i < SITHAI_MAX_ACTORS; ++i)
    {
        const SithAIControlBlock* pEnemy = &sithAI_actors[i];
        if (!pEnemy->pClass || !pEnemy->thing || !pEnemy->pDistractor)
            continue;
        if ((pEnemy->flags & SITHAI_MODE_ACTIVE) == 0 || (pEnemy->flags & (SITHAI_MODE_SLEEPING | SITHAI_MODE_DISABLED)) != 0)
            continue;
        if ((pEnemy->thing->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED)) != 0)
            continue;
        if (pEnemy->pDistractor->type != SITH_THING_PLAYER || now - (uint32_t)pEnemy->field_204 > JK_COOP_FIGHT_SEEN_MS)
            continue;
        if (jkCoop_ComputeActorKillScoreDelta(pEnemy->thing) > 0)
            jkCoopEntry_NoteFight(pEnemy->pDistractor);
    }

    uint32_t targets = 0;
    for (int i = 0; i < 32; ++i)
    {
        if (s_aFightUntilMs[i] > now)
            targets |= 1u << i;
    }
    // Enemies go for one player at a time, but shoot at a group.
    uint32_t mask = targets;
    for (int i = 0; i < 32; ++i)
    {
        for (int j = 0; j < 32 && (mask & (1u << i)) == 0; ++j)
        {
            if ((targets & (1u << j)) != 0 && jkCoopEntry_AreNear(i, j))
                mask |= 1u << i;
        }
    }
    if (mask != s_fightMask || now - s_fightSentMs >= JK_COOP_FIGHT_SEND_MS)
    {
        s_fightMask = mask;
        s_fightSentMs = now;
        jkCoopEntry_SendFights(-1);
    }
}

int jkCoopEntry_IsInFight(int playerNum)
{
    return playerNum >= 0 && playerNum < 32 && (s_fightMask & (1u << playerNum)) != 0;
}

void jkCoopEntry_SendFights(int idTo)
{
    if (!jkCoop_IsActive() || !sithNet_isServer || !(sithMessage_g_outputstream & 1))
        return;
    NETMSG_START;
    NETMSG_PUSHU8(JK_COOP_CHECKPOINT_FIGHTS);
    NETMSG_PUSHU32(s_fightMask);
    NETMSG_END(DSS_COOP_CHECKPOINT);
    sithComm_SendMsgToPlayer(&sithComm_netMsgTmp, idTo, 1, 1);
}

void jkCoopEntry_SetFights(uint32_t mask)
{
    s_fightMask = mask;
}

// ---------------------------------------------------------------------------
// Waiting

int jkCoopEntry_IsWaiting(void)
{
    return s_wait.bOn;
}

int jkCoopEntry_GetMate(void)
{
    return s_wait.bOn ? s_wait.mate : -1;
}

void jkCoopEntry_GoNow(void)
{
    if (s_wait.bOn)
        s_wait.bGo = 1;
}

static int jkCoopEntry_HasRoomBeside(int mate)
{
    SithSector* pSector = NULL;
    rdVector3 pos, pyr;
    return jkCoop_FindSpotBeside(sithPlayer_g_pLocalPlayerThing, mate, &pSector, &pos, &pyr) != 0;
}

static void jkCoopEntry_LookAtMate(int bNewMate)
{
    if (jkCoopStart_IsScene())
        return; // the mission opens with one

    SithThing* pMate = jkPlayer_playerInfos[s_wait.mate].pLocalPlayer;
    for (int i = 0; i < 2; ++i)
    {
        if (sithCamera_g_aCameras[i].pPrimaryFocusThing != pMate)
            sithCamera_SetCameraFocus(&sithCamera_g_aCameras[i], pMate, NULL);
    }
    // From behind them. Not from their eyes, and not from the camera of
    // someone's death, but a scene that the level shows goes on.
    if (bNewMate || sithCamera_g_pCurCamera == &sithCamera_g_aCameras[0] || sithCamera_g_pCurCamera == &sithCamera_g_aCameras[5])
        sithCamera_SetCurrentCamera(&sithCamera_g_aCameras[1]);
    sithWorld_g_pCurrentWorld->pCameraFocusThing = pMate;
}

// The teammate someone will turn up beside hears of it once, if it takes a while.
// A big fight has deaths all the time: not of every one from the same player.
static void jkCoopEntry_TellMate(void)
{
    static uint32_t s_aToldMs[32];
    const uint32_t nowMs = stdPlatform_GetTimeMsec();
    if (nowMs - s_wait.sinceMs < JK_COOP_TELL_MS
        || (s_wait.toldMask & (1u << s_wait.mate)) != 0 || !jkCoopEntry_IsInFight(s_wait.mate) || !(sithMessage_g_outputstream & 1))
        return;
    s_wait.toldMask |= 1u << s_wait.mate;
    if (s_aToldMs[s_wait.mate] && nowMs - s_aToldMs[s_wait.mate] < JK_COOP_TELL_AGAIN_MS)
        return;
    s_aToldMs[s_wait.mate] = nowMs | 1;
    char16_t wText[JK_COOP_ENTRY_LINE_LEN];
    char aText[JK_COOP_ENTRY_LINE_LEN];
    jk_snwprintf(wText, JK_COOP_ENTRY_LINE_LEN, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_JOIN_TELL"),
        sithPlayer_g_pLocalPlayer->player_name);
    stdString_WcharToChar(aText, wText, JK_COOP_ENTRY_LINE_LEN - 1);
    aText[JK_COOP_ENTRY_LINE_LEN - 1] = 0;
    sithMulti_SendChatTo(aText, -1, -1, jkPlayer_playerInfos[s_wait.mate].playerNetId);
}

static void jkCoopEntry_Watch(int mate)
{
    s_wait.mate = mate;
    s_wait.bRoom = jkCoopEntry_HasRoomBeside(mate);
    s_wait.roomMs = stdPlatform_GetTimeMsec();
    jkCoopEntry_LookAtMate(1);
}

static void jkCoopEntry_Pick(int mate)
{
    s_wait.sinceMs = stdPlatform_GetTimeMsec();
    s_wait.fireFromMs = s_wait.sinceMs; // they know what they're doing
    s_wait.bPicked = 1;
    s_wait.bGo = 0;
    jkCoopEntry_Watch(mate);
}

static void jkCoopEntry_Begin(int mate)
{
    SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;

    _memset(&s_wait, 0, sizeof(s_wait));
    s_wait.bOn = 1;
    s_wait.sinceMs = stdPlatform_GetTimeMsec();
    s_wait.fireFromMs = s_wait.sinceMs + JK_COOP_FIRE_MS;
    // Who joins has no body yet, and who fell into the depths none that anyone
    // should see. Others lie where they died.
    s_wait.bHidden = !s_bEntered || (pPlayer->actorParams.flags & SITH_AF_FALLKILLED) != 0;
    s_bIn = 0;
    pPlayer->flags |= SITH_TF_DEAD | (s_wait.bHidden ? SITH_TF_DISABLED : 0);
    // The fall is over, and with it the dark that came with it.
    pPlayer->actorParams.flags &= ~SITH_AF_FALLKILLED;
    stdPalEffects_ResetEffect(stdPalEffects_GetEffectPointer(sithPlayer_g_pLocalPlayer->palEffectsIdx1));
    jkCoopEntry_Watch(mate);
}

int jkCoopEntry_Hold(SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || jkCoop_IsWatching() || !pPlayer || pPlayer != sithPlayer_g_pLocalPlayerThing)
        return 0;
    if (s_wait.bOn)
        return !s_wait.bIn;
    // A mission begins for everyone at once, fight or no fight. The host is the
    // first, and some missions begin with a fall: beside them once they stand.
    if (!s_bEntered && sithNet_isServer)
        return 0;
    int bBegins = !s_bEntered && jkCoopLoadout_WasInLastMission();

    // The host for who joins, whoever is nearest for who died.
    int mate = s_bEntered ? jkCoopEntry_NearestMate() : jkCoopEntry_NextMate(-1, 1);
    if (mate < 0)
        return 0;
    if ((bBegins || !jkCoopEntry_IsInFight(mate)) && jkCoopEntry_HasRoomBeside(mate))
    {
        s_wait.bOn = 1;
        s_wait.bIn = 1;
        s_wait.mate = mate;
        return 0;
    }
    jkCoopEntry_Begin(mate);
    s_wait.bBegins = bBegins;
    return 1;
}

void jkCoopEntry_Entered(SithThing* pPlayer)
{
    if (!jkCoop_IsActive() || jkCoop_IsWatching() || !pPlayer || pPlayer != sithPlayer_g_pLocalPlayerThing)
        return;

    int bBegins = !s_bEntered && (sithNet_isServer || jkCoopLoadout_WasInLastMission());
    s_bEntered = 1;
    _memset(&s_wait, 0, sizeof(s_wait));
    if (sithWorld_g_pCurrentWorld)
        sithWorld_g_pCurrentWorld->pCameraFocusThing = pPlayer;
    sithControl_msIdle = 0; // they see the level, not themselves

    s_inMate = jkCoop_GetRespawnMate();
    s_inMs = stdPlatform_GetTimeMsec();
    s_bIn = !bBegins || jkCoopEntry_IsInFight(s_inMate);
}

int jkCoopEntry_IsProtected(const SithThing* pThing)
{
    return s_bIn && pThing && pThing == sithPlayer_g_pLocalPlayerThing
        && stdPlatform_GetTimeMsec() - s_inMs < JK_COOP_GUARD_MS;
}

// Whoever waits is out of the world: nothing hits, stops or hunts them.
static void jkCoopEntry_KeepOut(void)
{
    SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;
    uint32_t now = stdPlatform_GetTimeMsec();
    uint32_t want = SITH_TF_DEAD | (s_wait.bHidden ? SITH_TF_DISABLED : 0);
    if ((pPlayer->flags & want) != want)
    {
        pPlayer->flags |= want;
        s_wait.bStateSent = 0;
    }
    if (s_wait.bHidden)
    {
        SithThing* pMate = jkPlayer_playerInfos[s_wait.mate].pLocalPlayer;
        if (pMate->sector)
        {
            rdVector_Copy3(&pPlayer->position, &pMate->position);
            sithThing_SetSector(pPlayer, pMate->sector, 0);
        }
    }
    // Again and again, as every game that hears of a new player shows them.
    if (!s_wait.bStateSent || now - s_wait.stateMs >= JK_COOP_STATE_MS)
    {
        s_wait.bStateSent = 1;
        s_wait.stateMs = now;
        if (sithMessage_g_outputstream && pPlayer->sector)
            sithDSSThing_UpdateState(pPlayer, -1, 255);
    }
}

static int jkCoopEntry_IsTime(void)
{
    uint32_t waited = stdPlatform_GetTimeMsec() - s_wait.sinceMs;
    if (s_wait.bBegins)
        return s_wait.bRoom || waited >= JK_COOP_BEGIN_MAX_MS;
    if (waited >= JK_COOP_WAIT_MAX_MS)
        return 1;
    if (!s_wait.bGo && ((s_wait.bPicked && waited < JK_COOP_LOOK_MS) || jkCoopEntry_IsInFight(s_wait.mate)))
        return 0;
    return s_wait.bRoom;
}

void jkCoopEntry_Tick(void)
{
    if (!jkCoop_IsActive() || !sithWorld_g_pCurrentWorld || !sithPlayer_g_pLocalPlayerThing)
        return;
    if (sithNet_isServer)
        jkCoopEntry_UpdateFights();
    if (!s_wait.bOn)
        return;

    int bMate = jkCoopEntry_IsMate(s_wait.mate);
    if (!bMate)
    {
        // They died or left: the next one, on the same clock.
        int next = jkCoopEntry_NextMate(s_wait.mate, 1);
        if (next >= 0)
        {
            jkCoopEntry_Watch(next);
            bMate = 1;
        }
    }
    else if (stdPlatform_GetTimeMsec() - s_wait.roomMs >= JK_COOP_ROOM_MS)
    {
        s_wait.bRoom = jkCoopEntry_HasRoomBeside(s_wait.mate);
        s_wait.roomMs = stdPlatform_GetTimeMsec();
    }

    if (!bMate || jkCoopEntry_IsTime())
    {
        SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;
        s_wait.bIn = 1;
        pPlayer->flags &= ~SITH_TF_DISABLED;
        sithPlayer_NewPlayer(pPlayer);
        return;
    }
    jkCoopEntry_KeepOut();
    jkCoopEntry_LookAtMate(0);
    if (!s_wait.bBegins)
        jkCoopEntry_TellMate();
}

// ---------------------------------------------------------------------------
// Keys

void jkCoopEntry_Swipe(int step)
{
    s_swipe = step;
}

// Whether this player has the page's touch controls instead of keys: a tap
// does what Fire does here, and a swipe what the arrow keys do.
static int jkCoopEntry_ByTouch(void)
{
    return 0;
}

// -1, 1 or 0. The arrow keys whatever the player has them do in the game, as
// that's what the screen says, and the letters most have a hand on.
static int jkCoopEntry_ReadArrows(void)
{
    static const uint8_t aBack[3] = { DIK_LEFT, DIK_UP, DIK_A };
    static const uint8_t aNext[3] = { DIK_RIGHT, DIK_DOWN, DIK_D };
    int back = 0;
    int next = 0;
    for (int i = 0; i < 3; ++i)
    {
        stdControl_ReadKey(aBack[i], &back);
        stdControl_ReadKey(aNext[i], &next);
    }
    int swipe = s_swipe;
    s_swipe = 0;
    return next || swipe > 0 ? 1 : back || swipe < 0 ? -1 : 0;
}

void jkCoopEntry_Controls(void)
{
    if (s_wait.bBegins) // in a moment
        return;
    int step = jkCoopEntry_ReadArrows();
    if (step)
    {
        int mate = jkCoopEntry_NextMate(s_wait.mate, step);
        if (mate >= 0 && mate != s_wait.mate)
        {
            jkCoopEntry_Pick(mate);
            return;
        }
    }

    int pressed = 0;
    int pressed2 = 0;
    int held = sithControl_GetKey(INPUT_FUNC_FIRE1, &pressed);
    held |= sithControl_GetKey(INPUT_FUNC_ACTIVATE, &pressed2);
    if (!held && !pressed && !pressed2)
        s_wait.bFireUp = 1;
    else if (s_wait.bFireUp && (int32_t)(stdPlatform_GetTimeMsec() - s_wait.fireFromMs) >= 0)
        s_wait.bGo = 1;
}

int jkCoopEntry_PickWhileDead(void)
{
    int step = jkCoopEntry_ReadArrows();
    if (!step)
        return 0;
    int nearest = jkCoopEntry_NearestMate();
    if (nearest < 0)
        return 0;
    int mate = jkCoopEntry_NextMate(nearest, step);
    jkCoopEntry_Begin(mate);
    jkCoopEntry_Pick(mate);
    return 1;
}

// ---------------------------------------------------------------------------
// Words

static const char16_t* jkCoopEntry_Seconds(uint32_t msLeft, int* pNum)
{
    *pNum = (int)((msLeft + 999u) / 1000u);
    return jkStrings_GetUniStringWithFallback(*pNum == 1 ? "GUIEXT_COOP_SECOND" : "GUIEXT_COOP_SECONDS");
}

static const char16_t* jkCoopEntry_NameOf(int playerNum)
{
    return jkPlayer_playerInfos[playerNum].player_name;
}

// What to press, or what a finger does.
static const char16_t* jkCoopEntry_How(const char* pKeys, const char* pTouch)
{
    return jkStrings_GetUniStringWithFallback(jkCoopEntry_ByTouch() ? pTouch : pKeys);
}

static int jkCoopEntry_HasOthers(int mate)
{
    int next = jkCoopEntry_NextMate(mate, 1);
    return next >= 0 && next != mate;
}

int jkCoopEntry_GetLines(char16_t aLines[JK_COOP_ENTRY_LINES][JK_COOP_ENTRY_LINE_LEN])
{
    const int len = JK_COOP_ENTRY_LINE_LEN;
    SithThing* pPlayer = sithPlayer_g_pLocalPlayerThing;
    if (!jkCoop_IsActive() || !pPlayer)
        return 0;

    int num = 0;
    int secs = 0;
    const char16_t* pUnit;
    // With nothing from the host, the enemies, the doors and the lifts stand
    // still. sithMulti_CheckPlayers gives up on it in the end.
    const int32_t silentMs = (int32_t)sithTime_g_msecGameTime - jkPlayer_playerInfos[0].msecLastCommTime;
    if (!sithNet_isServer && !jkCoop_IsWatching() && silentMs >= JK_COOP_HOST_SILENT_MS && (jkPlayer_playerInfos[0].flags & 1) != 0)
    {
        pUnit = jkCoopEntry_Seconds(silentMs < MULTI_TIMEOUT_MS ? (uint32_t)(MULTI_TIMEOUT_MS - silentMs) : 1u, &secs);
        jk_snwprintf(aLines[num++], len, u"%s", jkStrings_GetUniStringWithFallback("GUIEXT_COOP_HOST_SILENT"));
        jk_snwprintf(aLines[num++], len, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_HOST_SILENT_FOR"), secs, pUnit);
        return num;
    }
    if (s_wait.bOn && s_wait.bBegins)
        return 0;
    if (s_wait.bOn)
    {
        uint32_t waited = stdPlatform_GetTimeMsec() - s_wait.sinceMs;
        int bFight = jkCoopEntry_IsInFight(s_wait.mate);
        jk_snwprintf(aLines[num++], len,
            jkStrings_GetUniStringWithFallback(bFight ? "GUIEXT_COOP_JOIN_FIGHT" : "GUIEXT_COOP_JOIN_WATCH"),
            jkCoopEntry_NameOf(s_wait.mate));
        if (bFight && !s_wait.bGo)
        {
            pUnit = jkCoopEntry_Seconds(waited < JK_COOP_WAIT_MAX_MS ? JK_COOP_WAIT_MAX_MS - waited : 1u, &secs);
            jk_snwprintf(aLines[num++], len, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_JOIN_AFTER"), secs, pUnit);
        }
        else if (s_wait.bRoom && s_wait.bPicked && !s_wait.bGo && waited < JK_COOP_LOOK_MS)
        {
            pUnit = jkCoopEntry_Seconds(JK_COOP_LOOK_MS - waited, &secs);
            jk_snwprintf(aLines[num++], len, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_JOIN_IN"), secs, pUnit);
        }
        else
            jk_snwprintf(aLines[num++], len, u"%s", jkStrings_GetUniStringWithFallback("GUIEXT_COOP_JOIN_ROOM"));
        int bOthers = jkCoopEntry_HasOthers(s_wait.mate);
        if (!s_wait.bGo)
            jk_snwprintf(aLines[num++], len, u"%s",
                bOthers ? jkCoopEntry_How("GUIEXT_COOP_JOIN_FIRE_PICK", "GUIEXT_COOP_JOIN_TAP_PICK")
                        : jkCoopEntry_How("GUIEXT_COOP_JOIN_FIRE", "GUIEXT_COOP_JOIN_TAP"));
        else if (bOthers)
            jk_snwprintf(aLines[num++], len, u"%s", jkCoopEntry_How("GUIEXT_COOP_PICK", "GUIEXT_COOP_PICK_SWIPE"));
        return num;
    }

    if ((pPlayer->flags & SITH_TF_DEAD) != 0)
    {
        // Once Fire brings them back (sithControl_HandlePlayer).
        if (sithControl_death_msgtimer || (pPlayer->actorParams.flags & SITH_AF_FALLKILLED) != 0)
            return 0;
        int mate = jkCoopEntry_NearestMate();
        if (mate < 0)
        {
            jk_snwprintf(aLines[num++], len, u"%s", jkCoopEntry_How("GUIEXT_COOP_BACK_ALONE", "GUIEXT_COOP_BACK_ALONE_TAP"));
            return num;
        }
        jk_snwprintf(aLines[num++], len, jkCoopEntry_How("GUIEXT_COOP_BACK_BESIDE", "GUIEXT_COOP_BACK_BESIDE_TAP"), jkCoopEntry_NameOf(mate));
        if (jkCoopEntry_HasOthers(mate))
            jk_snwprintf(aLines[num++], len, u"%s", jkCoopEntry_How("GUIEXT_COOP_PICK", "GUIEXT_COOP_PICK_SWIPE"));
        return num;
    }

    if (jkCoopEntry_IsProtected(pPlayer))
    {
        if (s_inMate >= 0 && (jkPlayer_playerInfos[s_inMate].flags & 1) != 0)
            jk_snwprintf(aLines[num++], len, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_IN_BESIDE"), jkCoopEntry_NameOf(s_inMate));
        else
            jk_snwprintf(aLines[num++], len, u"%s", jkStrings_GetUniStringWithFallback("GUIEXT_COOP_IN_ALONE"));
        pUnit = jkCoopEntry_Seconds(JK_COOP_GUARD_MS - (stdPlatform_GetTimeMsec() - s_inMs), &secs);
        jk_snwprintf(aLines[num++], len, jkStrings_GetUniStringWithFallback("GUIEXT_COOP_IN_GUARD"), secs, pUnit);
    }
    return num;
}
