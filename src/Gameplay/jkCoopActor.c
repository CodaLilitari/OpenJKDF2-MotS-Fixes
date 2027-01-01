#include "jkCoopActor.h"

#include "Cog/sithCog.h"
#include "Cog/sithCogExec.h"
#include "Cog/sithCogFunctionPlayer.h"
#include "Cog/sithCogParse.h"
#include "Dss/sithMulti.h"
#include "Gameplay/sithInventory.h"
#include "Gameplay/sithPlayer.h"
#include "General/stdHashtbl.h"
#include "General/stdMath.h"
#include "Main/Main.h"
#include "Primitives/rdVector.h"
#include "World/jkPlayer.h"
#include "World/sithSurface.h"
#include "World/sithThing.h"
#include "World/sithWorld.h"
#include "jk.h"

#include <string.h>

#define JK_COOP_MAX_COGS 1024
#define JK_COOP_MAX_DEPTH 5 // of a script's call stack, and what runs on top of it
#define JK_COOP_MAX_STANDING 96

// What a declared symbol of a script is (sithCogParse_ParseSymbolRef).
#define JK_COOP_REF_THING 3
#define JK_COOP_REF_SECTOR 5
#define JK_COOP_REF_SURFACE 6
#define JK_COOP_REF_LOCAL 1

// Scripts whose player isn't found as the others' is.
enum
{
    JK_COOP_WHO_LOOKED  = 0x01, // it's known which of these it is
    JK_COOP_WHO_ANYONE  = 0x02, // explosions and falling rocks around the player: around each of them in turn
    JK_COOP_WHO_AT_EASE = 0x04, // MotS's last fight ends when somebody puts the weapon away
    JK_COOP_WHO_CORE    = 0x08, // the Valley's core lifts who stands in the middle

    // And those that don't take every message as they do from one player (jkCoopActor_IsOneMansOnly).
    JK_COOP_WHO_SHUTS   = 0x10, // a door that shuts for good behind the first one through
    JK_COOP_WHO_PANEL   = 0x20, // the last mission's hieroglyphs
    JK_COOP_WHO_PIPE    = 0x40, // a pipe's door that stops, with an alarm, for who is in it
    JK_COOP_WHO_TANKS   = 0x80, // the fuel tanks' five switches
};

// For each script of the level, the slot of the player each run on its call
// stack is about, plus one.
static uint8_t s_aRuns[JK_COOP_MAX_COGS][JK_COOP_MAX_DEPTH];
static uint8_t s_aVictims[JK_COOP_MAX_COGS]; // whom a boss's Force power is on, plus one
static uint8_t s_aWho[JK_COOP_MAX_COGS];
static int16_t s_aVars[JK_COOP_MAX_COGS];    // the variable with the player in it, plus one: -1 is none
static int s_sender = -1;

// Who has stepped onto a surface or a thing that a script watches, and not off
// it. Who is in a sector is seen from where they are.
static struct
{
    int16_t cogIdx; // or -1
    uint8_t slot;
    int32_t type;   // of the sender
    int32_t idx;
    int32_t numKilled; // a life later they're somewhere else
} s_aStanding[JK_COOP_MAX_STANDING];

void jkCoopActor_Reset(void)
{
    _memset(s_aRuns, 0, sizeof(s_aRuns));
    _memset(s_aVictims, 0, sizeof(s_aVictims));
    _memset(s_aWho, 0, sizeof(s_aWho));
    _memset(s_aVars, 0, sizeof(s_aVars));
    for (int i = 0; i < JK_COOP_MAX_STANDING; ++i)
        s_aStanding[i].cogIdx = -1;
}

void jkCoopActor_SetSender(int slot)
{
    s_sender = slot;
}

int jkCoopActor_IsScript(const sithCog* pCog, const char* const* aNames, size_t num)
{
    for (size_t i = 0; i < num; ++i)
    {
        if (pCog->pScript && pCog->pScript == stdHashtbl_Find(sithCog_g_pHashtable, aNames[i]))
            return 1;
    }
    return 0;
}

SithCogSymbol* jkCoopActor_FindVariable(const sithCog* pCog, const char* pName)
{
    // The names are in the script's own table, not in the copy with this one's values.
    const SithCogSymbol* pSymbol = sithCogParse_GetSymbol(pCog->pScript->pSymbolTable, (char*)pName);
    return pSymbol && pSymbol->id < 0x100 ? sithCogParse_GetSymbolByID(pCog->pSymbolTable, (unsigned int)pSymbol->id) : NULL;
}

// A script of the level. Those of the players' weapons, powers and pickups are
// LOCAL: they run in each player's own game.
static int jkCoopActor_IsLevels(const sithCog* pCog)
{
    return sithMulti_IsCoop() && pCog && !(pCog->flags & SITH_COG_LOCAL)
        && pCog->idx >= 0 && pCog->idx < JK_COOP_MAX_COGS; // a static one's is over that
}

// What it does now, every game does, for its own player.
static int jkCoopActor_IsEveryones(const sithCog* pCog)
{
    return pCog->trigId == SITH_MESSAGE_STARTUP || pCog->trigId == SITH_MESSAGE_SHUTDOWN
        || pCog->trigId == SITH_MESSAGE_LOADING || sithCog_IsLoadoutTimer(pCog, pCog->trigId, pCog->senderId);
}

int jkCoopActor_IsRun(const sithCog* pCog)
{
    return jkCoopActor_IsLevels(pCog) && sithNet_isServer && !jkCoopActor_IsEveryones(pCog);
}

int jkCoopActor_SlotOf(const SithThing* pThing)
{
    if (!pThing || pThing->type != SITH_THING_PLAYER)
        return -1;
    for (uint32_t i = 0; i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if ((jkPlayer_playerInfos[i].flags & 1) && jkPlayer_playerInfos[i].pLocalPlayer == pThing)
            return (int)i;
    }
    return -1;
}

int jkCoopActor_IsLiving(int slot)
{
    if (slot < 0 || (uint32_t)slot >= jkPlayer_maxPlayers || slot >= JKPLAYER_NUM_INFOS)
        return 0;
    const SithPlayer* pInfo = &jkPlayer_playerInfos[slot];
    return (pInfo->flags & 1) && pInfo->pLocalPlayer
        && !(pInfo->pLocalPlayer->flags & (SITH_TF_DEAD | SITH_TF_DESTROYED | SITH_TF_DISABLED));
}

// The slot of the player who is this thing, or whose shot it is, or -1.
static int jkCoopActor_SlotBehind(int32_t idx)
{
    SithThing* pThing = sithThing_GetThingByIndex(idx);
    if (pThing && pThing->type != SITH_THING_PLAYER)
        pThing = sithThing_GetThingParent(pThing);
    return jkCoopActor_SlotOf(pThing);
}

// ---- The script's places

// The thing, sector or surface that a declared symbol of the script stands for,
// or -1.
static int32_t jkCoopActor_RefIdx(const sithCog* pCog, const SithCogSymbolRef* pRef)
{
    const SithCogSymbol* pSymbol = sithCogParse_GetSymbolByID(pCog->pSymbolTable, pRef->hash);
    if (!pSymbol)
        return -1;
    int32_t idx = -1;
    if (pSymbol->val.type == SITHCOG_VALUE_INT)
        idx = (int32_t)pSymbol->val.data[0];
    else if (pSymbol->val.type == SITHCOG_VALUE_FLOAT)
        idx = (int32_t)pSymbol->val.dataAsFloat[0];
    // The script fills in its local ones as it goes: 0 until then.
    if (!idx && (pRef->flags & JK_COOP_REF_LOCAL))
        return -1;
    return idx;
}

static int jkCoopActor_IsInSectors(const sithCog* pCog, int slot, int numSectors)
{
    const SithSector* pSector = jkPlayer_playerInfos[slot].pLocalPlayer->sector;
    if (!pSector)
        return 0;

    const SithCogScript* pScript = pCog->pScript;
    for (uint32_t i = 0; i < pScript->numSymbolRefs && numSectors > 0; ++i)
    {
        if (pScript->aSymRefs[i].type != JK_COOP_REF_SECTOR)
            continue;
        int32_t idx = jkCoopActor_RefIdx(pCog, &pScript->aSymRefs[i]);
        if (idx >= 0 && idx < sithWorld_g_pCurrentWorld->numSectors && pSector == &sithWorld_g_pCurrentWorld->aSectors[idx])
            return 1;
        --numSectors;
    }
    return 0;
}

static int jkCoopActor_IsStandingOn(const sithCog* pCog, int slot)
{
    for (int i = 0; i < JK_COOP_MAX_STANDING; ++i)
    {
        if (s_aStanding[i].cogIdx == pCog->idx && s_aStanding[i].slot == slot
            && s_aStanding[i].numKilled == jkPlayer_playerInfos[slot].numKilled)
            return 1;
    }
    return 0;
}

int jkCoopActor_IsInside(const sithCog* pCog, int slot, int numSectors)
{
    return jkCoopActor_IsLiving(slot)
        && (jkCoopActor_IsStandingOn(pCog, slot) || jkCoopActor_IsInSectors(pCog, slot, numSectors));
}

static void jkCoopActor_StepOn(const sithCog* pCog, int slot, int32_t type, int32_t idx)
{
    int at = -1;
    for (int i = 0; i < JK_COOP_MAX_STANDING; ++i)
    {
        if (s_aStanding[i].cogIdx == pCog->idx && s_aStanding[i].slot == slot)
        {
            at = i;
            break;
        }
        if (at < 0 && s_aStanding[i].cogIdx < 0)
            at = i;
    }
    if (at < 0)
        return;
    s_aStanding[at].cogIdx = (int16_t)pCog->idx;
    s_aStanding[at].slot = (uint8_t)slot;
    s_aStanding[at].type = type;
    s_aStanding[at].idx = idx;
    s_aStanding[at].numKilled = jkPlayer_playerInfos[slot].numKilled;
}

static void jkCoopActor_StepOff(const sithCog* pCog, int slot, int32_t type, int32_t idx)
{
    for (int i = 0; i < JK_COOP_MAX_STANDING; ++i)
    {
        // From one of its surfaces to the next they may have stepped onto that first.
        if (s_aStanding[i].cogIdx == pCog->idx && s_aStanding[i].slot == slot
            && s_aStanding[i].type == type && s_aStanding[i].idx == idx)
            s_aStanding[i].cogIdx = -1;
    }
}

static int jkCoopActor_Handles(const sithCog* pCog, uint32_t message)
{
    for (uint32_t i = 0; i < pCog->pScript->numHandlers; ++i)
    {
        if (pCog->pScript->aHandlers[i].trigId == message)
            return 1;
    }
    return 0;
}

static int jkCoopActor_WhoFor(const sithCog* pCog);

static SithThing* jkCoopActor_ThingIn(const sithCog* pCog, const char* pName)
{
    const SithCogSymbol* pSymbol = jkCoopActor_FindVariable(pCog, pName);
    return pSymbol && pSymbol->val.type == SITHCOG_VALUE_INT ? sithThing_GetThingByIndex((int32_t)pSymbol->val.data[0]) : NULL;
}

static int jkCoopActor_IsOnTheMove(const SithThing* pThing)
{
    return pThing && pThing->moveType == SITH_MT_PATH && (pThing->trackParams.flags & 3) != 0;
}

// Whether a level's script reckons with one player only, and would do harm with
// this message when there are more of them.
static int jkCoopActor_IsOneMansOnly(const sithCog* pCog, int message, int senderType, int senderIdx)
{
    if (!jkCoopActor_IsLevels(pCog) || !sithNet_isServer)
        return 0;
    int who = jkCoopActor_WhoFor(pCog);

    // The hatch onto the roof of Jedi Knight's mission 8 and the door out of
    // 19a's first room shut behind the first one through, and nothing opens
    // them again: everybody else was locked in. They stay open.
    if (who & JK_COOP_WHO_SHUTS)
        return message == SITH_MESSAGE_ENTERED || message == SITH_MESSAGE_CROSSED;

    // A press on the button while the door still grinds open left the script
    // asleep for good, and the mission without an end.
    if ((who & JK_COOP_WHO_PANEL) && message == SITH_MESSAGE_ACTIVATE && senderType == SENDERTYPE_SURFACE)
    {
        const SithCogSymbol* pButton = jkCoopActor_FindVariable(pCog, "button");
        return pButton && pButton->val.type == SITHCOG_VALUE_INT && (int32_t)pButton->val.data[0] == senderIdx
            && jkCoopActor_IsOnTheMove(jkCoopActor_ThingIn(pCog, "door1"));
    }

    // It's stopped already, and the alarm on: a second one would never end.
    if ((who & JK_COOP_WHO_PIPE) && message == SITH_MESSAGE_ENTERED)
    {
        const SithThing* pDoor = jkCoopActor_ThingIn(pCog, "door");
        return jkCoopActor_IsOnTheMove(pDoor) && (pDoor->trackParams.flags & 0x80) != 0;
    }

    // Another switch while the fuel still rises sent it past the top, with the
    // pumps running for the rest of the mission. So did Use on what floats there.
    if ((who & JK_COOP_WHO_TANKS) && message == SITH_MESSAGE_ACTIVATE)
        return senderType == SENDERTYPE_THING || jkCoopActor_IsOnTheMove(jkCoopActor_ThingIn(pCog, "catwalk"));
    return 0;
}

int jkCoopActor_Allows(sithCog* pCog, int message, int senderType, int senderIdx, int srcType, int srcIdx)
{
    if (jkCoopActor_IsOneMansOnly(pCog, message, senderType, senderIdx))
        return 0;
    if ((message != SITH_MESSAGE_ENTERED && message != SITH_MESSAGE_EXITED) || srcType != SENDERTYPE_THING
        || !jkCoopActor_IsLevels(pCog) || !sithNet_isServer || !jkCoopActor_Handles(pCog, SITH_MESSAGE_EXITED))
        return 1;
    int slot = jkCoopActor_SlotOf(sithThing_GetThingByIndex(srcIdx));
    if (slot < 0)
        return 1;

    int bSector = senderType == SENDERTYPE_SECTOR;
    if (message == SITH_MESSAGE_ENTERED)
    {
        if (!bSector)
            jkCoopActor_StepOn(pCog, slot, senderType, senderIdx);
        return 1;
    }
    if (!bSector)
        jkCoopActor_StepOff(pCog, slot, senderType, senderIdx);

    // The gas stays on, the lift goes on burning, for who is still there.
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (i == slot || !jkCoopActor_IsLiving(i))
            continue;
        if (bSector ? jkCoopActor_IsInSectors(pCog, i, JK_COOP_ALL_SECTORS) : jkCoopActor_IsStandingOn(pCog, i))
            return 0;
    }
    return 1;
}

// ---- Whom a run is about

static int jkCoopActor_WhoFor(const sithCog* pCog)
{
    static const char* const aAnyone[] = { "16a_randexplosions.cog", "s1l4_criticalpath.cog", "00_debris.cog" };
    static const char* const aAtEase[] = { "darkjedi_kyle.cog" };
    static const char* const aCore[] = { "21_core.cog" };
    static const char* const aShuts[] = { "08_slashgrate.cog", "19_startup.cog" };
    static const char* const aPanel[] = { "s5l4_puzzle2.cog" };
    static const char* const aPipe[] = { "09_stoppipedoors.cog" };
    static const char* const aTanks[] = { "09_fueltanks.cog" };

    uint8_t* pWho = &s_aWho[pCog->idx];
    if (!*pWho)
    {
        *pWho = JK_COOP_WHO_LOOKED;
        if (JK_COOP_IS_SCRIPT(pCog, aAnyone))
            *pWho |= JK_COOP_WHO_ANYONE;
        if (JK_COOP_IS_SCRIPT(pCog, aAtEase))
            *pWho |= JK_COOP_WHO_AT_EASE;
        if (JK_COOP_IS_SCRIPT(pCog, aCore))
            *pWho |= JK_COOP_WHO_CORE;
        if (JK_COOP_IS_SCRIPT(pCog, aShuts))
            *pWho |= JK_COOP_WHO_SHUTS;
        if (JK_COOP_IS_SCRIPT(pCog, aPanel))
            *pWho |= JK_COOP_WHO_PANEL;
        if (JK_COOP_IS_SCRIPT(pCog, aPipe))
            *pWho |= JK_COOP_WHO_PIPE;
        if (JK_COOP_IS_SCRIPT(pCog, aTanks))
            *pWho |= JK_COOP_WHO_TANKS;
    }
    return *pWho;
}

static int jkCoopActor_IsAtEase(int slot)
{
    const SithPlayer* pInfo = &jkPlayer_playerInfos[slot];
    int weapon = Main_bMotsCompat ? sithInventory_SelectWeaponPrior(pInfo->curWeaponID) : pInfo->curWeaponID;
    return jkCoopActor_IsLiving(slot) && weapon == SITHBIN_FISTS
        && !(pInfo->aItems[SITHBIN_F_SABERTHROW].state & SITHINVENTORY_ITEM_ACTIVATED);
}

int jkCoopActor_IsInCore(const sithCog* pCog, int slot)
{
    const SithCogSymbol* pFirst = jkCoopActor_FindVariable(pCog, "sect0");
    const SithSector* pSector = jkPlayer_playerInfos[slot].pLocalPlayer->sector;
    for (int i = 0; pFirst && pSector && i < 6; ++i)
    {
        const SithCogSymbol* pSymbol = sithCogParse_GetSymbolByID(pCog->pSymbolTable, pFirst->id + i);
        if (pSymbol && pSymbol->val.type == SITHCOG_VALUE_INT && pSymbol->val.data[0] == (cog_int_t)pSector->id)
            return 1;
    }
    return 0;
}

// Where the script's business is: at its first thing, surface or sector.
static int jkCoopActor_FindAnchor(const sithCog* pCog, rdVector3* pOut)
{
    static const int32_t aTypes[] = { JK_COOP_REF_THING, JK_COOP_REF_SURFACE, JK_COOP_REF_SECTOR };
    const SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    const SithCogScript* pScript = pCog->pScript;

    for (size_t t = 0; t < sizeof(aTypes) / sizeof(aTypes[0]); ++t)
    {
        for (uint32_t i = 0; i < pScript->numSymbolRefs; ++i)
        {
            const SithCogSymbolRef* pRef = &pScript->aSymRefs[i];
            // A number that the level gives has the type of a thing, and no mask.
            if (pRef->type != aTypes[t] || (pRef->type == JK_COOP_REF_THING && !pRef->mask))
                continue;
            int32_t idx = jkCoopActor_RefIdx(pCog, pRef);
            if (idx < 0)
                continue;
            if (pRef->type == JK_COOP_REF_THING)
            {
                const SithThing* pThing = sithThing_GetThingByIndex(idx);
                if (!pThing || pThing->type == SITH_THING_PLAYER)
                    continue;
                *pOut = pThing->position;
                return 1;
            }
            if (pRef->type == JK_COOP_REF_SURFACE && idx < pWorld->numSurfaces)
            {
                sithSurface_GetCenterPoint(&pWorld->surfaces[idx], pOut);
                return 1;
            }
            if (pRef->type == JK_COOP_REF_SECTOR && idx < pWorld->numSectors)
            {
                *pOut = pWorld->aSectors[idx].center;
                return 1;
            }
        }
    }
    return 0;
}

// Nobody has set it off: who it can be about, or -1.
static int jkCoopActor_Guess(const sithCog* pCog, int who)
{
    int aLiving[JKPLAYER_NUM_INFOS];
    int num = 0;
    for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
    {
        if (jkCoopActor_IsLiving(i))
            aLiving[num++] = i;
    }
    if (!num)
        return -1;
    if (num == 1)
        return aLiving[0];

    if (who & JK_COOP_WHO_ANYONE)
    {
        int i = (int)(_frand() * num);
        return aLiving[i < num ? i : 0];
    }
    if (who & JK_COOP_WHO_AT_EASE)
    {
        for (int i = 0; i < num; ++i)
        {
            if (jkCoopActor_IsAtEase(aLiving[i]))
                return aLiving[i];
        }
    }
    // A script's first place is its main one.
    for (int i = 0; i < 2 * num; ++i)
    {
        if (jkCoopActor_IsInSectors(pCog, aLiving[i % num], i < num ? 1 : JK_COOP_ALL_SECTORS))
            return aLiving[i % num];
    }

    rdVector3 at;
    if (!jkCoopActor_FindAnchor(pCog, &at))
        return aLiving[0];
    int nearest = aLiving[0];
    flex_t nearestDist = 0.0;
    for (int i = 0; i < num; ++i)
    {
        rdVector3 diff;
        rdVector_Sub3(&diff, &jkPlayer_playerInfos[aLiving[i]].pLocalPlayer->position, &at);
        flex_t dist = rdVector_Dot3(&diff, &diff);
        if (!i || dist < nearestDist)
        {
            nearest = aLiving[i];
            nearestDist = dist;
        }
    }
    return nearest;
}

static int jkCoopActor_Choose(sithCog* pCog)
{
    uint32_t message = pCog->trigId;
    int who = jkCoopActor_WhoFor(pCog);

    // A boss uses a Force power: on whom, and which (jkAI_ForcePowers).
    if (message == SITH_MESSAGE_USER0 && pCog->senderType == SENDERTYPE_THING)
    {
        int victim = jkCoopActor_SlotBehind((int32_t)pCog->params[0]);
        if (victim >= 0)
        {
            s_aVictims[pCog->idx] = (uint8_t)(victim + 1);
            return victim;
        }
    }
    if ((who & JK_COOP_WHO_CORE) && message == SITH_MESSAGE_USER1)
    {
        for (int i = 0; (uint32_t)i < jkPlayer_maxPlayers && i < JKPLAYER_NUM_INFOS; ++i)
        {
            if (jkCoopActor_IsLiving(i) && jkCoopActor_IsInCore(pCog, i))
                return i;
        }
    }

    int slot = -1;
    if (pCog->sourceType == SENDERTYPE_THING)
        slot = jkCoopActor_SlotBehind((int32_t)pCog->sourceIdx);
    if (slot < 0 && pCog->senderType == SENDERTYPE_THING)
        slot = jkCoopActor_SlotBehind((int32_t)pCog->senderRef);

    // One script sets off another. Not in the falling rocks' case: they pick anew.
    if (slot < 0 && pCog->senderType == SENDERTYPE_COG && !(who & JK_COOP_WHO_ANYONE))
    {
        const sithCog* pSender = sithCog_GetCogByIndex((int32_t)pCog->senderRef);
        if (jkCoopActor_IsLevels(pSender))
            slot = (int)s_aRuns[pSender->idx][pSender->callDepth < JK_COOP_MAX_DEPTH ? pSender->callDepth : 0] - 1;
        else if (pSender && s_sender < 0)
            slot = playerThingIdx; // a weapon or an item of this game's own player
        if (!jkCoopActor_IsLiving(slot))
            slot = -1;
    }
    if (slot < 0)
        slot = s_sender;
    if (slot < 0 && s_aVictims[pCog->idx] && jkCoopActor_IsLiving(s_aVictims[pCog->idx] - 1))
        slot = s_aVictims[pCog->idx] - 1;
    if (slot < 0)
        slot = jkCoopActor_Guess(pCog, who);
    return slot >= 0 ? slot : playerThingIdx;
}

// ---- The variable

static int jkCoopActor_IsAsking(const sithCog* pCog, int32_t symbolId)
{
    const SithCogSymbol* pSymbol = sithCogParse_GetSymbolByID(pCog->pSymbolTable, symbolId);
    return pSymbol && pSymbol->val.type == SITHCOG_VALUE_POINTER
        && pSymbol->val.dataAsFunc == sithCogFunctionPlayer_GetLocalPlayerThing;
}

// These use a "player" that they never ask for. In a game for one player that
// is the thing number 0: the player.
static int jkCoopActor_IsForgetful(const sithCog* pCog)
{
    static const char* const aScripts[] = {
        "darkjedi_gorc.cog", "darkjedi_maw.cog", "darkjedi_sariss.cog", "00_generator.cog",
        "s1l3_cameragenerator.cog", "s2l2_knocknock.cog", "s2l4_torture.cog"
    };
    return JK_COOP_IS_SCRIPT(pCog, aScripts);
}

// The number of the variable that the script keeps the player in, or -1.
static int jkCoopActor_FindVar(const sithCog* pCog)
{
    const SithCogScript* pScript = pCog->pScript;
    int32_t before = -1, last = -1; // the symbols put on the stack before
    int state = 0;                  // 1: asked, 2: called
    for (uint32_t pc = 0; pc + 1 < pScript->codeSize; )
    {
        int32_t op = pScript->pCode[pc++];
        int32_t arg = pc + 1 < pScript->codeSize ? pScript->pCode[pc] : 0;
        switch (op)
        {
            case COG_OPCODE_PUSHSYMBOL:
                ++pc;
                before = last;
                last = arg;
                state = before >= 0 && jkCoopActor_IsAsking(pCog, arg) ? 1 : 0;
                continue;
            case COG_OPCODE_CALLFUNC:
                state = state == 1 ? 2 : 0;
                if (!state)
                    last = -1;
                continue;
            case COG_OPCODE_ASSIGN:
                if (state == 2 && before < 0x100)
                    return before;
                break;
            case COG_OPCODE_PUSHINT:
            case COG_OPCODE_PUSHFLOAT:
            case COG_OPCODE_GOFALSE:
            case COG_OPCODE_GOTRUE:
            case COG_OPCODE_GO:
            case COG_OPCODE_CALL:
                ++pc;
                break;
            case COG_OPCODE_PUSHVECTOR:
                pc += 3;
                break;
            default:
                break;
        }
        state = 0;
        last = -1;
    }

    const SithCogSymbol* pSymbol = jkCoopActor_IsForgetful(pCog) ? jkCoopActor_FindVariable(pCog, "player") : NULL;
    return pSymbol ? pSymbol->id : -1;
}

static void jkCoopActor_SetVar(sithCog* pCog, int slot)
{
    int16_t* pVar = &s_aVars[pCog->idx];
    if (!*pVar)
    {
        int id = jkCoopActor_FindVar(pCog);
        *pVar = id >= 0 ? (int16_t)(id + 1) : -1;
    }
    if (*pVar < 0 || !jkPlayer_playerInfos[slot].pLocalPlayer)
        return;
    SithCogSymbol* pSymbol = sithCogParse_GetSymbolByID(pCog->pSymbolTable, *pVar - 1);
    if (!pSymbol)
        return;
    pSymbol->val.type = SITHCOG_VALUE_INT;
    pSymbol->val.data[0] = jkPlayer_playerInfos[slot].pLocalPlayer->idx;
}

void jkCoopActor_Begin(sithCog* pCog)
{
    if (!jkCoopActor_IsLevels(pCog) || pCog->callDepth >= JK_COOP_MAX_DEPTH)
        return;
    int slot = jkCoopActor_IsRun(pCog) ? jkCoopActor_Choose(pCog) : playerThingIdx;
    if (slot < 0 || slot >= JKPLAYER_NUM_INFOS)
        return;
    s_aRuns[pCog->idx][pCog->callDepth] = (uint8_t)(slot + 1);
    jkCoopActor_SetVar(pCog, slot);
}

void jkCoopActor_Pushed(const sithCog* pCog)
{
    if (!jkCoopActor_IsLevels(pCog) || !pCog->callDepth || pCog->callDepth >= JK_COOP_MAX_DEPTH)
        return;
    s_aRuns[pCog->idx][pCog->callDepth] = s_aRuns[pCog->idx][pCog->callDepth - 1];
}

void jkCoopActor_Popped(sithCog* pCog)
{
    if (!jkCoopActor_IsLevels(pCog) || pCog->callDepth + 1 >= JK_COOP_MAX_DEPTH)
        return;
    uint8_t actor = s_aRuns[pCog->idx][pCog->callDepth];
    if (actor && actor != s_aRuns[pCog->idx][pCog->callDepth + 1])
        jkCoopActor_SetVar(pCog, actor - 1);
}

// The slot of the player this run is about, while they're in the game, or -1.
static int jkCoopActor_StillHere(const sithCog* pCog)
{
    int slot = pCog->callDepth < JK_COOP_MAX_DEPTH ? (int)s_aRuns[pCog->idx][pCog->callDepth] - 1 : -1;
    return slot >= 0 && (jkPlayer_playerInfos[slot].flags & 1) && jkPlayer_playerInfos[slot].pLocalPlayer ? slot : -1;
}

SithThing* jkCoopActor_Get(const sithCog* pCog)
{
    if (!jkCoopActor_IsRun(pCog))
        return NULL;
    int slot = jkCoopActor_StillHere(pCog);
    return slot >= 0 ? jkPlayer_playerInfos[slot].pLocalPlayer : sithPlayer_g_pLocalPlayerThing;
}

int jkCoopActor_Current(sithCog* pCog)
{
    int slot = jkCoopActor_StillHere(pCog);
    if (slot >= 0)
        return slot;
    if (pCog->callDepth < JK_COOP_MAX_DEPTH)
        s_aRuns[pCog->idx][pCog->callDepth] = (uint8_t)(playerThingIdx + 1);
    jkCoopActor_SetVar(pCog, playerThingIdx);
    return playerThingIdx;
}
